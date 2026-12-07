// Engine: streaming of scenes by distance (see systems/streamingSystem.h) and the bounds of a scene.

#include "foundation/core/engine.h"

#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/transform.h"
#include "foundation/core/logger.h"
#include "rendering/resources/mesh.h"
#include "systems/physicsSystem.h"
#include "systems/resourceSystem.h"
#include "systems/scriptSystem.h"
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

// --- Teleport ---------------------------------------------------------------------------------------------------------

bool Engine::teleport(Entity entity, const glm::vec3 &position, const TeleportOptions &options) {
  Transform *transform = isAlive(entity) ? m_componentManager.tryGet<Transform>(entity) : nullptr;
  if (!transform) {
    LOG_W("[Teleport] Entity %d does not exist (or has no Transform): nothing to move", entity);
    return false;
  }
  // The Transform is where it goes; physics hands a moved Transform over to its body or character on its next step
  transform->position = position;
  if (options.rotation)
    transform->rotation = *options.rotation;
  physics().setLinearVelocity(entity, glm::vec3(0.0f)); // a fall or a run does not go on at the destination
  physics().setAngularVelocity(entity, glm::vec3(0.0f));
  physics().stopCharacter(entity);
  if (m_componentManager.has<Parent>(entity))
    LOG_W("[Teleport] Entity %d has a parent: the position is taken in its parent's space, and the areas held loaded "
          "are the ones around that point as if it were in the world's. Teleport the root (the character)", entity);

  // The new teleport is set up before anything is told, so a listener that teleports again starts from it
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  const Entity replaced = m_teleportEntity != entity ? m_teleportEntity : -1; // the same entity again: one callback
  const bool wait = options.waitForAreas && streaming.isActive() && !isFrozen();
  m_teleportEntity = wait ? entity : -1;
  if (wait)
    streaming.hold(position);
  else
    streaming.release();
  if (replaced != -1)
    finishTeleport(replaced); // the one waiting is over: its entity is where it was sent
  if (!wait)
    finishTeleport(entity);
  else if (m_teleportEntity == entity)
    updateTeleport(); // nothing to wait for (every area there loaded already) ends it now
  return true;
}

void Engine::onTeleported(std::function<void(Entity)> listener) { m_teleportListeners.push_back(std::move(listener)); }

void Engine::onLockChanged(std::function<void(Entity, Entity)> listener) { m_lockListeners.push_back(std::move(listener)); }

// Each frame after streaming: over when the areas the destination needs are loaded (or failed), or when streaming
// stopped (another scene, the world ended)
void Engine::updateTeleport() {
  if (m_teleportEntity == -1)
    return;
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  const auto [needed, done] = streaming.holdProgress();
  if (streaming.isActive() && streaming.isHolding() && done < needed)
    return;
  const Entity entity = m_teleportEntity;
  m_teleportEntity = -1;
  streaming.release();
  finishTeleport(entity);
}

void Engine::finishTeleport(Entity entity) {
  if (!isAlive(entity))
    return;
  const auto listeners = m_teleportListeners; // a listener may add another
  for (const auto &listener : listeners)
    listener(entity);
  m_systemManager.getSystem<ScriptSystem>().teleported(entity);
}

// What the loading screen shows while a teleport waits: the share of the destination's areas that are loaded
float Engine::teleportProgress() const {
  const auto [needed, done] = m_systemManager.getSystem<StreamingSystem>().holdProgress();
  return needed > 0 ? static_cast<float>(done) / static_cast<float>(needed) : 1.0f;
}
