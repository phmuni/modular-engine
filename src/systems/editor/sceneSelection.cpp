// The scene selected in the Scene Explorer (a click on its header): the gizmo that moves all its root entities (W move,
// E turn around Y, as ImGuizmo gives them), and the Scene section of the Properties panel (its file, its actions and its
// streaming area, if a world streams). Part of EditorUISystem, kept apart from editorUISystem.cpp.

#define GLM_ENABLE_EXPERIMENTAL
#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include "systems/transformSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <filesystem>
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

// The World and Focus choices of a scene: the world it starts when it is the active one, and the entity its distances
// are measured from. A change is a scene edit (Engine::setSceneWorld: one undo step, applied at once when active).
void renderWorldChoice(Engine &engine, ComponentManager &componentManager, const EntityManager::Scene &scene) {
  SceneWorld edited = scene.world;
  const std::string worldShown = scene.world.world.empty() ? std::string("(none)") : scene.world.world;
  if (ImGui::BeginCombo("World##sceneWorld", worldShown.c_str())) {
    std::vector<std::string> worlds = engine.getSceneSerializer().listScenes("worlds");
    if (!scene.world.world.empty() && std::find(worlds.begin(), worlds.end(), scene.world.world) == worlds.end())
      worlds.push_back(scene.world.world); // a file outside the folder, as the scene file names it
    if (ImGui::Selectable("(none)##sceneWorld", scene.world.world.empty()))
      edited.world.clear();
    for (const std::string &path : worlds)
      if (ImGui::Selectable((path + "##sceneWorld").c_str(), path == scene.world.world))
        edited.world = path;
    ImGui::EndCombo();
  }
  const std::string focusShown = scene.world.focus.empty() ? std::string("(camera)") : scene.world.focus;
  if (ImGui::BeginCombo("Focus##sceneWorld", focusShown.c_str())) {
    if (ImGui::Selectable("(camera)##sceneWorld", scene.world.focus.empty()))
      edited.focus.clear();
    for (Entity entity : engine.getEntityManager().entitiesOf(scene.id)) {
      const Name *name = componentManager.tryGet<Name>(entity);
      if (!name || name->name.empty())
        continue;
      if (ImGui::Selectable((name->name + "##sceneFocus" + std::to_string(entity)).c_str(), name->name == scene.world.focus))
        edited.focus = name->name;
    }
    ImGui::EndCombo();
  }
  if (edited != scene.world)
    engine.setSceneWorld(scene.path, edited);
}
} // namespace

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
  if (ImGui::Button("Save As...##sceneSection")) {
    entityManager.setActiveScene(scene->id);
    openSaveAs();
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

  // The streaming part: the scene as an area of the running world
  ImGui::Separator();
  ImGui::TextDisabled("Streaming");
  if (!engine.isStreaming()) {
    ImGui::TextDisabled("No world is streaming: start one in the World window");
    return;
  }
  syncWorldEdit(engine);
  const std::string key = SceneSerializer::sceneKey(scene->path);
  const int index = scene->path.empty() ? -1 : areaIndexOf(m_worldEdit, key);
  if (index < 0) {
    ImGui::TextDisabled("Not an area of the world");
    ImGui::BeginDisabled(scene->path.empty());
    if (ImGui::Button("Add to world as area##sceneSection")) {
      std::string error;
      addWorldArea(engine, systemManager, componentManager, scene->path, &error);
    }
    ImGui::EndDisabled();
    return;
  }

  renderWorldAreaFields(engine, index);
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
