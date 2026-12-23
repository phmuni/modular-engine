// New entities from the Create menu, the picked files and the Assets panel, and where they are put.

#include "editor/editorUISystem.h"
#include "editor/hierarchyBounds.h"

#include "components/camera.h"
#include "components/characterController.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/editorShared.h"
#include "editor/surfacePlacement.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/material.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

using namespace EditorShared;

namespace {
// The surface in the middle of the view, where something new made from a menu goes
std::optional<RayHit> viewCenterSurface(Engine &engine) {
  if (const Camera *camera = engine.activeCamera())
    return engine.physics().raycastModels(camera->position, glm::normalize(camera->front), 100.0f);
  return std::nullopt;
}

glm::vec3 spawnPositionFor(Engine &engine, Entity parent) {
  if (parent != -1)
    return glm::vec3(0.0f);
  if (const Camera *camera = engine.activeCamera())
    return camera->position + glm::normalize(camera->front) * 5.0f;
  return glm::vec3(0.0f);
}

std::string normalizePickedAssetPath(const std::string &picked) {
  std::error_code ec;
  const std::filesystem::path abs = std::filesystem::weakly_canonical(picked, ec);
  if (ec)
    return picked;
  auto tryRoot = [&](const std::string &rootStr) -> std::optional<std::string> {
    if (rootStr.empty())
      return std::nullopt;
    std::error_code rootEc;
    const std::filesystem::path root = std::filesystem::weakly_canonical(rootStr, rootEc);
    if (rootEc)
      return std::nullopt;
    const std::filesystem::path rel = std::filesystem::relative(abs, root, rootEc);
    if (rootEc || rel.empty())
      return std::nullopt;
    const std::string relStr = rel.generic_string();
    if (relStr.rfind("..", 0) == 0)
      return std::nullopt;
    return std::string(EngineConfig::ASSETS_PREFIX) + relStr;
  };
  if (auto r = tryRoot(EngineConfig::resolvePath("../assets")))
    return *r;
  if (auto r = tryRoot(EngineConfig::extraAssetsDir()))
    return *r;
  return picked;
}

void attachOrPlaceInScene(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                          Entity entity, Entity parent, const std::string &scenePath) {
  if (entity == -1)
    return;
  if (parent != -1) {
    auto &transformSystem = systemManager.getSystem<TransformSystem>();
    transformSystem.setParent(componentManager, entity, parent);
    transformSystem.setLocalTransform(componentManager, entity, Transform{});
  } else if (!scenePath.empty()) {
    engine.editing().moveToScene(entity, scenePath);
  }
}
} // namespace

void EditorUISystem::pollPendingFileCreate(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  if (m_pendingFileCreate.kind == PendingFileCreate::Kind::None)
    return;
  std::string path;
  {
    PickedFile &picked = pickedFile();
    std::lock_guard<std::mutex> lock(picked.mutex);
    if (picked.age >= 0 && picked.id == "create_entity_file") {
      path = picked.path;
      picked.age = -1;
    }
  }
  if (path.empty())
    return;

  const PendingFileCreate req = m_pendingFileCreate;
  m_pendingFileCreate = {};
  if (engine.editing().isTesting())
    return;

  const std::string assetPath = normalizePickedAssetPath(path);
  if (req.kind == PendingFileCreate::Kind::AttachModel) {
    if (req.parent != -1 && engine.getEntityManager().isAlive(req.parent)) {
      engine.editing().beginCheckpoint();
      if (!componentManager.has<Transform>(req.parent))
        componentManager.addInPlace<Transform>(req.parent);
      auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
      const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
      auto modelData = resourceSystem.loadModel(assetPath, shader);
      if (Model *existing = componentManager.tryGet<Model>(req.parent)) {
        existing->meshHandle = modelData.meshHandle;
        existing->materialHandles = std::move(modelData.materialHandles);
      } else {
        componentManager.addInPlace<Model>(req.parent, modelData.meshHandle, std::move(modelData.materialHandles),
                                           1.0f);
      }
      systemManager.getSystem<RenderSystem>().markBatchesDirty();
      engine.editing().endCheckpoint();
    }
    return;
  }

  const glm::vec3 pos = spawnPositionFor(engine, req.parent);
  engine.editing().beginCheckpoint();
  Entity created = -1;
  if (req.kind == PendingFileCreate::Kind::Prefab) {
    created = engine.spawn(assetPath, pos).id();
  } else if (req.kind == PendingFileCreate::Kind::Model) {
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
    const std::string name = std::filesystem::path(assetPath).stem().string();
    created = engine.entities()
                  .create(name.empty() ? std::string("Model") : name)
                  .withModel(assetPath, pos, glm::vec3(0.0f), glm::vec3(1.0f), shader)
                  .build();
    systemManager.getSystem<RenderSystem>().markBatchesDirty();
  }
  if (created != -1 && req.parent == -1)
    if (const auto surface = viewCenterSurface(engine))
      restOnSurface(engine, created, surface->point, surface->normal);
  attachOrPlaceInScene(engine, systemManager, componentManager, created, req.parent, req.scenePath);
  engine.editing().endCheckpoint();
  if (created != -1) {
    selectOnly(created);
    m_scrollToSelection = true;
  }
}

Transform EditorUISystem::newDecalPlace(Engine &engine) {
  Transform place;
  place.position = spawnPositionFor(engine, -1);
  if (const Camera *camera = engine.activeCamera())
    if (const auto hit = engine.physics().raycastModels(camera->position, glm::normalize(camera->front), 100.0f)) {
      place.position = hit->point;
      place.rotation = eulerOf(surfacePlacement::pictureRotation(hit->normal, 0.0f));
    }
  return place;
}

void EditorUISystem::restOnSurface(Engine &engine, Entity entity, const glm::vec3 &point, const glm::vec3 &normal) {
  SystemManager &systemManager = engine.getSystemManager();
  ComponentManager &componentManager = engine.getComponentManager();
  Transform *transform = componentManager.tryGet<Transform>(entity);
  if (!transform)
    return;
  const float length = glm::length(normal);
  const glm::vec3 up = length > 1e-6f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
  const bool lean = m_terrain.scatter().options().leanPlaced && !componentManager.has<CharacterController>(entity);
  // The box first, while its children are still where the hierarchy last put them relative to it
  glm::vec3 low, high;
  const bool bounded = hierarchyBounds(systemManager, componentManager, entity, low, high);
  const glm::quat rotation = surfacePlacement::restingRotation(up, rotationOf(*transform), lean);
  const float height = bounded ? surfacePlacement::supportDistance(low, high, transform->scale, rotation, up) : 0.0f;
  transform->rotation = eulerOf(rotation);
  transform->position = point + up * height;
}

bool EditorUISystem::farModelGroupAllowed(Engine &engine, Entity group) const {
  // A Far Model is a scene entity (it is baked and saved): never under one the running game made, nor in another
  return engine.entity(group).valid() && !engine.has<FarModel>(group) && engine.getEntityManager().sceneOf(group) != -1;
}

Entity EditorUISystem::farModelGroupForSelection(Engine &engine, SystemManager &systemManager) const {
  if (m_selection.size() != 1 || !engine.entity(m_selection[0]).valid())
    return -1;
  const Entity picked = m_selection[0];
  ComponentManager &components = engine.getComponentManager();
  Entity group = -1;
  if (!components.has<FarModel>(picked) &&
      !systemManager.getSystem<TransformSystem>().getChildren(components, picked).empty())
    group = picked;
  else if (const Parent *parent = components.tryGet<Parent>(picked))
    group = parent->entity;
  return group != -1 && farModelGroupAllowed(engine, group) ? group : -1;
}

// A new Far Model in `group` (it joins the group's scene), or at the root of `scenePath` (empty: the active scene);
// one undo step, and selected
void EditorUISystem::createFarModel(Engine &engine, SystemManager &systemManager, Entity group,
                                    const std::string &scenePath) {
  engine.editing().beginCheckpoint();
  const Entity e =
      engine.entities().create("Far Model").withTransform(glm::vec3(0.0f)).withComponent<FarModel>().build();
  attachOrPlaceInScene(engine, systemManager, engine.getComponentManager(), e, group, scenePath);
  engine.editing().endCheckpoint();
  selectOnly(e);
  m_scrollToSelection = true;
}

void EditorUISystem::renderCreateEntityMenuItems(Engine &engine, SystemManager &systemManager,
                                                 ComponentManager &componentManager, Entity parent,
                                                 const std::string &scenePath) {
  const glm::vec3 pos = spawnPositionFor(engine, parent);
  auto *window = systemManager.getSystem<WindowSystem>().getWindow();

  auto finish = [&](Entity e) {
    attachOrPlaceInScene(engine, systemManager, componentManager, e, parent, scenePath);
    engine.editing().endCheckpoint();
    if (e != -1) {
      selectOnly(e);
      m_scrollToSelection = true;
    }
  };

  auto createPrimitive = [&](const char *name, const char *modelPath) {
    engine.editing().beginCheckpoint();
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
    Entity e =
        engine.entities().create(name).withModel(modelPath, pos, glm::vec3(0.0f), glm::vec3(1.0f), shader).build();
    if (parent == -1)
      if (const auto surface = viewCenterSurface(engine))
        restOnSurface(engine, e, surface->point, surface->normal);
    systemManager.getSystem<RenderSystem>().markBatchesDirty();
    finish(e);
  };

  auto createLight = [&](const char *name, const Light &light) {
    engine.editing().beginCheckpoint();
    Entity e = engine.entities().create(name).withTransform(pos).withComponent<Light>(light).build();
    systemManager.getSystem<LightSystem>().createLight(e);
    finish(e);
  };

  if (ImGui::MenuItem("Empty")) {
    engine.editing().beginCheckpoint();
    Entity e = engine.entities().create("Empty").withTransform(pos).build();
    finish(e);
  }

  if (ImGui::MenuItem("Character")) {
    engine.editing().beginCheckpoint();
    Entity root = engine.entities().create("Character").withTransform(pos).withComponent<CharacterController>().build();
    attachOrPlaceInScene(engine, systemManager, componentManager, root, parent, scenePath);
    Entity visual = engine.entities().create("Model").withTransform(glm::vec3(0.0f)).build();
    auto &transformSystem = systemManager.getSystem<TransformSystem>();
    transformSystem.setParent(componentManager, visual, root);
    transformSystem.setLocalTransform(componentManager, visual, Transform{});
    engine.editing().endCheckpoint();
    selectOnly(root);
    m_scrollToSelection = true;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Root with CharacterController + child Model slot for a player, enemy or NPC");

  ImGui::Separator();

  if (ImGui::BeginMenu("3D Object")) {
    if (ImGui::MenuItem("Box"))
      createPrimitive("Box", "../assets/models/box/box.obj");
    if (ImGui::MenuItem("Sphere"))
      createPrimitive("Sphere", "../assets/models/sphere/sphere.obj");
    if (ImGui::MenuItem("Cylinder"))
      createPrimitive("Cylinder", "../assets/models/cylinder/cylinder.obj");
    if (ImGui::MenuItem("Grid / Floor"))
      createPrimitive("Grid", "../assets/models/grid/grid.obj");
    if (ImGui::MenuItem("Far Model")) {
      const Entity group =
          parent != -1 || !scenePath.empty() ? parent : farModelGroupForSelection(engine, systemManager);
      createFarModel(engine, systemManager, group, scenePath);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("One simple model drawn instead of many that are far away. It stands for the models of its\n"
                        "group: made with an entity selected, it goes into that entity's group. Outside any group it\n"
                        "stands for all of the scene. Properties > Bake Far Model makes it.");
    if (ImGui::MenuItem("Terrain")) {
      engine.editing().beginCheckpoint();
      // As wide as what is seen of it, so it is level with the world rather than wherever the view is
      const Entity e = engine.editing().createTerrain("Terrain", glm::vec3(std::round(pos.x), 0.0f, std::round(pos.z)));
      auto &cameraSystem = systemManager.getSystem<CameraSystem>();
      if (const Entity eye = cameraSystem.getActiveCamera(); e != -1 && eye != -1)
        if (Camera *camera = componentManager.tryGet<Camera>(eye)) {
          camera->viewDistance = std::max(camera->viewDistance, componentManager.get<Terrain>(e).size * 1.5f);
          camera->shadowDistance = std::max(camera->shadowDistance, 160.0f);
        }
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ground to sculpt and paint (Properties > Terrain)");
    ImGui::Separator();
    if (ImGui::MenuItem("Model...")) {
      m_pendingFileCreate = {PendingFileCreate::Kind::Model, parent, scenePath};
      static const SDL_DialogFileFilter filters[] = {{"3D Models", "glb;gltf;obj;fbx"}};
      SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1, nullptr,
                             false);
    }
    ImGui::EndMenu();
  }

  if (ImGui::BeginMenu("Light")) {
    if (ImGui::MenuItem("Point Light"))
      createLight("Point Light", Light::point(glm::vec3(1.0f), 2.0f));
    if (ImGui::MenuItem("Spot Light"))
      createLight("Spot Light", Light::spot(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 3.0f, 15.0f, 25.0f));
    if (ImGui::MenuItem("Directional Light"))
      createLight("Directional Light", Light::directional(glm::vec3(-0.3f, -1.0f, -0.3f), glm::vec3(1.0f), 1.0f));
    ImGui::EndMenu();
  }

  if (ImGui::MenuItem("Camera")) {
    engine.editing().beginCheckpoint();
    Entity e = engine.entities().create("Camera").withTransform(pos).withComponent<Camera>().build();
    auto &cam = componentManager.get<Camera>(e);
    cam.position = pos;
    finish(e);
  }

  if (ImGui::BeginMenu("Effects")) {
    if (ImGui::MenuItem("Particle Emitter")) {
      engine.editing().beginCheckpoint();
      Entity e =
          engine.entities().create("Particle Emitter").withTransform(pos).withComponent<ParticleEmitter>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Decal")) {
      engine.editing().beginCheckpoint();
      const Transform place = parent == -1 ? newDecalPlace(engine) : Transform(pos, glm::vec3(0.0f), glm::vec3(1.0f));
      Entity e = engine.entities()
                     .create("Decal")
                     .withTransform(place.position, place.rotation)
                     .withComponent<Decal>()
                     .build();
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A picture on the ground and the models below it: dirt, cracks, posters");
    if (ImGui::MenuItem("Cubemap")) {
      engine.editing().beginCheckpoint();
      Entity e = engine.entities().create("Cubemap").withTransform(pos).withComponent<Cubemap>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Lightmap")) {
      engine.editing().beginCheckpoint();
      Entity e = engine.entities().create("Lightmap").withComponent<Lightmap>().build();
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Bakes the scene's light into textures for its static models. One per scene.");
    if (ImGui::MenuItem("Light Probe Volume")) {
      engine.editing().beginCheckpoint();
      Entity e =
          engine.entities().create("Light Probe Volume").withTransform(pos).withComponent<LightProbeVolume>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Cubemap + Light Probes")) {
      engine.editing().beginCheckpoint();
      Entity e = engine.entities()
                     .create("Room Lighting")
                     .withTransform(pos)
                     .withComponent<Cubemap>()
                     .withComponent<LightProbeVolume>()
                     .build();
      componentManager.get<LightProbeVolume>(e).size = componentManager.get<Cubemap>(e).size;
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("One entity with both, over the same box: a room's reflections and its baked light");
    ImGui::EndMenu();
  }

  ImGui::Separator();

  if (ImGui::MenuItem("Prefab...")) {
    m_pendingFileCreate = {PendingFileCreate::Kind::Prefab, parent, scenePath};
    static const SDL_DialogFileFilter filters[] = {{"Prefabs", "json"}};
    SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1, nullptr,
                           false);
  }
}

void EditorUISystem::renderAddEntityPopup(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  if (!ImGui::BeginPopup("AddEntityPopup"))
    return;
  renderCreateEntityMenuItems(engine, systemManager, componentManager);
  ImGui::EndPopup();
}
