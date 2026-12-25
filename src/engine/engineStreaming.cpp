// Engine: streaming of scenes by distance (see engine/streamingSystem.h) and the bounds of a scene.

#include "engine/engine.h"

#include "components/cameraRig.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/transform.h"
#include "engine/streamingSystem.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/pairSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/trailSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include <limits>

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

// --- Teleport
// ---------------------------------------------------------------------------------------------------------

bool Engine::teleport(Entity entity, const glm::vec3 &position, const TeleportOptions &options) {
  Transform *transform = m_entityManager.isAlive(entity) ? m_componentManager.tryGet<Transform>(entity) : nullptr;
  if (!transform) {
    LOG_W("[Teleport] Entity %d does not exist (or has no Transform): nothing to move", entity);
    return false;
  }
  m_systemManager.getSystem<PairSystem>().stop(entity); // it goes alone
  // The Transform is where it goes; physics hands a moved Transform over to its body or character on its next step
  transform->position = position;
  if (options.rotation)
    transform->rotation = *options.rotation;
  physicsSystem().setLinearVelocity(entity, glm::vec3(0.0f)); // a fall or a run does not go on at the destination
  physicsSystem().setAngularVelocity(entity, glm::vec3(0.0f));
  physicsSystem().stopCharacter(entity);
  // No ribbon from there to here, of it or of what it carries
  auto &trails = m_systemManager.getSystem<TrailSystem>();
  trails.clear(entity);
  for (Entity carried : m_systemManager.getSystem<TransformSystem>().getDescendants(m_componentManager, entity))
    trails.clear(carried);
  navigationSystem().finishLink(entity); // not over a NavLink any more, one its script takes it over included

  // Teleporting the active camera, one of its parents, or its CameraRig target is a camera cut: drop temporal history
  const Entity activeCam = m_systemManager.getSystem<CameraSystem>().getActiveCamera();
  if (activeCam != -1) {
    bool affectsCamera = (entity == activeCam);
    if (!affectsCamera) {
      for (Entity cur = activeCam; cur != -1;) {
        const Parent *p = m_componentManager.tryGet<Parent>(cur);
        cur = p ? p->entity : -1;
        if (cur == entity) {
          affectsCamera = true;
          break;
        }
      }
    }
    if (!affectsCamera) {
      if (const CameraRig *rig = m_componentManager.tryGet<CameraRig>(activeCam)) {
        if (!rig->target.empty()) {
          if (const Name *name = m_componentManager.tryGet<Name>(entity))
            affectsCamera = (name->name == rig->target);
        }
      }
    }
    if (affectsCamera)
      m_systemManager.getSystem<RenderSystem>().invalidateTemporalHistory();
  }
  if (m_componentManager.has<Parent>(entity))
    LOG_W("[Teleport] Entity %d has a parent: the position is taken in its parent's space, and the areas held loaded "
          "are the ones around that point as if it were in the world's. Teleport the root (the character)",
          entity);

  // The new teleport is set up before anything is told, so a listener that teleports again starts from it
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  const Entity replaced = m_teleportEntity != entity ? m_teleportEntity : -1; // the same entity again: one callback
  const bool wait = options.waitForAreas && streaming.isActive() && !m_editing.isFrozen();
  m_teleportEntity = wait ? entity : -1;
  if (wait) {
    m_holdingStartup = false; // teleport takes over the hold
    streaming.hold(position);
  } else {
    streaming.release();
  }
  if (replaced != -1)
    finishTeleport(replaced); // the one waiting is over: its entity is where it was sent
  if (!wait)
    finishTeleport(entity);
  else if (m_teleportEntity == entity)
    updateTeleport(); // nothing to wait for (every area there loaded already) ends it now
  return true;
}

void Engine::onTeleported(std::function<void(Entity)> listener) { m_teleportListeners.push_back(std::move(listener)); }

void Engine::onLockChanged(std::function<void(Entity, Entity)> listener) {
  m_lockListeners.push_back(std::move(listener));
}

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
  if (!m_entityManager.isAlive(entity))
    return;
  const auto listeners = m_teleportListeners; // a listener may add another
  for (const auto &listener : listeners)
    listener(entity);
  m_systemManager.getSystem<ScriptSystem>().teleported(entity);
}

void Engine::beginStartupHold() {
  m_holdingStartup = false;
  if (m_editing.isFrozen())
    return;
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  if (!streaming.isActive())
    return;
  glm::vec3 pos{0.0f};
  if (!streaming.focusPosition(pos))
    pos = glm::vec3(0.0f);
  streaming.hold(pos);
  const auto [needed, done] = streaming.holdProgress();
  if (done < needed)
    m_holdingStartup = true;
  else
    streaming.release();
}

void Engine::updateStartupHold() {
  if (!m_holdingStartup)
    return;
  if (m_teleportEntity != -1) {
    m_holdingStartup = false;
    return;
  }
  auto &streaming = m_systemManager.getSystem<StreamingSystem>();
  if (!streaming.isActive()) {
    m_holdingStartup = false;
    return;
  }
  // Follow the focus every frame while holding (D3): if the focus moved or appeared, update the hold point.
  glm::vec3 pos{0.0f};
  if (streaming.focusPosition(pos) && (!streaming.isHolding() || pos != streaming.holdPoint()))
    streaming.hold(pos);
  const auto [needed, done] = streaming.holdProgress();
  if (streaming.isHolding() && done < needed)
    return;
  m_holdingStartup = false;
  streaming.release();
}

// What the loading screen shows while a teleport or startup hold waits: the share of the areas that are loaded
float Engine::teleportProgress() const {
  const auto [needed, done] = m_systemManager.getSystem<StreamingSystem>().holdProgress();
  return needed > 0 ? static_cast<float>(done) / static_cast<float>(needed) : 1.0f;
}
