// Scene system implementation for managing entities, components, and their interactions with other systems like
// rendering and lighting.

#include "systems/scene/sceneSystem.h"
#include "components/model.h"
#include "components/name.h"
#include "components/transform.h"
#include "scripting/scriptSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

void SceneSystem::destroyEntity(Entity entity) {
  // Children go with their parent, the deepest first
  const std::vector<Entity> descendants =
      m_systemManager.getSystem<TransformSystem>().getDescendants(m_componentManager, entity);
  for (auto it = descendants.rbegin(); it != descendants.rend(); ++it)
    destroySingle(*it);
  destroySingle(entity);
}

void SceneSystem::destroySingle(Entity entity) {
  if (m_systemManager.hasSystem<ScriptSystem>())
    m_systemManager.getSystem<ScriptSystem>().entityDestroyed(entity); // what its script opened goes with it
  const bool hadModel = m_componentManager.has<Model>(entity);

  if (m_componentManager.has<Light>(entity)) {
    auto &lightSystem = m_systemManager.getSystem<LightSystem>();
    lightSystem.destroyLight(entity);

  } else if (m_componentManager.has<Camera>(entity)) {
    auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
    if (cameraSystem.getActiveCamera() == entity) {
      cameraSystem.removeActiveCamera();
    }
  }

  m_componentManager.removeAllComponents(entity);
  m_entityManager.destroyEntity(entity);

  if (hadModel) {
    m_systemManager.getSystem<RenderSystem>().markBatchesDirty();
  }
}

Entity SceneSystem::createCameraEntity(std::string name, glm::vec3 position, float yaw, float pitch, float fov,
                                       bool isActive, bool isRelative) {
  auto &cameraSystem = m_systemManager.getSystem<CameraSystem>();
  Entity newCamera = m_entityManager.createEntity();

  auto camera = std::make_unique<Camera>();
  camera->position = position;
  camera->yaw = yaw;
  camera->pitch = pitch;
  camera->fov = fov;
  camera->isRelative = isRelative;
  cameraSystem.updateFrontVector(*camera);

  m_componentManager.insert<Name>(newCamera, std::make_unique<Name>(std::move(name)));
  m_componentManager.insert<Transform>(newCamera,
                                       std::make_unique<Transform>(position, glm::vec3(0.0f), glm::vec3(1.0f)));
  m_componentManager.insert<Camera>(newCamera, std::move(camera));

  if (isActive)
    cameraSystem.setActiveCamera(newCamera);
  return newCamera;
}

Entity SceneSystem::createModelEntity(std::string name, std::string modelPath, uint32_t shaderHandle,
                                      glm::vec3 position, glm::vec3 rotation, glm::vec3 scale) {
  auto &resourceSystem = m_systemManager.getSystem<ResourceSystem>();
  Entity entity = m_entityManager.createEntity();
  auto modelData = resourceSystem.loadModel(modelPath, shaderHandle);
  auto materialHandles = std::move(modelData.materialHandles);

  m_componentManager.insert<Name>(entity, std::make_unique<Name>(std::move(name)));
  m_componentManager.insert<Transform>(entity, std::make_unique<Transform>(position, rotation, scale));
  m_componentManager.insert<Model>(entity,
                                   std::make_unique<Model>(modelData.meshHandle, std::move(materialHandles), 1.0f));
  m_systemManager.getSystem<RenderSystem>().markBatchesDirty();

  return entity;
}

Entity SceneSystem::createLightEntity(std::string name, glm::vec3 position, glm::vec3 direction, glm::vec3 color,
                                      LightType type, float intensity, float cutOff, float outerCutOff) {
  Entity entity = m_entityManager.createEntity();

  m_componentManager.insert<Name>(entity, std::make_unique<Name>(std::move(name)));
  m_componentManager.insert<Transform>(entity, std::make_unique<Transform>(position, glm::vec3(0.0f), glm::vec3(1.0f)));
  auto light = std::make_unique<Light>(type, glm::vec3(0.0f), direction, color, intensity, cutOff, outerCutOff);
  light->castShadows = type == LightType::Directional; // a new sun casts the sun shadow
  m_componentManager.insert<Light>(entity, std::move(light));

  m_systemManager.getSystem<LightSystem>().createLight(entity);
  return entity;
}