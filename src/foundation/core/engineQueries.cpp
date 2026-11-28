// Engine: raycasts, picking and collision queries.

#include "foundation/core/engine.h"

#include "components/animationStateMachine.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/tags.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "foundation/core/random.h"
#include "foundation/core/typeName.h"
#include <cstdint>
#include "rendering/resources/material.h"
#include "rendering/resources/textureProcessing.h"
#include "systems/animationGraph.h"
#include "systems/animationSystem.h"
#include "systems/scriptSystem.h"
#include "systems/audioSystem.h"
#include "systems/cameraSystem.h"
#include "systems/collisionSystem.h"
#include "systems/gameUISystem.h"
#include "systems/inputSystem.h"
#include "systems/lightSystem.h"
#include "systems/modelQueries.h"
#include "systems/navigationSystem.h"
#include "systems/particleSystem.h"
#include "systems/loadingScreen.h"
#include "systems/menu.h"
#include "systems/pauseMenu.h"
#include "systems/playerSettings.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/saveData.h"
#include "systems/sceneSerializer.h"
#include "systems/sceneSystem.h"
#include "systems/timeSystem.h"
#include "systems/transformSystem.h"
#include "systems/editorUISystem.h"
#include "components/particleEmitter.h"
#include "systems/windowSystem.h"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <utility>
#include <filesystem>
#include <limits>

std::optional<RayHit> Engine::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                      const std::function<bool(Entity)> &accept, uint32_t layerMask) {
  return m_systemManager.getSystem<CollisionSystem>().raycast(origin, direction, maxDistance, m_componentManager,
                                                             accept, layerMask);
}

std::optional<RayHit> Engine::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                      const QueryOptions &options) {
  return raycast(origin, direction, maxDistance, [&options](Entity entity) { return options.accepts(entity); },
                 options.layerMask);
}

bool Engine::canSee(Entity viewer, Entity target, const SightOptions &options) {
  const Transform *from = tryGet<Transform>(viewer);
  const Transform *to = tryGet<Transform>(target);
  if (!from || !to || viewer == target)
    return false;
  const glm::vec3 eye = from->position + glm::vec3(0.0f, options.eyeHeight, 0.0f);
  const glm::vec3 facing = entity(viewer).forward();
  const glm::vec3 toTarget = to->position - eye;
  const float distance = glm::length(toTarget);

  bool seen = false;
  if (distance <= options.range) {
    // The angle is measured on the ground: looking up at a balcony does not take it out of the field of view
    const glm::vec2 flat(toTarget.x, toTarget.z);
    const float flatLength = glm::length(flat);
    const float halfAngle = glm::radians(glm::clamp(options.angle, 0.0f, 360.0f) * 0.5f);
    const bool inView =
        flatLength < 1e-4f || glm::dot(glm::vec2(facing.x, facing.z), flat / flatLength) >= std::cos(halfAngle);
    if (inView) {
      QueryOptions query;
      query.ignore = {viewer, target};
      query.accept = [this](Entity entity) {
        const RigidBody *body = tryGet<RigidBody>(entity);
        return !body || !body->sensor; // a trigger zone does not block the view
      };
      const std::optional<RayHit> hit = distance > 1e-4f ? physics().raycast(eye, toTarget / distance, distance, query)
                                                         : std::nullopt;
      seen = !hit || hit->distance >= distance - 0.01f;
    }
  }
  navigation().noteSight({viewer, eye, facing, options.range, options.angle, seen});
  return seen;
}

std::optional<Engine::Ray> Engine::screenRay(glm::vec2 windowPosition) {
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? tryGet<Camera>(cameraEntity) : nullptr;
  // The picture the game is drawn in: the editor's Game panel when it is open, else the window
  float width = 0.0f, height = 0.0f;
  const auto &editorUI = m_systemManager.getSystem<EditorUISystem>();
  const glm::vec4 view = editorUI.gameViewRect();
  if (editorUI.gameViewPixels().active && view.z > 0.0f && view.w > 0.0f) {
    width = view.z;
    height = view.w;
  } else {
    int windowWidth = 0, windowHeight = 0;
    SDL_GetWindowSize(m_systemManager.getSystem<WindowSystem>().getWindow(), &windowWidth, &windowHeight);
    width = static_cast<float>(windowWidth);
    height = static_cast<float>(windowHeight);
  }
  if (!camera || width <= 0.0f || height <= 0.0f)
    return std::nullopt;

  // View to normalized device coordinates (y up), then back through the camera onto the near and far planes
  const glm::vec2 ndc(windowPosition.x / width * 2.0f - 1.0f, 1.0f - windowPosition.y / height * 2.0f);
  const glm::mat4 inverse =
      glm::inverse(cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera));
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f);
  glm::vec4 farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  return Ray{glm::vec3(nearPoint), glm::normalize(glm::vec3(farPoint - nearPoint))};
}

std::optional<RayHit> Engine::raycastModels(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                            const std::function<bool(Entity)> &accept) {
  const ModelQueries queries(m_componentManager, m_systemManager.getSystem<ResourceSystem>(),
                             m_systemManager.getSystem<TransformSystem>());
  if (auto hit = queries.raycast(origin, direction, maxDistance, accept))
    return RayHit{hit->entity, hit->distance, hit->point, hit->normal};
  return std::nullopt;
}

std::optional<RayHit> Engine::pickModel(glm::vec2 windowPosition) {
  if (auto ray = screenRay(windowPosition))
    return raycastModels(ray->origin, ray->direction);
  return std::nullopt;
}

void Engine::fitCollisionToModel(Entity entity, float fit, bool isStatic) {
  const Model *model = tryGet<Model>(entity);
  const Transform *transform = tryGet<Transform>(entity);
  if (!model || !transform) {
    LOG_W("[Engine] fitCollisionToModel: entity %d needs a Model and a Transform", entity);
    return;
  }
  const Mesh &mesh = m_systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle);
  Transform unmoved = *transform;
  unmoved.position = glm::vec3(0.0f); // the box is relative to the Transform's position
  const glm::mat4 matrix = m_systemManager.getSystem<TransformSystem>().calculateModelMatrix(unmoved);

  // The eight corners of the model's box, rotated and scaled, then boxed again along the world axes
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  glm::vec3 boxMin(std::numeric_limits<float>::max()), boxMax(-std::numeric_limits<float>::max());
  for (int corner = 0; corner < 8; ++corner) {
    const glm::vec3 local(corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z);
    const glm::vec3 world = glm::vec3(matrix * glm::vec4(local, 1.0f));
    boxMin = glm::min(boxMin, world);
    boxMax = glm::max(boxMax, world);
  }
  const glm::vec3 center = (boxMin + boxMax) * 0.5f, half = (boxMax - boxMin) * 0.5f * fit;

  Collision &collision = has<Collision>(entity) ? get<Collision>(entity) : addComponent<Collision>(entity);
  collision.min = center - half;
  collision.max = center + half;
  collision.isStatic = isStatic;
}

const std::vector<CollisionEvent> &Engine::findCollisions() {
  return m_systemManager.getSystem<CollisionSystem>().findCollisions(m_componentManager);
}

bool Engine::isColliding(Entity a, Entity b) {
  return m_systemManager.getSystem<CollisionSystem>().overlaps(a, b, m_componentManager);
}
