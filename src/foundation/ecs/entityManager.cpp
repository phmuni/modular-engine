
// Entity creation and destruction.

#include "foundation/ecs/entityManager.h"
#include <algorithm>
#include <iterator>

const char *areaLoadModeName(AreaLoadMode mode) {
  switch (mode) {
  case AreaLoadMode::Always:
    return "always";
  case AreaLoadMode::Distance:
    return "distance";
  case AreaLoadMode::Script:
    return "script";
  }
  return "distance";
}

std::optional<AreaLoadMode> areaLoadModeFromName(std::string_view name) {
  if (name == "always")
    return AreaLoadMode::Always;
  if (name == "distance")
    return AreaLoadMode::Distance;
  if (name == "script")
    return AreaLoadMode::Script;
  return std::nullopt;
}

Entity EntityManager::createEntity() {
  Entity entity = m_nextEntity++;
  m_activeEntities.insert(entity);
  if (m_creatingRuntime) {
    m_runtimeEntities.insert(entity);
  } else {
    int scene = m_creatingInto != -1 && findScene(m_creatingInto) ? m_creatingInto : m_activeScene;
    if (scene == -1)
      scene = openScene("", "");
    m_sceneOf[entity] = scene;
  }
  return entity;
}

void EntityManager::destroyEntity(Entity entity) {
  m_activeEntities.erase(entity);
  m_runtimeEntities.erase(entity);
  m_sceneOf.erase(entity);
}

void EntityManager::restore(const EntityManager &saved, bool wholeScenes) {
  const Entity next = std::max(m_nextEntity, saved.m_nextEntity);
  const int nextScene = std::max(m_nextScene, saved.m_nextScene);
  const bool creatingRuntime = m_creatingRuntime;
  const int creatingInto = m_creatingInto;
  std::vector<Scene> scenes = std::move(m_scenes);
  std::optional<Scene> gameScene = std::move(m_gameScene);
  const int active = m_activeScene;
  *this = saved;
  m_nextEntity = next;
  m_nextScene = nextScene;
  m_creatingRuntime = creatingRuntime;
  m_creatingInto = creatingInto;
  if (!wholeScenes) {
    m_scenes = std::move(scenes);
    m_gameScene = std::move(gameScene);
    // The scenes stay open, but what they say about their areas/focus is part of the edit being undone or redone
    for (Scene &scene : m_scenes)
      if (const Scene *saidBefore = saved.findScene(scene.id)) {
        scene.world = saidBefore->world;
        scene.kind = saidBefore->kind;
      }
    m_activeScene = active;
    for (auto it = m_sceneOf.begin(); it != m_sceneOf.end();) { // a scene closed since: drop its entities
      if (findScene(it->second)) {
        ++it;
      } else {
        m_activeEntities.erase(it->first);
        it = m_sceneOf.erase(it);
      }
    }
  }
}

const EntityManager::Scene *EntityManager::findScene(int id) const {
  if (m_gameScene && m_gameScene->id == id)
    return &*m_gameScene;
  for (const Scene &scene : m_scenes)
    if (scene.id == id)
      return &scene;
  return nullptr;
}

int EntityManager::findSceneByKey(const std::string &key) const {
  for (const Scene &scene : m_scenes)
    if (scene.key == key)
      return scene.id;
  return -1;
}

int EntityManager::findAnySceneByKey(const std::string &key) const {
  if (m_gameScene && m_gameScene->key == key)
    return m_gameScene->id;
  return findSceneByKey(key);
}

void EntityManager::setActiveScene(int id) {
  for (const Scene &scene : m_scenes)
    if (scene.id == id) {
      m_activeScene = id;
      return;
    }
}

int EntityManager::openScene(std::string path, std::string key) {
  const int id = m_nextScene++;
  m_scenes.push_back(Scene{id, std::move(path), std::move(key)});
  if (m_activeScene == -1)
    m_activeScene = id;
  return id;
}

void EntityManager::setScenePath(int id, std::string path, std::string key) {
  if (m_gameScene && m_gameScene->id == id) {
    m_gameScene->path = std::move(path);
    m_gameScene->key = std::move(key);
    return;
  }
  for (Scene &scene : m_scenes)
    if (scene.id == id) {
      scene.path = std::move(path);
      scene.key = std::move(key);
    }
}

void EntityManager::setSceneWorld(int id, SceneWorld world) {
  for (Scene &scene : m_scenes)
    if (scene.id == id)
      scene.world = std::move(world);
}

void EntityManager::setSceneKind(int id, std::string kind) {
  for (Scene &scene : m_scenes)
    if (scene.id == id)
      scene.kind = std::move(kind);
}

void EntityManager::closeScene(int id) {
  if (m_gameScene && m_gameScene->id == id) {
    closeGameScene();
    return;
  }
  m_scenes.erase(std::remove_if(m_scenes.begin(), m_scenes.end(), [&](const Scene &scene) { return scene.id == id; }),
                 m_scenes.end());
  for (auto it = m_sceneOf.begin(); it != m_sceneOf.end();)
    it = it->second == id ? m_sceneOf.erase(it) : std::next(it);
  if (m_activeScene == id)
    m_activeScene = m_scenes.empty() ? -1 : m_scenes.front().id;
}

void EntityManager::closeAllScenes() {
  const int gameId = gameSceneId();
  m_scenes.clear();
  for (auto it = m_sceneOf.begin(); it != m_sceneOf.end();)
    it = (gameId != -1 && it->second == gameId) ? std::next(it) : m_sceneOf.erase(it);
  m_activeScene = -1;
}

bool EntityManager::isInGame(Entity entity) const {
  if (!m_gameScene)
    return false;
  auto it = m_sceneOf.find(entity);
  return it != m_sceneOf.end() && it->second == m_gameScene->id;
}

int EntityManager::openGameScene(std::string path, std::string key) {
  closeGameScene();
  const int id = m_nextScene++;
  m_gameScene = Scene{id, std::move(path), std::move(key)};
  return id;
}

void EntityManager::closeGameScene() {
  if (!m_gameScene)
    return;
  const int id = m_gameScene->id;
  m_gameScene.reset();
  for (auto it = m_sceneOf.begin(); it != m_sceneOf.end();)
    it = it->second == id ? m_sceneOf.erase(it) : std::next(it);
}

int EntityManager::sceneOf(Entity entity) const {
  auto it = m_sceneOf.find(entity);
  return it == m_sceneOf.end() ? -1 : it->second;
}

void EntityManager::setSceneOf(Entity entity, int id) {
  if (m_activeEntities.count(entity) && !m_runtimeEntities.count(entity) && findScene(id))
    m_sceneOf[entity] = id;
}

std::vector<Entity> EntityManager::entitiesOf(int id) const {
  std::vector<Entity> entities;
  for (const auto &[entity, scene] : m_sceneOf)
    if (scene == id)
      entities.push_back(entity);
  std::sort(entities.begin(), entities.end());
  return entities;
}
