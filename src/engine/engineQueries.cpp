// Engine: raycasts, picking and collision queries.

#include "engine/engine.h"
#include "foundation/sortKey.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "rendering/resources/material.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/ui/gameUISystem.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

std::optional<RayHit> Engine::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const std::function<bool(Entity)> &accept, uint32_t layerMask) {
  return m_systemManager.getSystem<CollisionSystem>().raycast(origin, direction, maxDistance, m_componentManager,
                                                              accept, layerMask);
}

std::optional<RayHit> Engine::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const QueryOptions &options) {
  return raycastBoxes(
      origin, direction, maxDistance, [&options](Entity entity) { return options.accepts(entity); }, options.layerMask);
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
  if (auto hit = queries.raycast(origin, direction, maxDistance, accept)) {
    RayHit result{hit->entity, hit->distance, hit->point, hit->normal};
    result.submesh = hit->submesh;
    return result;
  }
  return std::nullopt;
}

std::optional<float> Engine::terrainHeight(float x, float z) {
  std::optional<float> highest;
  m_componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &ground) {
    if (const Transform *transform = tryGet<Transform>(entity); transform && !has<Hidden>(entity))
      if (const auto height = terrain::heightAt(ground, transform->position, x, z);
          height && (!highest || *height > *highest))
        highest = height;
  });
  return highest;
}

int Engine::terrainLayer(float x, float z) {
  int layer = 0;
  float highest = -std::numeric_limits<float>::max();
  m_componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &ground) {
    const Transform *transform = tryGet<Transform>(entity);
    if (!transform || has<Hidden>(entity))
      return;
    if (const auto height = terrain::heightAt(ground, transform->position, x, z); height && *height > highest) {
      highest = *height;
      layer = terrain::layerAt(ground, transform->position, x, z) + 1;
    }
  });
  return layer;
}

Entity Engine::createTerrain(std::string_view name, const glm::vec3 &position, float size, float height, int samples) {
  const Entity entity = entities().create(std::string(name)).withTransform(position).withComponent<Terrain>().build();
  if (entity == -1)
    return -1;
  Terrain &ground = get<Terrain>(entity);
  ground.size = std::clamp(size, 1.0f, 16384.0f);
  ground.height = std::clamp(height, 0.1f, 4096.0f);
  ground.data = std::make_shared<TerrainData>(samples);
  ground.path = getSceneSerializer().freeTerrainPath(); // written when the scene is saved
  return entity;
}

std::optional<RayHit> Engine::pickModel(glm::vec2 windowPosition) {
  if (auto ray = screenRay(windowPosition))
    return raycastModels(ray->origin, ray->direction);
  return std::nullopt;
}

const std::vector<CollisionEvent> &Engine::findCollisions() {
  return m_systemManager.getSystem<CollisionSystem>().findCollisions(m_componentManager);
}
