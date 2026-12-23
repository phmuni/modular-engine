// Who owns what a script opens: see scriptOwnership.h.

#include "scripting/scriptOwnership.h"

#include "engine/engine.h"
#include "systems/scene/sceneSerializer.h"
#include <filesystem>
#include <vector>

bool ScriptOwnership::loadDocument(const std::string &path) {
  const bool wasLoaded = m_engine.ui().isLoaded(path);
  if (!m_engine.ui().load(path))
    return false;
  Holders &holders = m_documents[path];
  // A document that was already open and nobody here noted was opened by C++ or by the game: it is not the entity's
  if (m_current != -1 && wasLoaded && holders.empty())
    holders.global = true;
  holders.add(m_current);
  if (m_current != -1)
    m_owners[m_current].documents.insert(path);
  return true;
}

bool ScriptOwnership::unloadDocument(const std::string &path) {
  m_documents.erase(path);
  return m_engine.ui().unload(path);
}

Menu &ScriptOwnership::openMenu(const std::string &path, const MenuOptions &options) {
  const std::string name = options.name.empty() ? std::filesystem::path(path).stem().string() : options.name;
  const Menu *before = m_engine.getSystemManager().getSystem<MenuSystem>().find(name);
  const bool wasOpen = before && before->isOpen();
  Menu &menu = m_engine.ui().menu(path, options);
  Holders &holders = m_menus[menu.name()];
  if (!wasOpen)
    holders = Holders{}; // opened anew: whoever opens it now holds it, not who did before it was closed
  else if (m_current != -1 && holders.empty())
    holders.global = true; // open already, and not by an entity script
  holders.add(m_current);
  if (m_current != -1)
    m_owners[m_current].menus.insert(menu.name());
  return menu;
}

uint32_t ScriptOwnership::playMusic(std::string_view path, float volume, bool loop) {
  const uint32_t handle = m_engine.sound().playMusic(path, volume, loop);
  if (m_current != -1 && handle != 0)
    m_owners[m_current].music = handle;
  return handle;
}

uint32_t ScriptOwnership::pushMusic(std::string_view path, const MusicOptions &options) {
  const uint32_t handle = m_engine.sound().pushMusic(path, options);
  if (m_current != -1 && handle != 0)
    m_owners[m_current].pushed.insert(handle);
  return handle;
}

int ScriptOwnership::after(float seconds, std::function<void()> action) {
  if (m_current != -1)
    m_owners[m_current];
  return m_engine.time().after(seconds, std::move(action), m_current);
}

int ScriptOwnership::every(float seconds, std::function<void()> action) {
  if (m_current != -1)
    m_owners[m_current];
  return m_engine.time().every(seconds, std::move(action), m_current);
}

int ScriptOwnership::tweenValue(float from, float to, float seconds, Ease ease, std::function<void(float)> onValue,
                                std::function<void()> onComplete) {
  if (m_current != -1)
    m_owners[m_current];
  return m_engine.tween().value(from, to, seconds, ease, std::move(onValue), std::move(onComplete), m_current);
}

bool ScriptOwnership::onClick(const std::string &id, std::function<void()> handler) {
  if (m_current != -1)
    m_owners[m_current];
  return m_engine.ui().onClick(id, std::move(handler), m_current);
}

std::shared_ptr<UiModel> ScriptOwnership::model(const std::string &name, const ModelValue &initial,
                                                UiModel::Events events) {
  std::shared_ptr<UiModel> model = m_engine.ui().model(name, initial, std::move(events));
  if (!model)
    return nullptr;
  m_models[name] = m_current;
  if (m_current != -1)
    m_owners[m_current].models.insert(name);
  return model;
}

bool ScriptOwnership::removeModel(const std::string &name) {
  m_models.erase(name);
  return m_engine.ui().removeModel(name);
}

bool ScriptOwnership::loadArea(const std::string &path) {
  const std::string key = SceneSerializer::sceneKey(path);
  const bool wasOpen = m_engine.getEntityManager().findSceneByKey(key) != -1;
  if (!m_engine.streaming().load(path))
    return false;
  Holders &holders = m_areas[key];
  if (m_current != -1 && wasOpen && holders.empty())
    holders.global = true;
  holders.add(m_current);
  if (m_current != -1)
    m_owners[m_current].areas.insert(key);
  return true;
}

bool ScriptOwnership::unloadArea(const std::string &path) {
  m_areas.erase(SceneSerializer::sceneKey(path));
  return m_engine.streaming().unload(path);
}

void ScriptOwnership::loadSceneAdditive(const std::string &path) {
  const std::string key = SceneSerializer::sceneKey(path);
  const bool wasOpen = m_engine.getEntityManager().findSceneByKey(key) != -1;
  m_engine.loadSceneAdditive(path);
  Holders &holders = m_areas[key];
  if (m_current != -1 && wasOpen && holders.empty())
    holders.global = true;
  holders.add(m_current);
  if (m_current != -1)
    m_owners[m_current].areas.insert(key);
}

void ScriptOwnership::clearAreas() {
  m_areas.clear();
  for (auto &[owner, holdings] : m_owners)
    holdings.areas.clear();
}

void ScriptOwnership::release(Entity owner) {
  if (owner == -1)
    return;
  m_engine.time().cancelOwned(owner);
  m_engine.tween().cancelOwned(owner);
  m_engine.ui().dropClicks(owner);
  auto found = m_owners.find(owner);
  if (found == m_owners.end())
    return;
  const Holdings holdings = std::move(found->second);
  m_owners.erase(found);
  for (const std::string &path : holdings.documents) {
    auto it = m_documents.find(path);
    if (it == m_documents.end())
      continue;
    it->second.entities.erase(owner);
    if (it->second.empty()) {
      m_documents.erase(it);
      m_engine.ui().unload(path);
    }
  }
  for (const std::string &name : holdings.menus) {
    auto it = m_menus.find(name);
    if (it == m_menus.end())
      continue;
    it->second.entities.erase(owner);
    if (it->second.empty()) {
      m_menus.erase(it);
      if (Menu *menu = m_engine.getSystemManager().getSystem<MenuSystem>().find(name))
        menu->close();
    }
  }
  // After the documents above: RmlUi detaches what is still bound to a model it removes, and a document of this entity
  // that is closing is such a one
  for (const std::string &name : holdings.models) {
    auto it = m_models.find(name);
    if (it != m_models.end() && it->second == owner) {
      m_models.erase(it);
      m_engine.ui().removeModel(name);
    }
  }
  if (holdings.music != 0)
    m_engine.sound().stopMusic(holdings.music);
  for (uint32_t handle : holdings.pushed)
    m_engine.sound().popMusic(handle); // crossfades back to the track below
  for (const std::string &key : holdings.areas) {
    auto it = m_areas.find(key);
    if (it == m_areas.end())
      continue;
    it->second.entities.erase(owner);
    if (it->second.empty()) {
      m_areas.erase(it);
      m_engine.streaming().unload(key);
    }
  }
}

void ScriptOwnership::releaseDead() {
  std::vector<Entity> dead;
  for (const auto &entry : m_owners)
    if (!m_engine.entity(entry.first).valid())
      dead.push_back(entry.first);
  for (Entity owner : dead)
    release(owner);
}

void ScriptOwnership::releaseAll() {
  while (!m_owners.empty())
    release(m_owners.begin()->first);
}
