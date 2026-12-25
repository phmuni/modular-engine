#include "systems/ai/behaviorSystem.h"
#include "foundation/config.h"
#include "foundation/developerTools.h"
#include "foundation/logger.h"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace {
BehaviorValue toBehaviorValue(const ScriptValue &value) {
  return std::visit([](const auto &v) { return BehaviorValue(v); }, value);
}
} // namespace

BehaviorSystem::BehaviorSystem(ComponentManager &components, std::unique_ptr<BehaviorHost> host)
    : m_components(components), m_host(std::move(host)) {}

// --- Files -----------------------------------------------------------------------------------------------------------

void BehaviorSystem::readSource(const std::string &path, Source &source) {
  source = Source();
  const std::string file = EngineConfig::resolveAsset(path);
  std::error_code error;
  source.exists = std::filesystem::is_regular_file(file, error);
  if (!source.exists) {
    source.error = "file not found";
    return;
  }
  source.modified = std::filesystem::last_write_time(file, error);
  std::ifstream in(file);
  source.data = nlohmann::json::parse(in, nullptr, false);
  if (source.data.is_discarded()) {
    source.data = nullptr;
    source.error = "it is not valid JSON";
  }
}

BehaviorSystem::Source &BehaviorSystem::source(const std::string &path) {
  auto known = m_sources.find(path);
  if (known == m_sources.end()) {
    known = m_sources.emplace(path, Source()).first;
    readSource(path, known->second);
  }
  return known->second;
}

void BehaviorSystem::build(const std::string &path, Cached &cached) {
  const Source &own = source(path);
  auto tree = std::make_shared<BehaviorTree>();
  std::string error = own.error.empty() ? std::string() : path + ": " + own.error;
  const auto load = [this](const std::string &file, std::string &reason) -> const nlohmann::json * {
    const Source &other = source(file); // a node-based map: `own` stays where it is
    reason = other.error;
    return other.error.empty() ? &other.data : nullptr;
  };
  if (error.empty() && BehaviorTree::parse(path, own.data, load, *tree, error)) {
    cached.files = tree->files;
    cached.tree = std::move(tree);
    return;
  }
  LOG_E("[Behavior] %s%s", error.c_str(), cached.tree ? " (what runs keeps the last version that loaded)" : "");
  // Watches what either version is made of
  cached.files.push_back(path);
  cached.files.insert(cached.files.end(), tree->files.begin(), tree->files.end());
  std::sort(cached.files.begin(), cached.files.end());
  cached.files.erase(std::unique(cached.files.begin(), cached.files.end()), cached.files.end());
}

void BehaviorSystem::rebuild(const std::vector<std::string> &changed) {
  for (auto &[path, cached] : m_trees) {
    const bool affected = std::any_of(changed.begin(), changed.end(), [&files = cached.files](const std::string &file) {
      return std::find(files.begin(), files.end(), file) != files.end();
    });
    if (affected)
      build(path, cached);
  }
}

std::shared_ptr<const BehaviorTree> BehaviorSystem::tree(const std::string &path) {
  auto known = m_trees.find(path);
  if (known == m_trees.end()) {
    known = m_trees.emplace(path, Cached()).first;
    build(path, known->second);
  }
  return known->second.tree;
}

bool BehaviorSystem::setSource(const std::string &path, const nlohmann::json &data) {
  if (!BehaviorTree::check(data).empty())
    return false;
  Source &own = source(path);
  if (own.error.empty() && own.data == data)
    return true;
  own.data = data;
  own.error.clear();
  rebuild({path});
  return true;
}

void BehaviorSystem::reload(const std::string &path) {
  Source fresh;
  readSource(path, fresh);
  Source &own = source(path);
  own.modified = fresh.modified;
  own.exists = fresh.exists;
  if (own.error == fresh.error && own.data == fresh.data)
    return;
  own = std::move(fresh);
  for (auto &[file, cached] : m_trees)
    if (std::find(cached.files.begin(), cached.files.end(), path) != cached.files.end())
      cached.tree = nullptr;
  rebuild({path});
}

void BehaviorSystem::reloadChanged(float deltaTime) {
  if (!DeveloperTools::enabled()) // the files of a game for players do not change
    return;
  m_nextCheck -= deltaTime;
  if (m_nextCheck > 0.0f)
    return;
  m_nextCheck = 0.5f;
  std::vector<std::string> changed;
  for (auto &[path, own] : m_sources) {
    std::error_code error;
    const std::string file = EngineConfig::resolveAsset(path);
    const bool exists = std::filesystem::is_regular_file(file, error);
    if (exists == own.exists && (!exists || std::filesystem::last_write_time(file, error) == own.modified))
      continue;
    readSource(path, own);
    changed.push_back(path);
  }
  if (!changed.empty())
    rebuild(changed);
}

// --- Entities --------------------------------------------------------------------------------------------------------

// Only what differs from last time is written, so a memory the game changed keeps its value, while a value changed in
// the editor takes effect at once
void BehaviorSystem::applyValues(const Behavior &behavior, Mind &mind) {
  if (behavior.values == mind.given)
    return;
  for (const auto &entry : mind.given)
    if (!behavior.values.count(entry.first)) // it reads the tree's again
      mind.memory.erase(entry.first);
  for (const auto &[name, value] : behavior.values) {
    const auto last = mind.given.find(name);
    if (last == mind.given.end() || last->second != value)
      mind.memory[name] = toBehaviorValue(value);
  }
  mind.given = behavior.values;
}

BehaviorSystem::Mind *BehaviorSystem::mind(Entity entity) {
  const Behavior *behavior = m_components.tryGet<Behavior>(entity);
  if (!behavior)
    return nullptr;
  std::shared_ptr<Mind> &mind = m_minds[entity];
  if (!mind) {
    mind = std::make_shared<Mind>();
    applyValues(*behavior, *mind);
  }
  return mind.get();
}

void BehaviorSystem::update(float deltaTime) {
  for (auto it = m_minds.begin(); it != m_minds.end();) {
    if (m_components.tryGet<Behavior>(it->first)) {
      ++it;
      continue;
    }
    // The component went away, or the entity with it: only the first has something to be told
    const std::shared_ptr<Mind> gone = it->second;
    const Entity entity = it->first;
    m_minds.erase(it);
    if (gone->run && m_host->valid(entity))
      gone->run->stop(*m_host);
    it = m_minds.begin(); // what the action did about it may have changed the list
  }

  std::vector<Entity> entities;
  m_components.forEachComponent<Behavior>([&](Entity entity, Behavior &) { entities.push_back(entity); });
  std::sort(entities.begin(), entities.end());
  for (Entity entity : entities) {
    const Behavior *behavior = m_components.tryGet<Behavior>(entity);
    if (!behavior || !m_host->valid(entity)) // gone by what another one did this frame
      continue;
    mind(entity);
    const std::shared_ptr<Mind> own = m_minds[entity];
    applyValues(*behavior, *own);
    if (own->run && (own->path != behavior->path || !behavior->enabled)) {
      own->run->stop(*m_host);
      own->run.reset();
      behavior = m_components.tryGet<Behavior>(entity);
      if (!behavior)
        continue;
    }
    if (!behavior->enabled || behavior->path.empty() || !m_host->ready(entity))
      continue;
    const std::shared_ptr<const BehaviorTree> current = tree(behavior->path);
    if (!current) {
      if (own->run) // see reload
        own->run->stop(*m_host);
      own->run.reset();
      continue;
    }
    if (!own->run) {
      own->path = behavior->path;
      own->run = std::make_unique<BehaviorRun>(entity, current, own->memory);
    } else if (&own->run->tree() != current.get()) {
      own->run->setTree(current, *m_host);
    }
    if (deltaTime > 0.0f) // not while the game is paused
      own->run->tick(deltaTime, *m_host);
  }
}

void BehaviorSystem::stop(Entity entity) {
  const auto found = m_minds.find(entity);
  if (found == m_minds.end() || !found->second->run)
    return;
  const std::shared_ptr<Mind> own = found->second; // what its actions do about it may forget the entity
  own->run->stop(*m_host);
}

const BehaviorValue *BehaviorSystem::memory(Entity entity, const std::string &name) {
  const Mind *own = mind(entity);
  if (!own)
    return nullptr;
  auto found = own->memory.find(name);
  if (found == own->memory.end()) { // the tree's own, then
    const std::string &path = m_components.tryGet<Behavior>(entity)->path;
    const std::shared_ptr<const BehaviorTree> values = path.empty() ? nullptr : tree(path);
    if (!values || (found = values->values.find(name)) == values->values.end())
      return nullptr;
  }
  const BehaviorEntity *kept = std::get_if<BehaviorEntity>(&found->second);
  return kept && !m_host->valid(kept->id) ? nullptr : &found->second;
}

bool BehaviorSystem::setMemory(Entity entity, const std::string &name, BehaviorValue value) {
  if (const float *number = std::get_if<float>(&value))
    if (!std::isfinite(*number))
      return false;
  if (const glm::vec3 *point = std::get_if<glm::vec3>(&value))
    if (!std::isfinite(point->x + point->y + point->z))
      return false;
  Mind *own = mind(entity);
  if (!own)
    return false;
  if (std::holds_alternative<std::monostate>(value))
    own->memory.erase(name);
  else
    own->memory[name] = std::move(value);
  return true;
}

const BehaviorMemory *BehaviorSystem::memories(Entity entity) const {
  const auto found = m_minds.find(entity);
  return found == m_minds.end() ? nullptr : &found->second->memory;
}

std::vector<BehaviorSystem::NodeView> BehaviorSystem::view(Entity entity, const std::string &path) const {
  std::vector<NodeView> views;
  const auto found = m_minds.find(entity);
  if (found == m_minds.end() || !found->second->run)
    return views;
  const BehaviorRun &run = *found->second->run;
  const BehaviorTree &tree = run.tree();
  const auto file = std::find(tree.files.begin(), tree.files.end(), path);
  if (file == tree.files.end())
    return views;
  const int index = static_cast<int>(file - tree.files.begin());
  for (size_t i = 0; i < tree.nodes.size(); ++i) {
    const BehaviorNode &node = tree.nodes[i];
    if (node.file != index)
      continue;
    if (views.size() <= static_cast<size_t>(node.number))
      views.resize(node.number + 1);
    const BehaviorRun::NodeState &state = run.states()[i];
    const double last = state.running ? run.time() : state.ended;
    const double ago = state.turn == 0 ? -1.0 : run.time() - last;
    NodeView &seen = views[node.number];
    // A tree that runs the same file in two places shows the one that did something last
    if (ago >= 0.0 && (seen.ago < 0.0 || state.running || (!seen.running && ago < seen.ago)))
      seen = {state.running, state.status, ago};
  }
  return views;
}

std::vector<Entity> BehaviorSystem::running(const std::string &path) const {
  std::vector<Entity> entities;
  for (const auto &[entity, own] : m_minds) {
    if (!own->run)
      continue;
    const std::vector<std::string> &files = own->run->tree().files;
    if (std::find(files.begin(), files.end(), path) != files.end())
      entities.push_back(entity);
  }
  std::sort(entities.begin(), entities.end());
  return entities;
}
