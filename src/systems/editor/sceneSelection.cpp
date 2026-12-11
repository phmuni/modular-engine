// The scene selected in the Scene Explorer (a click on its header): the gizmo that moves all its root entities (W move,
// E turn around Y, as ImGuizmo gives them), and the Scene section of the Properties panel (its file, its actions and its
// streaming area, if a world streams). Part of EditorUISystem, kept apart from editorUISystem.cpp.

#define GLM_ENABLE_EXPERIMENTAL
#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/lightSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include "systems/transformSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui/imgui_internal.h>

namespace {
constexpr const char *kGamePanel = "Game"; // the docked view ImGuizmo may take the mouse from (see renderGizmoOn)

// TransformSystem rotates by Y, then X, then Z, as in editorUISystem.cpp
glm::quat rotationOf(const Transform &transform) {
  const glm::vec3 radians = glm::radians(transform.rotation);
  return glm::quat_cast(glm::eulerAngleYXZ(radians.y, radians.x, radians.z));
}

std::string baseName(const std::string &path) { return std::filesystem::path(path).filename().string(); }

// The open scene with this id, or null
const EntityManager::Scene *sceneWithId(Engine &engine, int id) {
  for (const EntityManager::Scene &scene : engine.getEntityManager().scenes())
    if (scene.id == id)
      return &scene;
  return nullptr;
}

// The index of the area of `world` whose scene has this key, or -1
int areaIndexOf(const StreamingWorld &world, const std::string &key) {
  for (size_t i = 0; i < world.areas.size(); ++i)
    if (SceneSerializer::sceneKey(world.areas[i].scene) == key)
      return static_cast<int>(i);
  return -1;
}

// The Focus and default streaming distances of a scene (format v3: areas live in the scene file, no separate World).
void renderWorldChoice(Engine &engine, ComponentManager &componentManager, const EntityManager::Scene &scene) {
  SceneWorld edited = scene.world;
  const std::string focusShown = scene.world.focus.empty() ? std::string("(camera)") : scene.world.focus;
  if (ImGui::BeginCombo("Focus##sceneWorld", focusShown.c_str())) {
    if (ImGui::Selectable("(camera)##sceneWorld", scene.world.focus.empty()))
      edited.focus.clear();
    auto listEntities = [&](int id, const char *suffix) {
      for (Entity entity : engine.getEntityManager().entitiesOf(id)) {
        const Name *name = componentManager.tryGet<Name>(entity);
        if (!name || name->name.empty())
          continue;
        const std::string label = name->name + suffix + "##sceneFocus" + std::to_string(entity);
        if (ImGui::Selectable(label.c_str(), name->name == scene.world.focus))
          edited.focus = name->name;
      }
    };
    if (engine.getEntityManager().gameSceneId() != -1)
      listEntities(engine.getEntityManager().gameSceneId(), "  (Game)");
    listEntities(scene.id, "");
    ImGui::EndCombo();
  }
  if (!edited.areas.empty()) {
    float loadD = edited.loadDistance >= 0.0f ? edited.loadDistance : 40.0f;
    float unloadD = edited.unloadDistance >= 0.0f ? edited.unloadDistance : 60.0f;
    if (ImGui::DragFloat("Load distance##sceneWorld", &loadD, 0.5f, 0.0f, 100000.0f, "%.1f"))
      edited.loadDistance = loadD;
    if (ImGui::DragFloat("Unload distance##sceneWorld", &unloadD, 0.5f, loadD + 0.1f, 100000.0f, "%.1f"))
      edited.unloadDistance = std::max(unloadD, loadD + 0.1f);
  }
  if (edited != scene.world)
    engine.setSceneWorld(scene.path, edited);
}
} // namespace

void EditorUISystem::selectEnvironment() {
  setSelection({});
  m_selectionAnchor = -1;
  m_environmentSelected = true;
}

void EditorUISystem::selectSceneArea(int index) {
  setSelection({});
  m_selectionAnchor = -1;
  m_selectedSceneArea = index;
}

bool EditorUISystem::createNewArea(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (engine.isTesting())
    return false;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active)
    return false;
  const std::string stem = active->path.empty() ? std::string("untitled")
                                                : std::filesystem::path(active->path).stem().string();
  std::string relPath;
  for (int n = 1; n < 10000; ++n) {
    const std::string candidate = "scenes/" + stem + "/area_" + std::to_string(n) + ".json";
    if (!std::filesystem::exists(EngineConfig::resolveAsset(candidate))) {
      relPath = candidate;
      break;
    }
  }
  if (relPath.empty())
    return false;
  const std::string resolved = EngineConfig::resolveAsset(relPath);
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(resolved).parent_path(), ec);
  std::ofstream out(resolved);
  if (!out)
    return false;
  out << "{\n  \"format\": \"modular-engine-scene\",\n  \"version\": 3,\n  \"kind\": \"area\",\n  \"entities\": []\n}\n";
  out.close();
  return addSceneArea(engine, systemManager, componentManager, relPath);
}

bool EditorUISystem::addSceneArea(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  const std::string &scenePath) {
  if (engine.isTesting())
    return false;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active)
    return false;
  const std::string prefix(EngineConfig::ASSETS_PREFIX);
  std::string rel = scenePath.compare(0, prefix.size(), prefix) == 0 ? scenePath.substr(prefix.size()) : scenePath;
  if (rel.empty())
    return false;
  const std::string key = SceneSerializer::sceneKey(rel);
  if (key == active->key)
    return false;
  SceneWorld edited = active->world;
  for (const SceneArea &existing : edited.areas)
    if (SceneSerializer::sceneKey(existing.scene) == key)
      return false;
  if (edited.loadDistance < 0.0f)
    edited.loadDistance = 40.0f;
  if (edited.unloadDistance <= edited.loadDistance)
    edited.unloadDistance = edited.loadDistance + 20.0f;

  SceneArea area;
  area.scene = rel;
  area.load = AreaLoadMode::Distance;
  area.hasBounds = true;
  if (const auto bounds = engine.sceneBounds(rel)) {
    area.autoBounds = true;
    area.min = bounds->first - glm::vec3(area.margin);
    area.max = bounds->second + glm::vec3(area.margin);
  } else {
    glm::vec3 centre(0.0f);
    auto &cameraSystem = systemManager.getSystem<CameraSystem>();
    if (const Camera *camera = componentManager.tryGet<Camera>(cameraSystem.getActiveCamera()))
      centre = camera->position + glm::normalize(camera->front) * 10.0f;
    area.min = centre - glm::vec3(5.0f);
    area.max = centre + glm::vec3(5.0f);
  }
  edited.areas.push_back(area);
  if (!engine.setSceneWorld(active->path, edited))
    return false;
  selectSceneArea(static_cast<int>(edited.areas.size()) - 1);
  return true;
}

// Selects a scene: the entity selection goes (a click on a header is not a pick of what is inside the scene)
void EditorUISystem::selectScene(int sceneId) {
  setSelection({});
  m_selectionAnchor = -1;
  m_selectedSceneId = sceneId;
}

// Whether the selected scene is still open; a scene that was closed drops the selection
bool EditorUISystem::sceneSelected(Engine &engine) {
  if (m_selectedSceneId != -1 && !sceneWithId(engine, m_selectedSceneId))
    m_selectedSceneId = -1;
  return m_selectedSceneId != -1;
}

// The scene's root entities (those without a parent; their children are in the scene too and move with them) move by
// the change, a rigid transform in the world. Cameras stay where they are, as in followGizmo.
void EditorUISystem::moveSceneRoots(Engine &engine, ComponentManager &componentManager, int sceneId,
                                    const glm::mat4 &change) {
  const glm::quat turn = glm::quat_cast(glm::mat3(change));
  // Every turn is applied, however small (a slow drag is many 0.05 degree steps): only the float noise of a pure move
  // is left out, so its roots keep their rotation as they were
  const bool turned = glm::length(glm::vec3(turn.x, turn.y, turn.z)) > 1e-6f;
  for (Entity entity : engine.getEntityManager().entitiesOf(sceneId)) {
    Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || componentManager.has<Parent>(entity) || componentManager.has<Camera>(entity))
      continue;
    transform->position = glm::vec3(change * glm::vec4(transform->position, 1.0f));
    if (turned)
      transform->rotation = TransformSystem::eulerDegrees(turn * rotationOf(*transform));
  }
}

// The gizmo of the selected scene, at the centre of its bounds. While it is dragged its matrix is kept (ImGuizmo edits
// it in place), and what changed this frame is applied to the roots; a drag is one undo step (beginEditTracking).
void EditorUISystem::renderSceneGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (!sceneSelected(engine) || engine.isTesting() || !m_viewForEditor)
    return;
  const EntityManager::Scene *scene = sceneWithId(engine, m_selectedSceneId);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  // W and E as for an entity (not while a text field has the keyboard, or the camera is being flown)
  ImGuiIO &io = ImGui::GetIO();
  if (!io.WantTextInput && !ImGuizmo::IsUsing() && !cameraSystem.isNavigating()) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
      m_gizmoOperation = GizmoOperation::Move;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false))
      m_gizmoOperation = GizmoOperation::Rotate;
  }
  // The scene has no scale or resize: those modes give it the move gizmo
  const bool move = m_gizmoOperation != GizmoOperation::Rotate;
  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);

  // The pivot: the centre of the scene's bounds, else the average of its roots
  glm::vec3 pivot(0.0f);
  if (const auto bounds = engine.sceneBounds(scene->path)) {
    pivot = (bounds->first + bounds->second) * 0.5f;
  } else {
    int count = 0;
    for (Entity entity : engine.getEntityManager().entitiesOf(scene->id)) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (transform && !componentManager.has<Parent>(entity)) {
        pivot += transform->position;
        ++count;
      }
    }
    if (count > 0)
      pivot /= static_cast<float>(count);
  }
  if (!ImGuizmo::IsUsing())
    m_sceneGizmo = glm::translate(glm::mat4(1.0f), pivot);
  const glm::mat4 before = m_sceneGizmo;

  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(m_viewRect.x, m_viewRect.y, m_viewRect.z, m_viewRect.w);
  ImGuizmo::Enable(m_viewForEditor);
  m_gizmoShown = true; // a click on it is the gizmo's, and opens the drag's undo step (beginEditTracking)
  const bool snapping = m_gizmoSnap || io.KeyCtrl;
  const float moveSnap[3] = {0.5f, 0.5f, 0.5f}, turnSnap[3] = {15.0f, 15.0f, 15.0f};
  ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), move ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE_Y,
                       ImGuizmo::WORLD, glm::value_ptr(m_sceneGizmo), nullptr,
                       snapping ? (move ? moveSnap : turnSnap) : nullptr);
  if (m_sceneGizmo != before)
    moveSceneRoots(engine, componentManager, scene->id, m_sceneGizmo * glm::inverse(before));
}

// The Scene section of the Properties panel, for the selected scene: its file and state, the actions of its Explorer
// menu, and its streaming area (the World window's list is the one edited: the same undo steps and saves)
void EditorUISystem::renderSceneSection(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  const EntityManager::Scene *scene = sceneWithId(engine, m_selectedSceneId);
  if (!scene)
    return;
  auto &entityManager = engine.getEntityManager();
  const bool testing = engine.isTesting();
  const bool active = entityManager.activeScene() == scene->id;
  const std::string name = scene->path.empty() ? std::string("untitled") : baseName(scene->path);
  ImGui::TextDisabled("Scene");
  ImGui::Text("%s%s", name.c_str(), engine.isSceneDirty(scene->path) ? " *" : "");
  if (!scene->path.empty())
    ImGui::TextDisabled("%s", scene->path.c_str());
  ImGui::Text("%zu entities%s", entityManager.entitiesOf(scene->id).size(),
              active ? ", the active scene (new entities go here)" : "");
  if (const auto bounds = engine.sceneBounds(scene->path))
    ImGui::TextDisabled("Bounds %.1f %.1f %.1f to %.1f %.1f %.1f", bounds->first.x, bounds->first.y, bounds->first.z,
                        bounds->second.x, bounds->second.y, bounds->second.z);
  else
    ImGui::TextDisabled("No models: no bounds");
  renderWorldChoice(engine, componentManager, *scene);
  if (!active && ImGui::Button("Set Active##sceneSection"))
    entityManager.setActiveScene(scene->id);
  ImGui::BeginDisabled(testing);
  ImGui::SameLine();
  if (ImGui::Button("Save##sceneSection")) {
    if (scene->path.empty()) {
      entityManager.setActiveScene(scene->id); // Save As names the active scene
      openSaveAs();
    } else if (engine.saveOpenScene(scene->path)) {
      rememberScene(scene->path);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button(scene->path.empty() ? "Save As...##sceneSection" : "Duplicate...##sceneSection")) {
    entityManager.setActiveScene(scene->id);
    if (scene->path.empty())
      openSaveAs();
    else
      openDuplicateScene(scene->path);
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool onlyOne = entityManager.scenes().size() <= 1;
  ImGui::BeginDisabled(testing || onlyOne);
  if (ImGui::Button("Unload##sceneSection"))
    requestScene(engine, SceneAction::Kind::Unload, scene->path);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && (testing || onlyOne))
    ImGui::SetTooltip("%s", testing ? "Not while testing (Play)" : "The only open scene stays (Open Scene replaces it)");

  // Areas summary & New Area action
  ImGui::Separator();
  ImGui::Text("Areas (%zu)", scene->world.areas.size());
  ImGui::BeginDisabled(testing || !active);
  if (ImGui::Button("+ New Area##sceneSection"))
    createNewArea(engine, systemManager, componentManager);
  ImGui::EndDisabled();
}

void EditorUISystem::renderEnvironmentSection(Engine &engine, SystemManager &systemManager,
                                              ComponentManager &componentManager) {
  const EntityManager &entities = engine.getEntityManager();
  const bool testing = engine.isTesting();
  ImGui::TextDisabled("Environment");
  ImGui::Separator();

  // Skybox (the active scene's first non-area Skybox)
  Entity skyEntity = -1;
  componentManager.forEachComponent<Skybox>([&](Entity entity, Skybox &) {
    if (skyEntity == -1 && !entities.isAreaEntity(entity))
      skyEntity = entity;
  });
  if (skyEntity != -1) {
    Skybox &sky = componentManager.get<Skybox>(skyEntity);
    if (ImGui::CollapsingHeader("Sky & Ambient", ImGuiTreeNodeFlags_DefaultOpen)) {
      char pathBuf[256];
      std::strncpy(pathBuf, sky.path.c_str(), sizeof(pathBuf) - 1);
      pathBuf[sizeof(pathBuf) - 1] = '\0';
      if (ImGui::InputText("Panorama##env", pathBuf, sizeof(pathBuf)))
        sky.path = pathBuf;
      ImGui::ColorEdit3("Sky color##env", &sky.color.x);
      ImGui::DragFloat("Sky intensity##env", &sky.intensity, 0.05f, 0.0f, 20.0f);
      ImGui::DragFloat("Sky rotation##env", &sky.rotation, 1.0f, -360.0f, 360.0f);
      ImGui::DragFloat("IBL intensity##env", &sky.environmentIntensity, 0.05f, 0.0f, 10.0f);
      ImGui::ColorEdit3("Ambient color##env", &sky.ambientColor.x);
      ImGui::DragFloat("Ambient intensity##env", &sky.ambientIntensity, 0.02f, 0.0f, 5.0f);
      ImGui::Checkbox("Fog##env", &sky.fog.enabled);
      if (sky.fog.enabled) {
        ImGui::Checkbox("Match sky##env", &sky.fog.matchSky);
        if (!sky.fog.matchSky)
          ImGui::ColorEdit3("Fog color##env", &sky.fog.color.x);
        ImGui::DragFloat("Fog start##env", &sky.fog.start, 0.5f, 0.0f, 10000.0f);
        ImGui::DragFloat("Fog finish##env", &sky.fog.finish, 0.5f, 0.0f, 10000.0f);
      }
      drawVolumetricFog(sky.volumetricFog);
    }
  } else {
    ImGui::TextDisabled("No Skybox in this scene");
    ImGui::BeginDisabled(testing);
    if (ImGui::Button("+ Add Sky / Environment##env")) {
      engine.setSkyColor(glm::vec3(0.45f, 0.65f, 0.9f));
    }
    ImGui::EndDisabled();
  }

  ImGui::Separator();
  // Directional light(s) of the active scene
  std::vector<Entity> suns;
  for (Entity entity : systemManager.getSystem<LightSystem>().getLights()) {
    if (entities.isAreaEntity(entity))
      continue;
    if (const Light *light = componentManager.tryGet<Light>(entity); light && light->type == LightType::Directional)
      suns.push_back(entity);
  }
  if (ImGui::CollapsingHeader("Sun / Directional Lights", ImGuiTreeNodeFlags_DefaultOpen)) {
    for (Entity sun : suns) {
      Light &light = componentManager.get<Light>(sun);
      const Name *name = componentManager.tryGet<Name>(sun);
      const std::string label = (name && !name->name.empty() ? name->name : "Sun") + "##envSun" + std::to_string(sun);
      ImGui::PushID(sun);
      if (ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::ColorEdit3("Color", &light.color.x);
        ImGui::DragFloat("Intensity", &light.intensity, 0.05f, 0.0f, 50.0f);
        ImGui::DragFloat3("Direction", &light.direction.x, 0.02f, -1.0f, 1.0f);
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
    if (suns.empty()) {
      ImGui::TextDisabled("No directional light in this scene");
      ImGui::BeginDisabled(testing);
      if (ImGui::Button("+ Add Sun##env"))
        engine.createLightEntity("Sun", glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(-0.4f, -1.0f, -0.3f), glm::vec3(1.0f),
                                 LightType::Directional, 1.0f, 0.0f, 0.0f);
      ImGui::EndDisabled();
    }
  }
}

void EditorUISystem::renderSceneAreaSection(Engine &engine) {
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active || m_selectedSceneArea < 0 || m_selectedSceneArea >= static_cast<int>(active->world.areas.size())) {
    m_selectedSceneArea = -1;
    return;
  }
  SceneWorld edited = active->world;
  SceneArea &area = edited.areas[m_selectedSceneArea];
  const std::string key = SceneSerializer::sceneKey(area.scene);

  ImGui::TextDisabled("Area");
  ImGui::Text("%s", std::filesystem::path(area.scene).stem().string().c_str());
  ImGui::TextDisabled("%s", area.scene.c_str());

  const std::vector<StreamingArea> running = engine.streamingAreas();
  const auto state = std::find_if(running.begin(), running.end(), [&](const StreamingArea &other) {
    return SceneSerializer::sceneKey(other.scene) == key;
  });
  if (state != running.end()) {
    ImGui::Text("State: %s", streamingStateName(state->state));
    if (state->distance >= 0.0f) {
      ImGui::SameLine();
      ImGui::TextDisabled("%.1f away", state->distance);
    }
  }

  // Load mode: Always / Distance / Script
  static const char *kModes[] = {"Always", "Distance", "Script"};
  int modeIdx = area.load == AreaLoadMode::Always ? 0 : area.load == AreaLoadMode::Distance ? 1 : 2;
  if (ImGui::Combo("Load##areaProp", &modeIdx, kModes, 3)) {
    area.load = modeIdx == 0 ? AreaLoadMode::Always : modeIdx == 1 ? AreaLoadMode::Distance : AreaLoadMode::Script;
    if (area.load == AreaLoadMode::Distance) {
      area.hasBounds = true;
      if (edited.loadDistance < 0.0f)
        edited.loadDistance = 40.0f;
      if (edited.unloadDistance <= edited.loadDistance)
        edited.unloadDistance = edited.loadDistance + 20.0f;
    }
  }

  if (area.load == AreaLoadMode::Distance) {
    bool pinned = engine.isStreamingAreaPinned(area.scene);
    if (ImGui::Checkbox("Pinned (stays loaded)##areaProp", &pinned))
      setAreaPinned(engine, area.scene, pinned);

    if (ImGui::Checkbox("Own distances##areaProp", &area.ownDistances)) {
      if (area.ownDistances) {
        area.loadDistance = edited.loadDistance >= 0.0f ? edited.loadDistance : 40.0f;
        area.unloadDistance = edited.unloadDistance > area.loadDistance ? edited.unloadDistance : area.loadDistance + 20.0f;
      }
    }
    if (area.ownDistances) {
      ImGui::DragFloat("Load distance##areaProp", &area.loadDistance, 0.5f, 0.0f, 100000.0f, "%.1f");
      ImGui::DragFloat("Unload distance##areaProp", &area.unloadDistance, 0.5f, area.loadDistance + 0.1f, 100000.0f,
                       "%.1f");
    } else {
      ImGui::TextDisabled("Load %.1f, unload %.1f (scene default)", edited.loadDistance, edited.unloadDistance);
    }
  } else {
    ImGui::Checkbox("Has bounds##areaProp", &area.hasBounds);
  }

  if (area.load == AreaLoadMode::Distance || area.hasBounds) {
    ImGui::Checkbox("Auto bounds (from scene)##areaProp", &area.autoBounds);
    if (area.autoBounds)
      ImGui::DragFloat("Margin##areaProp", &area.margin, 0.1f, 0.0f, 1000.0f, "%.1f");
    const auto fit = engine.sceneBounds(area.scene);
    ImGui::BeginDisabled(!fit.has_value());
    if (ImGui::Button("Fit to scene##areaProp") && fit.has_value()) {
      area.min = fit->first - glm::vec3(area.margin);
      area.max = fit->second + glm::vec3(area.margin);
    }
    ImGui::EndDisabled();
    if (ImGui::DragFloat3("Min##areaProp", &area.min.x, 0.1f) | ImGui::DragFloat3("Max##areaProp", &area.max.x, 0.1f))
      area.autoBounds = false;
    for (int axis = 0; axis < 3; ++axis)
      if (area.max[axis] < area.min[axis] + 0.01f)
        area.max[axis] = area.min[axis] + 0.01f;
  }

  ImGui::Separator();
  if (ImGui::CollapsingHeader("Environment Override##areaProp",
                              area.environment.enabled ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None)) {
    AreaEnvironment &env = area.environment;
    if (ImGui::Checkbox("Enable override##areaEnv", &env.enabled) && env.enabled && !area.hasBounds) {
      area.hasBounds = true;
      if (area.min == area.max) {
        area.min = glm::vec3(-10.0f, -2.0f, -10.0f);
        area.max = glm::vec3(10.0f, 10.0f, 10.0f);
      }
    }
    if (env.enabled) {
      if (!area.hasBounds)
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "Needs bounds to trigger");
      ImGui::DragFloat("Blend distance##areaEnv", &env.blendDistance, 0.25f, 0.0f, 500.0f, "%.1f m");
      ImGui::DragInt("Priority##areaEnv", &env.priority);

      ImGui::Checkbox("Sky color##areaEnv", &env.overrideSkyColor);
      if (env.overrideSkyColor) {
        ImGui::Indent();
        ImGui::ColorEdit3("Color##areaEnvSky", &env.skyColor.x);
        ImGui::Unindent();
      }

      ImGui::Checkbox("Ambient / Sky lighting##areaEnv", &env.overrideAmbient);
      if (env.overrideAmbient) {
        ImGui::Indent();
        ImGui::ColorEdit3("Ambient color##areaEnvAmb", &env.ambientColor.x);
        ImGui::DragFloat("Ambient intensity##areaEnvAmb", &env.ambientIntensity, 0.02f, 0.0f, 10.0f, "%.2f");
        ImGui::DragFloat("Sky lighting##areaEnvAmb", &env.environmentIntensity, 0.02f, 0.0f, 10.0f, "%.2f");
        ImGui::Unindent();
      }

      ImGui::Checkbox("Fog##areaEnv", &env.overrideFog);
      if (env.overrideFog) {
        ImGui::Indent();
        ImGui::Checkbox("Enabled##areaEnvFog", &env.fogEnabled);
        if (env.fogEnabled) {
          static const char *kFogModes[] = {"Linear", "Exponential"};
          ImGui::Combo("Mode##areaEnvFog", &env.fogMode, kFogModes, 2);
          ImGui::ColorEdit3("Color##areaEnvFog", &env.fogColor.x);
          if (env.fogMode == 0) {
            ImGui::DragFloat("Start##areaEnvFog", &env.fogStart, 0.5f, 0.0f, 10000.0f, "%.1f");
            ImGui::DragFloat("Finish##areaEnvFog", &env.fogFinish, 0.5f, env.fogStart + 0.1f, 10000.0f, "%.1f");
          } else {
            ImGui::DragFloat("Density##areaEnvFog", &env.fogDensity, 0.001f, 0.0f, 1.0f, "%.4f");
          }
        }
        ImGui::Unindent();
      }

      ImGui::Checkbox("Sun##areaEnv", &env.overrideSun);
      if (env.overrideSun) {
        ImGui::Indent();
        ImGui::ColorEdit3("Color##areaEnvSun", &env.sunColor.x);
        ImGui::DragFloat("Intensity##areaEnvSun", &env.sunIntensity, 0.05f, 0.0f, 50.0f, "%.2f");
        ImGui::DragFloat3("Direction##areaEnvSun", &env.sunDirection.x, 0.02f, -1.0f, 1.0f, "%.2f");
        ImGui::Unindent();
      }

      ImGui::Checkbox("Music##areaEnv", &env.overrideMusic);
      if (env.overrideMusic) {
        ImGui::Indent();
        char musicBuf[256];
        std::snprintf(musicBuf, sizeof(musicBuf), "%s", env.music.c_str());
        if (ImGui::InputTextWithHint("Track##areaEnvMus", "sounds/music.wav (drop from Assets)", musicBuf,
                                     sizeof(musicBuf)))
          env.music = musicBuf;
        if (ImGui::BeginDragDropTarget()) {
          const ImGuiPayload *asset = ImGui::GetDragDropPayload();
          if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
              AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Sound &&
              ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
            env.music = static_cast<const char *>(asset->Data);
          ImGui::EndDragDropTarget();
        }
        ImGui::DragFloat("Volume##areaEnvMus", &env.musicVolume, 0.02f, 0.0f, 2.0f, "%.2f");
        ImGui::DragFloat("Fade (s)##areaEnvMus", &env.musicFade, 0.05f, 0.0f, 10.0f, "%.2f");
        ImGui::Unindent();
      }
    }
  }

  ImGui::Separator();
  if (ImGui::Button("Rename##areaProp"))
    openRenameScene(area.scene);
  ImGui::SameLine();
  if (ImGui::Button("Delete##areaProp"))
    m_areaToDelete = area.scene;
  ImGui::SetItemTooltip("Takes the area out of the scene; its file stays");

  if (edited != active->world)
    engine.setSceneWorld(active->path, edited);
}

// The fields of a streaming area of the window's list: pin, state, own distances, auto bounds and margin, Fit to scene,
// Select in World window and Remove from world. The Scene section and the Streaming area section both show them.
void EditorUISystem::renderWorldAreaFields(Engine &engine, int index) {
  const std::string key = SceneSerializer::sceneKey(m_worldEdit.areas[index].scene);
  bool pinned = engine.isStreamingAreaPinned(m_worldEdit.areas[index].scene);
  if (ImGui::Checkbox("Pinned (stays loaded)##sceneArea", &pinned))
    setAreaPinned(engine, m_worldEdit.areas[index].scene, pinned);
  const StreamingWorld before = m_worldEdit; // for the asset history, before this frame's edits
  const bool dirtyBefore = m_worldDirty;
  StreamingArea &area = m_worldEdit.areas[index];
  const std::vector<StreamingArea> running = engine.streamingAreas();
  const auto state = std::find_if(running.begin(), running.end(), [&](const StreamingArea &other) {
    return SceneSerializer::sceneKey(other.scene) == key;
  });
  if (state != running.end()) {
    ImGui::Text("State: %s", streamingStateName(state->state));
    if (state->distance >= 0.0f) {
      ImGui::SameLine();
      ImGui::TextDisabled("%.1f away", state->distance);
    }
  } else {
    ImGui::TextDisabled("Not in the running world yet (an unsaved change)");
  }
  bool edited = false, remove = false;
  if (ImGui::Checkbox("Own distances##sceneArea", &area.ownDistances)) {
    if (area.ownDistances) { // starts from what it had
      area.loadDistance = std::max(area.loadDistance, 0.0f);
      area.unloadDistance = std::max(area.unloadDistance, 0.0f);
    } else {
      area.loadDistance = m_worldEdit.loadDistance;
      area.unloadDistance = m_worldEdit.unloadDistance;
    }
    edited = true;
  }
  if (area.ownDistances) {
    edited |= ImGui::DragFloat("Load##sceneArea", &area.loadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
    edited |= ImGui::DragFloat("Unload##sceneArea", &area.unloadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
  } else {
    ImGui::TextDisabled("Load %.1f, unload %.1f (top-level)", m_worldEdit.loadDistance, m_worldEdit.unloadDistance);
  }
  if (ImGui::Checkbox("Auto bounds (from the scene)##sceneArea", &area.autoBounds))
    edited = true;
  if (area.autoBounds)
    edited |= ImGui::DragFloat("Margin##sceneArea", &area.margin, 0.1f, 0.0f, 1000.0f, "%.1f");
  const auto fit = engine.sceneBounds(area.scene);
  ImGui::BeginDisabled(!fit.has_value());
  if (ImGui::Button("Fit to scene##sceneArea") && fit.has_value()) {
    area.min = fit->first - glm::vec3(area.margin);
    area.max = fit->second + glm::vec3(area.margin);
    edited = true;
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Select in World window##sceneArea")) {
    m_showWorld = true;
    m_worldArea = index;
  }
  ImGui::SameLine();
  if (ImGui::Button("Remove from world##sceneArea"))
    remove = true;
  if (remove) { // the scene stays open as a plain scene when it is loaded
    m_worldEdit.areas.erase(m_worldEdit.areas.begin() + index);
    m_worldArea = -1;
    edited = true;
  }
  if (edited)
    journalWorldEdit(engine, before, dirtyBefore);
}

// The Streaming area section of the Properties panel: the area selected in the World window or in the Explorer
void EditorUISystem::renderWorldAreaSection(Engine &engine) {
  syncWorldEdit(engine);
  if (m_worldArea < 0 || m_worldArea >= static_cast<int>(m_worldEdit.areas.size()))
    return;
  const StreamingArea &area = m_worldEdit.areas[m_worldArea];
  ImGui::TextDisabled("Streaming area");
  ImGui::Text("%s", baseName(area.scene).c_str());
  ImGui::TextDisabled("%s", area.scene.c_str());
  renderWorldAreaFields(engine, m_worldArea);
}

void EditorUISystem::drawVolumetricFog(VolumetricFog &fog) {
  ImGui::PushID("volumetricFog");
  ImGui::Checkbox("Volumetric fog", &fog.enabled);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Air that the lights show in: shafts of sunlight, cones around lamps. Whether it is drawn, and how "
                      "finely, is the player's setting.");
  if (fog.enabled) {
    ImGui::ColorEdit3("Air color", &fog.color.x);
    ImGui::DragFloat("Air density", &fog.density, 0.0005f, 0.0f, 1.0f, "%.4f");
    ImGui::DragFloat("Up to height", &fog.height, 0.1f, -10000.0f, 10000.0f, "%.1f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Up to this height in the world it is as dense as that; above, it thins out");
    ImGui::DragFloat("Thins out", &fog.falloff, 0.002f, 0.0f, 10.0f, "%.3f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How fast, per unit of height; 0 is the same everywhere");
    ImGui::SliderFloat("Toward the light", &fog.anisotropy, 0.0f, 0.95f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How much brighter it is looking toward a light");
    ImGui::DragFloat("Drawn up to", &fog.distance, 0.5f, 1.0f, 2000.0f, "%.0f");
    ImGui::DragFloat("Ambient", &fog.ambient, 0.01f, 0.0f, 5.0f, "%.2f");
  }
  ImGui::PopID();
}
