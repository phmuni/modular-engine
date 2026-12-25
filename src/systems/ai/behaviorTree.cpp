// How a behavior tree runs (see behaviorTree.h). What the nodes are, and how files are read, is in behaviorTypes.cpp.

#include "systems/ai/behaviorTree.h"
#include "foundation/random.h"
#include <algorithm>
#include <cmath>
#include <utility>

using Status = BehaviorStatus;
using Type = BehaviorNodeType;

namespace {
constexpr double kLookEvery = 0.15;  // seconds between two looks of a `see` (each is a ray through the physics world)
constexpr double kRetryAfter = 1.0;  // before a child whose checks pass but that fails may interrupt again
constexpr double kPathEvery = 0.35;  // between two new ways to a target that moves
constexpr float kPathMoved = 0.3f;   // how far it must have gone for one
constexpr double kStateBegins = 1.0; // the longest a trigger's state may take to begin

float randomBetween(float least, float most) {
  return most > least ? std::uniform_real_distribution<float>(least, most)(Random::generator()) : least;
}

float groundDistance(const glm::vec3 &a, const glm::vec3 &b) { return glm::length(glm::vec2(a.x - b.x, a.z - b.z)); }

bool isReference(const std::string &text) { return text.size() > 1 && text[0] == '$'; }

std::vector<std::string> splitNames(const std::string &text) {
  std::vector<std::string> names;
  size_t from = 0;
  while (from <= text.size()) {
    const size_t comma = std::min(text.find(',', from), text.size());
    const size_t first = text.find_first_not_of(" \t", from);
    if (first < comma)
      names.push_back(text.substr(first, text.find_last_not_of(" \t", comma - 1) - first + 1));
    from = comma + 1;
  }
  return names;
}
} // namespace

BehaviorRun::BehaviorRun(Entity entity, std::shared_ptr<const BehaviorTree> tree, BehaviorMemory &memory)
    : m_entity(entity), m_tree(std::move(tree)), m_memory(memory), m_states(m_tree->nodes.size()) {}

void BehaviorRun::tick(float deltaTime, BehaviorHost &host) {
  if (m_ticking || m_tree->nodes.empty())
    return;
  m_host = &host;
  m_ticking = true;
  m_time += deltaTime;
  m_deltaTime = deltaTime;
  ++m_turn;
  tickNode(0);
  m_ticking = false;
  if (m_stopRequested) {
    m_stopRequested = false;
    // All of them: the nodes above one that did not get its turn have ended, and it still runs
    for (int node = 0; node < static_cast<int>(m_states.size()); ++node)
      halt(node);
  }
  m_host = nullptr;
}

void BehaviorRun::stop(BehaviorHost &host) {
  if (m_ticking) {
    m_stopRequested = true;
    return;
  }
  if (m_states.empty() || !m_states[0].running)
    return;
  m_host = &host;
  m_ticking = true; // an action told that it ends may ask for this again
  halt(0);
  m_ticking = false;
  m_stopRequested = false;
  m_host = nullptr;
}

void BehaviorRun::setTree(std::shared_ptr<const BehaviorTree> tree, BehaviorHost &host) {
  if (!tree || tree == m_tree)
    return;
  if (!m_tree->sameShape(*tree)) {
    stop(host);
    m_states.assign(tree->nodes.size(), NodeState());
  }
  m_tree = std::move(tree);
}

BehaviorStatus BehaviorRun::tickNode(int node) {
  // In the middle of the turn its script asked for the end, or destroyed the entity
  if (m_stopRequested || !m_host->valid(m_entity))
    return Status::Failure;
  NodeState &state = m_states[node];
  if (at(node).instant && state.turn == m_turn)
    return state.status; // asked again in the same turn (see couldBegin): the answer is the same
  if (!state.running)
    begin(node);
  state.turn = m_turn;
  state.running = true;
  const Status status = update(node);
  state.status = status;
  if (status != Status::Running && state.running) {
    if (at(node).type->type == Type::Move || at(node).type->type == Type::Patrol)
      endMove(node);
    state.running = false;
    state.ended = m_time;
  }
  return status;
}

void BehaviorRun::begin(int node) {
  NodeState &state = m_states[node];
  state.child = 0;
  state.count = 0;
  state.began = m_time;
  state.next = 0.0;
  state.number = -1.0f;
  state.text.clear();
  state.done.assign(at(node).children.size(), 0);
  state.call = BehaviorCall();
  if (at(node).type->type == Type::Wait) {
    const float least = number(node, "seconds");
    state.next = m_time + randomBetween(least, number(node, "upTo"));
  }
}

void BehaviorRun::halt(int node) {
  NodeState &state = m_states[node];
  if (!state.running)
    return;
  state.running = false; // first: what the action's script does about it finds the node ended
  state.status = Status::Failure;
  state.ended = m_time;
  for (int child : at(node).children)
    halt(child);
  switch (at(node).type->type) {
  case Type::Cooldown:
    if (state.child == 1)
      state.readyAt = m_time + number(node, "seconds");
    break;
  case Type::Move:
  case Type::Patrol:
    endMove(node);
    break;
  case Type::Action:
    state.call.stopped = true;
    m_host->action(m_entity, state.call);
    break;
  default:
    break;
  }
}

BehaviorStatus BehaviorRun::update(int node) {
  const BehaviorNode &entry = at(node);
  NodeState &state = m_states[node];
  const auto result = [](bool works) { return works ? Status::Success : Status::Failure; };
  const auto child = [&]() { return entry.children.front(); };
  switch (entry.type->type) {
  case Type::Selector:
    return updateSelector(node);
  case Type::Sequence:
    return updateSequence(node);
  case Type::Parallel:
    return updateParallel(node);
  case Type::Random:
    return updateRandom(node);

  case Type::Invert: {
    const Status status = tickNode(child());
    return status == Status::Running ? status : result(status == Status::Failure);
  }
  case Type::Succeed:
    return tickNode(child()) == Status::Running ? Status::Running : Status::Success;
  case Type::Repeat: {
    const Status status = tickNode(child());
    if (status != Status::Success)
      return status;
    const float times = number(node, "times");
    // The next time is on the next turn: a child that ends at once does not hold the game
    return ++state.count >= times && times > 0.0f ? Status::Success : Status::Running;
  }
  case Type::Cooldown: {
    if (state.child == 0) {
      // A child whose checks do not pass never began, so there is nothing to wait after
      if (m_time < state.readyAt || !couldBegin(child()))
        return Status::Failure;
      state.child = 1;
    }
    const Status status = tickNode(child());
    if (status != Status::Running)
      state.readyAt = m_time + number(node, "seconds");
    return status;
  }
  case Type::Limit: {
    if (m_time - state.began >= number(node, "seconds") && m_states[child()].running) {
      halt(child());
      return Status::Failure;
    }
    return tickNode(child());
  }
  case Type::Chance:
    if (state.child == 0) {
      if (randomBetween(0.0f, 100.0f) >= number(node, "percent"))
        return Status::Failure;
      state.child = 1;
    }
    return tickNode(child());

  case Type::See:
    return updateSee(node);
  case Type::Near: {
    glm::vec3 point;
    Entity target;
    if (!resolveTarget(node, "target", point, target))
      return Status::Failure;
    const float distance = glm::distance(point, m_host->position(m_entity));
    const float limit = number(node, "distance");
    return result(entry.value("when") == nlohmann::json("farther") ? distance > limit : distance <= limit);
  }
  case Type::Check:
    return result(checkMemory(node));
  case Type::Condition:
    return result(m_host->condition(m_entity, text(node, "name"), text(node, "with")));

  case Type::Action:
    return updateAction(node);
  case Type::Wait:
    return m_time >= state.next ? Status::Success : Status::Running;
  case Type::Move: {
    glm::vec3 point;
    Entity target;
    if (!resolveTarget(node, "target", point, target))
      return Status::Failure;
    return updateMove(node, point, number(node, "within"), flag(node, "nearest"));
  }
  case Type::Patrol:
    return updatePatrol(node);
  case Type::Face: {
    glm::vec3 point;
    Entity target;
    if (!resolveTarget(node, "target", point, target))
      return Status::Failure;
    const float left = m_host->turnTowards(m_entity, point, number(node, "speed") * m_deltaTime);
    return left <= std::max(number(node, "angle"), 0.01f) ? Status::Success : Status::Running;
  }
  case Type::Trigger:
    return updateTrigger(node);
  case Type::Set: {
    const std::string key = memoryName(node, "key");
    BehaviorValue given = value(node, "value");
    if (std::holds_alternative<std::monostate>(given))
      m_memory.erase(key);
    else
      m_memory[key] = std::move(given);
    return Status::Success;
  }
  case Type::Tree:
    return tickNode(child());
  }
  return Status::Failure;
}

// --- Nodes with several children -----------------------------------------------------------------------------------

bool BehaviorRun::couldBegin(int node) {
  const BehaviorNode &entry = at(node);
  if (entry.instant)
    return tickNode(node) == Status::Success;
  if (!entry.gated)
    return true;
  switch (entry.type->type) {
  case Type::Sequence:
    for (int child : entry.children) {
      if (!couldBegin(child))
        return false;
      if (!at(child).instant)
        break;
    }
    return true;
  case Type::Parallel:
    return std::all_of(entry.children.begin(), entry.children.end(),
                       [&](int child) { return !at(child).instant || couldBegin(child); });
  case Type::Cooldown:
    return m_time >= m_states[node].readyAt && couldBegin(entry.children.front());
  default: // one that does any of its children
    return std::any_of(entry.children.begin(), entry.children.end(), [&](int child) { return couldBegin(child); });
  }
}

bool BehaviorRun::isCommitted(int node) const {
  if (!m_states[node].running)
    return false;
  const Type type = at(node).type->type;
  if ((type == Type::Action || type == Type::Trigger) && flag(node, "finish"))
    return true;
  return std::any_of(at(node).children.begin(), at(node).children.end(), [&](int child) { return isCommitted(child); });
}

BehaviorStatus BehaviorRun::updateSelector(int node) {
  const std::vector<int> &children = at(node).children;
  NodeState &state = m_states[node];
  const int count = static_cast<int>(children.size());
  if (state.child < count && m_states[children[state.child]].running && flag(node, "recheck") &&
      !isCommitted(children[state.child])) {
    for (int i = 0; i < state.child; ++i) {
      const int before = children[i];
      if (!at(before).gated || m_time < m_states[before].retryAt || !couldBegin(before))
        continue;
      // What runs ends before the other begins: both may walk, or play an animation
      halt(children[state.child]);
      state.child = i;
      break;
    }
  }
  for (; state.child < count; ++state.child) {
    const int child = children[state.child];
    const Status status = tickNode(child);
    if (status != Status::Failure)
      return status;
    // Its checks pass and yet it failed: they would interrupt what comes after it on every turn, to fail again
    if (at(child).gated && couldBegin(child))
      m_states[child].retryAt = m_time + kRetryAfter;
  }
  return Status::Failure;
}

BehaviorStatus BehaviorRun::updateSequence(int node) {
  const std::vector<int> &children = at(node).children;
  NodeState &state = m_states[node];
  const int count = static_cast<int>(children.size());
  if (state.child < count && m_states[children[state.child]].running && flag(node, "recheck") &&
      !isCommitted(children[state.child])) {
    for (int i = 0; i < state.child; ++i) {
      if (at(children[i]).instant && tickNode(children[i]) != Status::Success) {
        halt(children[state.child]);
        return Status::Failure;
      }
    }
  }
  for (; state.child < count; ++state.child) {
    const Status status = tickNode(children[state.child]);
    if (status != Status::Success)
      return status;
  }
  return Status::Success;
}

BehaviorStatus BehaviorRun::updateParallel(int node) {
  const std::vector<int> &children = at(node).children;
  NodeState &state = m_states[node];
  const bool any = at(node).value("until") == nlohmann::json("any");
  int working = 0, ended = 0;
  bool failed = false;
  // The checks first, so nothing begins under one that does not pass
  for (int pass = 0; pass < 2 && !failed; ++pass) {
    for (size_t i = 0; i < children.size() && !failed; ++i) {
      if (at(children[i]).instant != (pass == 0))
        continue;
      if (!at(children[i]).instant && state.done[i]) {
        ++ended;
        continue;
      }
      const Status status = tickNode(children[i]);
      failed = status == Status::Failure;
      if (at(children[i]).instant)
        continue;
      state.done[i] = status == Status::Success;
      ++(status == Status::Success ? ended : working);
    }
  }
  if (!failed && working > 0 && !(any && ended > 0))
    return Status::Running;
  for (int child : children)
    halt(child);
  return failed ? Status::Failure : Status::Success;
}

BehaviorStatus BehaviorRun::updateRandom(int node) {
  const std::vector<int> &children = at(node).children;
  NodeState &state = m_states[node];
  if (state.count > 0 && m_states[children[state.child]].running) {
    const Status status = tickNode(children[state.child]);
    if (status != Status::Failure)
      return status;
  }
  for (;;) {
    float total = 0.0f;
    for (size_t i = 0; i < children.size(); ++i)
      total += state.done[i] ? 0.0f : at(children[i]).weight;
    if (total <= 0.0f)
      return Status::Failure;
    float pick = randomBetween(0.0f, total);
    int chosen = -1;
    for (size_t i = 0; i < children.size(); ++i) {
      if (state.done[i] || at(children[i]).weight <= 0.0f)
        continue;
      chosen = static_cast<int>(i);
      pick -= at(children[i]).weight;
      if (pick < 0.0f)
        break;
    }
    state.child = chosen;
    state.done[chosen] = 1;
    ++state.count;
    const Status status = tickNode(children[chosen]);
    if (status != Status::Failure)
      return status;
  }
}

// --- Checks ----------------------------------------------------------------------------------------------------------

BehaviorStatus BehaviorRun::updateSee(int node) {
  NodeState &state = m_states[node];
  glm::vec3 point;
  Entity target;
  if (!resolveTarget(node, "target", point, target) || target == -1)
    return Status::Failure;
  if (m_time - state.looked >= kLookEvery) {
    // The first look at a random moment, so the enemies of a scene do not all look in the same frame
    state.looked = state.looked < 0.0 ? m_time - randomBetween(0.0f, static_cast<float>(kLookEvery)) : m_time;
    state.sees = m_host->canSee(m_entity, target, number(node, "range"), number(node, "angle"), number(node, "eye"));
  }
  if (state.sees) {
    state.lastSeen = m_time;
    const std::string store = memoryName(node, "store");
    if (!store.empty())
      m_memory[store] = point;
    return Status::Success;
  }
  const float remember = number(node, "remember");
  return remember > 0.0f && m_time - state.lastSeen <= remember ? Status::Success : Status::Failure;
}

bool BehaviorRun::checkMemory(int node) {
  const BehaviorValue *found = recall(memoryName(node, "key"));
  const std::string is = at(node).value("is").get<std::string>();
  bool set = found && !std::holds_alternative<std::monostate>(*found);
  if (set && std::holds_alternative<bool>(*found))
    set = std::get<bool>(*found);
  if (is == "set" || is == "unset")
    return set == (is == "set");
  const BehaviorValue other = value(node, "value");
  const BehaviorValue own = found ? *found : BehaviorValue();
  if (is == "equal" || is == "different")
    return (own == other) == (is == "equal");
  const float *a = std::get_if<float>(&own);
  const float *b = std::get_if<float>(&other);
  return a && b && (is == "less" ? *a < *b : *a > *b);
}

// --- Actions ---------------------------------------------------------------------------------------------------------

BehaviorStatus BehaviorRun::updateAction(int node) {
  NodeState &state = m_states[node];
  if (state.call.name.empty()) {
    state.call.name = text(node, "name");
    state.call.with = text(node, "with");
  }
  state.call.time = static_cast<float>(m_time - state.began);
  state.call.deltaTime = m_deltaTime;
  return m_host->action(m_entity, state.call);
}

BehaviorStatus BehaviorRun::updateMove(int node, const glm::vec3 &goal, float within, bool nearest) {
  NodeState &state = m_states[node];
  if (groundDistance(goal, m_host->position(m_entity)) <= within)
    return Status::Success;
  const bool first = state.count == 0;
  if (first) {
    const float speed = number(node, "speed");
    if (speed > 0.0f) {
      if (m_speedsSet++ == 0)
        m_ownSpeed = m_host->agentSpeed(m_entity); // given back when the last one that changed it ends
      state.number = speed;
      m_host->setAgentSpeed(m_entity, speed);
    }
  }
  if (first || (m_time >= state.next && glm::distance(goal, state.point) > kPathMoved)) {
    ++state.count;
    state.point = goal;
    state.next = m_time + kPathEvery;
    // A target in the air, or off the map for a moment, is followed to where it last stood
    if (!m_host->moveTo(m_entity, goal)) {
      if (first)
        warnOnce(node, "it cannot walk there: it needs a NavAgent, and a navigation map with ground near the target");
      if (first && !nearest)
        return Status::Failure;
      state.point = glm::vec3(1.0e9f); // asks again, also of a target that stays there
      return Status::Running;
    }
  }
  const std::string agent = m_host->agentState(m_entity);
  if (agent == "unreachable")
    return nearest ? Status::Running : Status::Failure;
  // The agent stopped as near as it goes: it is there, unless the target has moved since
  return agent == "arrived" && glm::distance(goal, state.point) <= kPathMoved ? Status::Success : Status::Running;
}

void BehaviorRun::endMove(int node) {
  NodeState &state = m_states[node];
  if (state.count == 0)
    return;
  state.count = 0;
  m_host->stopMoving(m_entity);
  if (std::exchange(state.number, -1.0f) >= 0.0f && --m_speedsSet == 0)
    m_host->setAgentSpeed(m_entity, m_ownSpeed);
}

BehaviorStatus BehaviorRun::updatePatrol(int node) {
  NodeState &state = m_states[node];
  const std::vector<std::string> names = splitNames(text(node, "points"));
  const int count = static_cast<int>(names.size());
  if (count == 0)
    return Status::Failure;
  if (state.child == 0) {
    state.child = 1;
    if (flag(node, "random") && count > 1) {
      // Any but the one it is at
      const int step = std::uniform_int_distribution<int>(1, count - 1)(Random::generator());
      state.place = state.place < 0 ? step - 1 : (state.place + step) % count;
    } else {
      state.place = (state.place + 1) % count;
    }
  }
  const std::string &name = names[state.place % count];
  const Entity point = m_host->find(m_entity, name);
  if (point == -1) {
    warnOnce(node, "there is no \"" + name + "\" to patrol to");
    return Status::Failure;
  }
  return updateMove(node, m_host->position(point), 0.0f, false);
}

BehaviorStatus BehaviorRun::updateTrigger(int node) {
  NodeState &state = m_states[node];
  const std::string layer = text(node, "layer");
  if (state.child == 0) {
    state.text = m_host->animationState(m_entity, layer);
    if (!m_host->trigger(m_entity, text(node, "name"))) {
      warnOnce(node, "it has no animation state machine to trigger");
      return Status::Failure;
    }
    state.child = 1;
    return flag(node, "wait") ? Status::Running : Status::Success;
  }
  const std::string now = m_host->animationState(m_entity, layer);
  if (state.child == 1) {
    if (now == state.text) // no transition took it yet: one that never does is a failure
      return m_time - state.began < kStateBegins ? Status::Running : Status::Failure;
    state.text = now;
    state.child = 2;
  }
  return now == state.text ? Status::Running : Status::Success;
}

// --- Values ----------------------------------------------------------------------------------------------------------

const BehaviorValue *BehaviorRun::recall(const std::string &name) const {
  auto it = std::as_const(m_memory).find(name);
  if (it == m_memory.end()) {
    it = m_tree->values.find(name);
    if (it == m_tree->values.end())
      return nullptr;
  }
  const BehaviorEntity *entity = std::get_if<BehaviorEntity>(&it->second);
  return entity && !m_host->valid(entity->id) ? nullptr : &it->second; // one that is gone is nothing
}

BehaviorValue BehaviorRun::value(int node, const char *field) const {
  const nlohmann::json &written = at(node).value(field);
  if (written.is_string() && isReference(written.get_ref<const std::string &>())) {
    const BehaviorValue *found = recall(written.get_ref<const std::string &>().substr(1));
    return found ? *found : BehaviorValue();
  }
  return behaviorValue(written);
}

float BehaviorRun::number(int node, const char *field) {
  const BehaviorValue found = value(node, field);
  if (const float *number = std::get_if<float>(&found))
    return std::max(*number, 0.0f);
  const std::string written = at(node).value(field).get<std::string>();
  warnOnce(node, "it has no number \"" + written.substr(1) + "\" in its memory (" + field + ")");
  for (const BehaviorField &entry : at(node).type->fields)
    if (std::string_view(entry.name) == field)
      return entry.initial.get<float>();
  return 0.0f;
}

std::string BehaviorRun::text(int node, const char *field) const {
  const BehaviorValue found = value(node, field);
  return std::holds_alternative<std::monostate>(found) ? std::string() : describeBehaviorValue(found);
}

std::string BehaviorRun::memoryName(int node, const char *field) const {
  const std::string name = at(node).value(field).get<std::string>();
  return isReference(name) ? name.substr(1) : name;
}

bool BehaviorRun::flag(int node, const char *field) const { return at(node).value(field).get<bool>(); }

bool BehaviorRun::resolveTarget(int node, const char *field, glm::vec3 &point, Entity &entity) const {
  const BehaviorValue found = value(node, field);
  entity = -1;
  if (const glm::vec3 *place = std::get_if<glm::vec3>(&found)) {
    point = *place;
    return true;
  }
  if (const BehaviorEntity *kept = std::get_if<BehaviorEntity>(&found))
    entity = kept->id;
  else if (const std::string *name = std::get_if<std::string>(&found))
    entity = m_host->find(m_entity, *name);
  if (entity == -1)
    return false;
  point = m_host->position(entity);
  return true;
}

void BehaviorRun::warnOnce(int node, const std::string &message) {
  if (m_states[node].warned)
    return;
  m_states[node].warned = true;
  m_host->warn(m_entity, m_tree->files[at(node).file] + ", node " + std::to_string(at(node).number + 1) + " (" +
                             at(node).type->label + "): " + message);
}
