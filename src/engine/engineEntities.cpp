// Engine: entity creation (the builder and factory), components, hierarchy, animation and materials.

#include "engine/engine.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/joint.h"
#include "components/model.h"
#include "components/name.h"
#include "components/navAgent.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/saveId.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "editor/editorUISystem.h"
#include "engine/gameProgress.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "rendering/resources/clipSharing.h"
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
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

Engine::EntityBuilder::EntityBuilder(Engine &engine, std::string_view name) : m_engine(engine), m_name(name) {}

Engine::EntityBuilder &Engine::EntityBuilder::withModel(std::string_view modelPath, glm::vec3 position,
                                                        glm::vec3 rotation, glm::vec3 scale, uint32_t shaderHandle) {
  m_model = ModelConfig{std::string(modelPath), position, rotation, scale, shaderHandle};
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withCollision(const glm::vec3 &scale, bool isStatic) {
  m_actions.emplace_back([&engine = m_engine, scale, isStatic](Entity entity) {
    auto &col = engine.addComponent<Collision>(entity);
    col.min = -scale * 0.5f;
    col.max = scale * 0.5f;
    col.isStatic = isStatic;
  });
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withModelCollision(float fit, bool isStatic) {
  m_actions.emplace_back(
      [&engine = m_engine, fit, isStatic](Entity entity) { engine.entity(entity).fitCollision(fit, isStatic); });
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withEmission(const glm::vec3 &color, float strength) {
  m_actions.emplace_back(
      [&engine = m_engine, color, strength](Entity entity) { engine.entity(entity).setEmission(color, strength); });
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withLight(const Light &light) {
  m_actions.emplace_back([&engine = m_engine, light](Entity entity) {
    engine.addComponent<Light>(entity, light);
    engine.m_systemManager.getSystem<LightSystem>().createLight(entity);
  });
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withSolidColor(const glm::vec3 &color) {
  m_actions.emplace_back([&engine = m_engine, color](Entity entity) { engine.entity(entity).setColor(color); });
  return *this;
}

Engine::EntityBuilder &Engine::EntityBuilder::withUnlit(bool unlit) {
  m_actions.emplace_back([&engine = m_engine, unlit](Entity entity) { engine.entity(entity).setUnlit(unlit); });
  return *this;
}

Entity Engine::EntityBuilder::build() {
  if (!m_entity) {
    if (m_model) {
      const auto &model = *m_model;
      m_entity = m_engine.createModelEntity(m_name, model.path, model.position, model.rotation, model.scale,
                                            model.shaderHandle);
    } else {
      m_entity = m_engine.createEntity();
      m_engine.addComponent<Name>(*m_entity, m_name);
    }
  }

  for (auto &action : m_actions)
    action(*m_entity);
  m_actions.clear();

  // Last, once it has its Transform: what it was given becomes its place relative to the parent (or bone)
  if (m_parent != -1) {
    if (const Transform *given = m_engine.tryGet<Transform>(*m_entity)) {
      const Transform local = *given;
      if (!m_bone.empty()) {
        AttachOptions options;
        options.offset = local.position;
        options.rotation = local.rotation;
        options.scale = local.scale;
        m_engine.entity(*m_entity).attachTo(m_engine.entity(m_parent), m_bone, options);
      } else if (m_engine.entity(*m_entity).setParent(m_engine.entity(m_parent))) {
        m_engine.setLocalTransform(*m_entity, local);
      }
    }
    m_parent = -1;
    m_bone.clear();
  }

  return *m_entity;
}

Engine::EntityFactory::EntityFactory(Engine &engine) : m_engine(engine) {}

Engine::EntityBuilder Engine::EntityFactory::create(std::string_view name) { return EntityBuilder(m_engine, name); }

Entity Engine::createEntity() { return m_entityManager.createEntity(); }

Engine::EntityFactory Engine::entities() { return EntityFactory(*this); }

void Engine::throwMissingComponent(Entity entity, const std::type_info &type) const {
  std::string message;
  if (!m_entityManager.isAlive(entity))
    message = "entity " + std::to_string(entity) + " no longer exists (destroyed, or its scene was replaced), so it " +
              "has no " + typeName(type);
  else
    message = "entity " + std::to_string(entity) + " has no " + typeName(type) + " component";
  LOG_E("[Engine] get: %s", message.c_str());
  throw std::runtime_error(message);
}

bool Engine::removeAnimationClips(Entity entity, const std::string &file) {
  const Model *model = tryGet<Model>(entity);
  MeshAnimation *animation =
      model ? m_systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).editAnimation() : nullptr;
  if (!animation || !ClipSharing::removeFrom(*animation, file))
    return false;
  m_systemManager.getSystem<AnimationSystem>().clipsChanged();
  return true;
}

void Engine::onAnimationStateChanged(
    std::function<void(const GameEntity &, const std::string &, const std::string &, const std::string &)> listener) {
  m_animationListeners.push_back(std::move(listener));
}

void Engine::onAnimationEvent(std::function<void(const GameEntity &, const AnimationEvent &)> listener) {
  m_animationEventListeners.push_back(std::move(listener));
}

void Engine::onNavLink(std::function<void(const GameEntity &, const GameEntity &, bool)> listener) {
  m_navLinkListeners.push_back(std::move(listener));
}

void Engine::tellNavLinks() {
  // A listener may end a crossing on the spot: its event comes in the round after, a few at most
  for (int round = 0; round < 8; ++round) {
    const std::vector<NavigationSystem::LinkEvent> events = navigation().takeLinkEvents();
    if (events.empty())
      return;
    for (const NavigationSystem::LinkEvent &event : events) {
      const auto listeners = m_navLinkListeners;
      for (const auto &listener : listeners)
        if (m_entityManager.isAlive(event.agent))
          listener(entity(event.agent), entity(event.link), event.started);
      if (m_entityManager.isAlive(event.agent))
        m_systemManager.getSystem<ScriptSystem>().navLink(event.agent, event.link, event.started);
    }
  }
}

Entity Engine::createCameraEntity(std::string_view name, glm::vec3 position, float yaw, float pitch, float fov,
                                  bool isActive) {
  return m_systemManager.getSystem<SceneSystem>().createCameraEntity(std::string(name), position, yaw, pitch, fov,
                                                                     isActive);
}

void Engine::preloadModel(std::string_view modelPath) {
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  const std::string path = EngineConfig::resolveAsset(std::string(modelPath));
  resources.keepModel(path); // the game wants it at hand, whatever scenes come and go
  resources.preloadModel(path);
}

Entity Engine::createModelEntity(std::string_view name, std::string_view modelPath, glm::vec3 position,
                                 glm::vec3 rotation, glm::vec3 scale, uint32_t shaderHandle) {
  uint32_t effectiveShader = shaderHandle == 0 ? m_baseShaderHandle : shaderHandle;
  return m_systemManager.getSystem<SceneSystem>().createModelEntity(std::string(name),
                                                                    EngineConfig::resolveAsset(std::string(modelPath)),
                                                                    effectiveShader, position, rotation, scale);
}

void Engine::setLocalTransform(Entity entity, const Transform &local) {
  m_systemManager.getSystem<TransformSystem>().setLocalTransform(m_componentManager, entity, local);
}

GameEntity Engine::entity(Entity entity) { return GameEntity(*this, entity); }

GameEntity Engine::find(std::string_view name) {
  Entity found = -1;
  m_componentManager.forEachComponent<Name>([&](Entity entity, Name &entityName) {
    if (found == -1 && entityName.name == name)
      found = entity;
  });
  return found == -1 ? GameEntity() : GameEntity(*this, found);
}

std::vector<GameEntity> Engine::findAll(std::string_view name) {
  std::vector<Entity> found;
  m_componentManager.forEachComponent<Name>([&](Entity entity, Name &entityName) {
    if (entityName.name == name)
      found.push_back(entity);
  });
  std::sort(found.begin(), found.end());
  std::vector<GameEntity> handles;
  handles.reserve(found.size());
  for (Entity entity : found)
    handles.emplace_back(*this, entity);
  return handles;
}

std::vector<GameEntity> Engine::findTagged(std::string_view tag) {
  std::vector<Entity> found;
  m_componentManager.forEachComponent<Tags>([&](Entity entity, Tags &tags) {
    if (std::find(tags.tags.begin(), tags.tags.end(), tag) != tags.tags.end())
      found.push_back(entity);
  });
  std::sort(found.begin(), found.end());
  std::vector<GameEntity> handles;
  handles.reserve(found.size());
  for (Entity entity : found)
    handles.emplace_back(*this, entity);
  return handles;
}

std::vector<GameEntity> Engine::findWithComponent(std::string_view component) {
  std::vector<Entity> found;
  for (Entity each : m_entityManager.entities())
    if (entity(each).has(component))
      found.push_back(each);
  std::sort(found.begin(), found.end());
  std::vector<GameEntity> handles;
  handles.reserve(found.size());
  for (Entity entity : found)
    handles.emplace_back(*this, entity);
  return handles;
}

GameEntity Engine::create(std::string_view name, const EntityDesc &desc) {
  auto builder = entities().create(name);
  // "box", "sphere" and "cylinder" are the engine's own models
  if (!desc.model.empty())
    builder.withModel(desc.model == "box"        ? std::string(EngineConfig::MODEL_BOX)
                      : desc.model == "sphere"   ? std::string(EngineConfig::MODEL_SPHERE)
                      : desc.model == "cylinder" ? std::string(EngineConfig::MODEL_CYLINDER)
                                                 : desc.model,
                      desc.position, desc.rotation, desc.scale);
  else
    builder.withTransform(desc.position, desc.rotation, desc.scale);
  if (desc.color)
    builder.withSolidColor(*desc.color);
  if (desc.emission)
    builder.withEmission(*desc.emission, desc.glow);
  if (desc.character) {
    if (desc.body)
      LOG_W("[Engine] create(\"%.*s\"): a character is its own physics body, so `body` is ignored",
            static_cast<int>(name.size()), name.data());
    builder.withComponent<CharacterController>(*desc.character);
  } else if (desc.body) {
    builder.withRigidBody(*desc.body, desc.shape, desc.mass);
  }
  if (desc.agent)
    builder.withComponent<NavAgent>(*desc.agent);
  if (desc.collision)
    builder.withModelCollision();
  if (!desc.script.empty())
    builder.withScript(desc.script);
  if (desc.socket)
    builder.withSocket(desc.socket->target, desc.socket->bone);
  GameEntity created(*this, builder.build());
  if (desc.hitbox)
    created.setHitbox(*desc.hitbox);
  if (desc.ragdoll)
    created.setRagdollSettings(*desc.ragdoll);
  if (desc.springBones)
    created.setSpringBones(*desc.springBones);
  if (!desc.layer.empty())
    created.setLayer(desc.layer);
  for (const std::string &tag : desc.tags)
    created.addTag(tag);
  for (const std::string &component : desc.components) {
    const auto reflected =
        std::find_if(m_reflectedComponents.begin(), m_reflectedComponents.end(),
                     [&](const ReflectedComponent &candidate) { return candidate.name == component; });
    if (reflected != m_reflectedComponents.end() && reflected->add)
      reflected->add(m_componentManager, created.id());
    else
      LOG_W(
          "[Engine] create(\"%.*s\"): no game component \"%s\" is registered (Engine::registerComponent), or it has no "
          "default constructor",
          static_cast<int>(name.size()), name.data(), component.c_str());
  }
  return created;
}

GameEntity Engine::spawn(std::string_view prefabPath, glm::vec3 position, glm::vec3 rotation) {
  const std::vector<Entity> created =
      getSceneSerializer().instantiate(EngineConfig::resolveAsset(std::string(prefabPath)));
  // The file's roots (a prefab has one) move to `position`; their children follow below
  Entity first = -1;
  for (Entity entity : created) {
    if (has<Parent>(entity))
      continue;
    if (Transform *transform = tryGet<Transform>(entity)) {
      transform->position += position;
      transform->rotation += rotation;
    }
    if (first == -1)
      first = entity;
  }
  m_systemManager.getSystem<TransformSystem>().updateHierarchy(m_componentManager);
  return first == -1 ? GameEntity() : GameEntity(*this, first);
}
