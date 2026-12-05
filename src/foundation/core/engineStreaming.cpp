// Engine: streaming of scenes by distance (see systems/streamingSystem.h) and the bounds of a scene.

#include "foundation/core/engine.h"

#include "components/model.h"
#include "components/name.h"
#include "components/transform.h"
#include "foundation/core/logger.h"
#include "rendering/resources/mesh.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include "systems/transformSystem.h"
#include <limits>

// A switch of the active scene made since the last frame is applied first: the call made after it wins (the override)
bool Engine::startStreaming(std::string_view worldPath, Entity focus) {
  syncSceneWorld();
  m_worldFromScene = false; // the script's (or the editor's) world: a later switch to a scene without one keeps it
  return m_systemManager.getSystem<StreamingSystem>().start(worldPath, focus);
}

void Engine::stopStreaming(bool unloadAreas) {
  syncSceneWorld();
  m_worldFromScene = false;
  m_systemManager.getSystem<StreamingSystem>().stop(unloadAreas);
}

bool Engine::isStreaming() const { return m_systemManager.getSystem<StreamingSystem>().isActive(); }

void Engine::setStreamingFocus(Entity focus) { m_systemManager.getSystem<StreamingSystem>().setFocus(focus); }

std::vector<StreamingArea> Engine::streamingAreas() const {
  return m_systemManager.getSystem<StreamingSystem>().areas();
}

const std::string &Engine::streamingError() const { return m_systemManager.getSystem<StreamingSystem>().error(); }

StreamingWorld Engine::streamingWorld() const { return m_systemManager.getSystem<StreamingSystem>().world(); }

const std::string &Engine::streamingWorldPath() const {
  return m_systemManager.getSystem<StreamingSystem>().worldPath();
}

bool Engine::setStreamingWorld(const StreamingWorld &world, std::string *error) {
  return m_systemManager.getSystem<StreamingSystem>().setWorld(world, error);
}

SceneWorld Engine::sceneWorld(std::string_view path) const {
  const int id = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  const EntityManager::Scene *scene = m_entityManager.findScene(id);
  return scene ? scene->world : SceneWorld{};
}

bool Engine::setSceneWorld(std::string_view path, const SceneWorld &world) {
  if (isTesting())
    return false; // the scene is the game's while it is played
  const int id = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  const EntityManager::Scene *scene = m_entityManager.findScene(id);
  if (!scene)
    return false;
  if (scene->world == world)
    return true;
  beginCheckpoint(); // one undo step, as an entity edit is
  m_entityManager.setSceneWorld(id, world);
  endCheckpoint();
  if (id == m_entityManager.activeScene())
    applySceneWorld();
  return true;
}

void Engine::applySceneWorld() {
  m_worldScene = m_entityManager.activeScene();
  const EntityManager::Scene *active = m_entityManager.findScene(m_worldScene);
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  if (!active || active->world.world.empty()) {
    // A scene without a world ends the streaming a scene started (what is loaded stays open, as a scene switch leaves
    // it). One a script or the editor started keeps going: the explicit call wins until a scene with a world of its own
    // becomes active.
    if (streaming.isActive() && m_worldFromScene)
      streaming.reset();
    m_worldFromScene = false;
    return;
  }
  // The focus by name: the scene's own entity first, else any (a player the game spawns has no scene). One not there
  // yet is looked for again while the world runs (syncSceneWorld); the camera measures until then.
  m_worldFocusName = active->world.focus;
  Entity focus = -1;
  if (!m_worldFocusName.empty()) {
    for (Entity entity : m_entityManager.entitiesOf(active->id)) {
      const Name *name = tryGet<Name>(entity);
      if (name && name->name == m_worldFocusName) {
        focus = entity;
        break;
      }
    }
    if (focus == -1)
      focus = find(m_worldFocusName).id();
    if (focus == -1)
      LOG_I("[Streaming] %s: no entity named %s yet; the active camera measures the world until there is one",
            active->path.c_str(), m_worldFocusName.c_str());
  }
  // The same world already streaming keeps its areas (and its pins): only the focus is set. Paths are compared as
  // files, so "worlds/demo.json" and the resolved path of the same file are one world.
  if (streaming.isActive() &&
      SceneSerializer::sceneKey(streaming.worldPath()) == SceneSerializer::sceneKey(active->world.world)) {
    streaming.setFocus(focus);
    m_worldFromScene = true;
    return;
  }
  // The previous scene's world ends even when this one cannot start (a typo in its file name), so it does not keep
  // streaming under a scene that names another
  if (streaming.isActive() && m_worldFromScene)
    streaming.reset();
  m_worldFromScene = streaming.start(active->world.world, focus); // logs why when the file is not a valid world
}

void Engine::syncSceneWorld() {
  if (m_entityManager.activeScene() != m_worldScene) {
    applySceneWorld();
    return;
  }
  // The scene's focus not there (spawned later, deleted, undone): looked for again a few times a second
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  if (!m_worldFromScene || m_worldFocusName.empty() || !streaming.isActive() ||
      m_entityManager.isAlive(streaming.focus()) || ++m_worldFocusFrames % 15 != 0)
    return;
  const Entity focus = find(m_worldFocusName).id();
  if (focus != -1)
    streaming.setFocus(focus);
}

void Engine::onAreaLoaded(std::function<void(const std::string &)> listener) {
  m_systemManager.getSystem<StreamingSystem>().onAreaLoaded(std::move(listener));
}

void Engine::onAreaUnloaded(std::function<void(const std::string &)> listener) {
  m_systemManager.getSystem<StreamingSystem>().onAreaUnloaded(std::move(listener));
}

std::optional<std::pair<glm::vec3, glm::vec3>> Engine::sceneBounds(std::string_view path) {
  const int scene = m_entityManager.findSceneByKey(SceneSerializer::sceneKey(std::string(path)));
  if (scene == -1)
    return std::nullopt;
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = m_systemManager.getSystem<TransformSystem>();
  glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
  bool any = false;
  for (Entity entity : m_entityManager.entitiesOf(scene)) {
    const Model *model = tryGet<Model>(entity);
    const Transform *transform = tryGet<Transform>(entity);
    if (!model || !transform)
      continue;
    const Mesh &mesh = resources.getMesh(model->meshHandle);
    const glm::mat4 matrix = transformSystem.calculateModelMatrix(*transform);
    // The eight corners of the model's own box, in the world, boxed along its axes
    for (int corner = 0; corner < 8; ++corner) {
      const glm::vec3 local(corner & 1 ? mesh.getBoundsMax().x : mesh.getBoundsMin().x,
                            corner & 2 ? mesh.getBoundsMax().y : mesh.getBoundsMin().y,
                            corner & 4 ? mesh.getBoundsMax().z : mesh.getBoundsMin().z);
      const glm::vec3 world = glm::vec3(matrix * glm::vec4(local, 1.0f));
      low = glm::min(low, world);
      high = glm::max(high, world);
    }
    any = true;
  }
  if (!any)
    return std::nullopt;
  return std::make_pair(low, high);
}

void Engine::pinStreamingArea(std::string_view scene, bool pinned) {
  m_systemManager.getSystem<StreamingSystem>().pin(scene, pinned);
}

bool Engine::isStreamingAreaPinned(std::string_view scene) const {
  return m_systemManager.getSystem<StreamingSystem>().isPinned(scene);
}
