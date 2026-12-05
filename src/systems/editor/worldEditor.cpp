// The World window (View > World): the streaming world the game runs, its areas and distances, edited in place and
// saved to its file (assets/worlds). The running world takes each valid edit at once (Engine::setStreamingWorld); what
// is saved is the same world. Not part of the scene's undo: it is a file, like the ragdoll overrides.

#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/streamingSystem.h"
#include <ImGuizmo.h>
#include <imgui/imgui_internal.h>
#include <algorithm>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {
constexpr const char *kGamePanel = "Game"; // the docked view ImGuizmo may take the mouse from (see renderGizmoOn)

// Scene and world files of a folder under assets/, as "<folder>/<path>" (the spelling the world file uses)
std::vector<std::string> filesUnder(const std::string &folder, const std::string &extension, bool recursive) {
  std::vector<std::string> files;
  const std::filesystem::path root = EngineConfig::resolveAsset(folder);
  std::error_code error;
  if (!std::filesystem::is_directory(root, error))
    return files;
  auto add = [&](const std::filesystem::directory_entry &entry) {
    if (entry.is_regular_file(error) && entry.path().extension() == extension)
      files.push_back(folder + "/" + std::filesystem::relative(entry.path(), root, error).generic_string());
  };
  if (recursive) {
    for (const auto &entry : std::filesystem::recursive_directory_iterator(root, error))
      add(entry);
  } else {
    for (const auto &entry : std::filesystem::directory_iterator(root, error))
      add(entry);
  }
  std::sort(files.begin(), files.end());
  return files;
}

// The World window's state before an edit, for the asset history (the window's edits are one step per drag)
AssetHistory::Step worldStep(const StreamingWorld &world, bool dirty) {
  AssetHistory::Step step;
  step.kind = "world";
  step.before = world;
  step.dirtyBefore = dirty;
  return step;
}

std::string baseName(const std::string &path) { return std::filesystem::path(path).filename().string(); }
} // namespace

// Runs the world edit just made on the running streaming system; a refused one stays in the window, with the reason
void EditorUISystem::applyWorldEdit(Engine &engine) {
  std::string error;
  m_worldError = engine.setStreamingWorld(m_worldEdit, &error) ? std::string() : error;
}

void EditorUISystem::renderWorldWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  // The same id with and without the `*`, so the window keeps its place and dock slot when the edit state changes
  const std::string title = m_worldDirty ? "World *###World" : "World###World";
  if (!ImGui::Begin(title.c_str(), &m_showWorld)) {
    ImGui::End();
    return;
  }
  // Opening a world: the one picked is started (its file is what Save writes back). Not while edits are unsaved.
  const bool streaming = engine.isStreaming();
  const std::string current = streaming ? engine.streamingWorldPath() : std::string("none");
  // Edits belong to the world file they were made on: when streaming stops (Stop, a script) or another world starts
  // underneath the window, they are dropped, so Save can never write one world's edits into another's file
  if (m_worldDirty && (!streaming || current != m_worldEditPath)) {
    m_worldDirty = false;
    m_worldArea = -1;
    m_worldError.clear();
  }
  ImGui::BeginDisabled(m_worldDirty);
  if (ImGui::BeginCombo("Open world##world", current.c_str())) {
    for (const std::string &path : filesUnder("worlds", ".json", false))
      if (ImGui::Selectable(path.c_str(), path == current) && engine.startStreaming(path)) {
        m_worldArea = -1;
        m_worldError.clear();
      }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  if (m_worldDirty && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Save the world before opening another one");
  if (!streaming) {
    ImGui::TextDisabled("Pick a world to stream it: its areas load as the camera (or the focus) nears them");
    ImGui::End();
    return;
  }

  // The running world, unless edited here and not saved yet (then the window keeps its edits)
  if (!m_worldDirty) {
    m_worldEdit = engine.streamingWorld();
    m_worldEditPath = current;
  }
  const std::vector<StreamingArea> running = engine.streamingAreas();
  if (m_worldArea >= static_cast<int>(m_worldEdit.areas.size()))
    m_worldArea = -1;

  const StreamingWorld worldAtStart = m_worldEdit; // before this frame's edits, for the asset history
  const bool dirtyAtStart = m_worldDirty;
  bool edited = false;
  edited |= ImGui::DragFloat("Load distance##world", &m_worldEdit.loadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("An area not loaded is loaded when the focus is this close to its box (the top-level value; areas\n"
                      "without their own distances use it)");
  edited |= ImGui::DragFloat("Unload distance##world", &m_worldEdit.unloadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A loaded area is unloaded when the focus is further than this from its box. Must be greater\n"
                      "than the load distance");

  ImGui::Separator();
  ImGui::Text("Areas (%zu)", m_worldEdit.areas.size());
  ImGui::BeginChild("##worldAreas", ImVec2(0, 150.0f * m_uiScale), ImGuiChildFlags_Borders);
  for (size_t i = 0; i < m_worldEdit.areas.size(); ++i) {
    const StreamingArea &area = m_worldEdit.areas[i];
    const auto state = std::find_if(running.begin(), running.end(),
                                    [&](const StreamingArea &other) { return other.scene == area.scene; });
    const std::string label = baseName(area.scene) + "##wa" + std::to_string(i);
    if (ImGui::Selectable(label.c_str(), m_worldArea == static_cast<int>(i), 0, ImVec2(0, 0)))
      m_worldArea = static_cast<int>(i);
    ImGui::SameLine(200.0f * m_uiScale);
    ImGui::TextDisabled("%s", state != running.end() ? streamingStateName(state->state) : "not in the world");
    if (state != running.end() && state->distance >= 0.0f) {
      ImGui::SameLine();
      ImGui::TextDisabled("%.1f away", state->distance);
    }
  }
  ImGui::EndChild();

  // The selected area: its scene, box and distances (an area without its own distances shows the top-level ones)
  if (m_worldArea >= 0) {
    StreamingArea &area = m_worldEdit.areas[m_worldArea];
    ImGui::Text("%s", area.scene.c_str());
    if (ImGui::Checkbox("Own distances##world", &area.ownDistances)) {
      if (area.ownDistances) { // starts from what it had
        area.loadDistance = std::max(area.loadDistance, 0.0f);
        area.unloadDistance = std::max(area.unloadDistance, 0.0f);
      } else {
        area.loadDistance = m_worldEdit.loadDistance;
        area.unloadDistance = m_worldEdit.unloadDistance;
      }
      edited = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Gives this area its own load and unload distances (saved with it); off: the top-level ones");
    if (area.ownDistances) {
      edited |= ImGui::DragFloat("Load##worldArea", &area.loadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
      edited |= ImGui::DragFloat("Unload##worldArea", &area.unloadDistance, 0.1f, 0.0f, 100000.0f, "%.1f");
    } else {
      ImGui::TextDisabled("Load %.1f, unload %.1f (top-level)", m_worldEdit.loadDistance, m_worldEdit.unloadDistance);
    }
    edited |= ImGui::DragFloat3("Min##worldArea", &area.min.x, 0.1f);
    edited |= ImGui::DragFloat3("Max##worldArea", &area.max.x, 0.1f);
    // Min below max on every axis (the viewport gizmo keeps it too)
    for (int axis = 0; axis < 3; ++axis)
      if (area.max[axis] < area.min[axis] + 0.01f)
        area.max[axis] = area.min[axis] + 0.01f;
    if (ImGui::Button("Remove area##world")) {
      m_worldEdit.areas.erase(m_worldEdit.areas.begin() + m_worldArea);
      m_worldArea = -1;
      edited = true;
    }
  }
  if (ImGui::Button("Add area##world"))
    ImGui::OpenPopup("##addArea");
  if (ImGui::BeginPopup("##addArea")) {
    for (const std::string &scene : filesUnder("scenes", ".json", true)) {
      if (ImGui::Selectable(scene.c_str())) {
        StreamingArea area;
        area.scene = scene;
        // Its box: the scene's bounds when it is loaded, else a 10 unit box in front of the camera
        if (const auto bounds = engine.sceneBounds(scene)) {
          area.min = bounds->first;
          area.max = bounds->second;
        } else {
          glm::vec3 centre(0.0f);
          auto &cameraSystem = systemManager.getSystem<CameraSystem>();
          if (const Camera *camera = componentManager.tryGet<Camera>(cameraSystem.getActiveCamera())) {
            centre = camera->position + glm::normalize(camera->front) * 10.0f;
          }
          area.min = centre - glm::vec3(5.0f);
          area.max = centre + glm::vec3(5.0f);
        }
        area.loadDistance = m_worldEdit.loadDistance;
        area.unloadDistance = m_worldEdit.unloadDistance;
        m_worldEdit.areas.push_back(area);
        m_worldArea = static_cast<int>(m_worldEdit.areas.size()) - 1;
        edited = true;
        ImGui::CloseCurrentPopup();
      }
    }
    ImGui::EndPopup();
  }

  if (edited) {
    if (!m_assetHistory.editing())
      m_assetHistory.beginEdit(worldStep(worldAtStart, dirtyAtStart));
    m_worldDirty = true;
    applyWorldEdit(engine);
  }
  ImGui::Separator();
  if (ImGui::Button("Save##world")) {
    std::string error;
    if (!m_worldError.empty()) {
      error = m_worldError;
    } else if (writeWorldFile(engine.streamingWorldPath(), m_worldEdit, error)) {
      m_worldDirty = false;
    }
    m_worldError = error;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Writes %s (the running world is the same as what it says)", engine.streamingWorldPath().c_str());
  if (!m_worldError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_worldError.c_str());
  ImGui::End();
}

// The selected area's box, and its handles: a move gizmo on the centre (W) and a resize on the box's faces (R, which
// ImGuizmo's BOUNDS operation gives). The area takes the gizmo's place while it is selected in the window.
void EditorUISystem::renderWorldAreaGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (m_worldArea < 0 || m_worldArea >= static_cast<int>(m_worldEdit.areas.size()))
    return;
  StreamingArea &area = m_worldEdit.areas[m_worldArea];
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  const glm::mat4 toClip = projection * view;

  // The box in the view, behind the editor's windows
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const glm::vec3 low = area.min, high = area.max;
  glm::vec4 corners[8];
  for (int i = 0; i < 8; ++i)
    corners[i] = toClip * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1.0f);
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f)
        continue;
      drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), IM_COL32(255, 230, 80, 255), 2.0f);
    }

  ImGuiIO &io = ImGui::GetIO();
  if (!io.WantTextInput && !ImGuizmo::IsUsing()) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
      m_gizmoOperation = GizmoOperation::Move;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false))
      m_gizmoOperation = GizmoOperation::Scale;
  }
  // Only the two operations the box has: the others (rotate, resize handles) do nothing to it
  if (m_gizmoOperation != GizmoOperation::Move && m_gizmoOperation != GizmoOperation::Scale)
    return;
  if (!m_viewForEditor)
    return;

  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(m_viewRect.x, m_viewRect.y, m_viewRect.z, m_viewRect.w);
  ImGuizmo::Enable(m_viewForEditor);
  // Marks the gizmo as there, so a click on its handles is the gizmo's and not a pick (which would select what is
  // behind the box and take the area away mid-grab) nor the start of a body drag or marquee
  m_gizmoShown = true;
  const bool snapping = m_gizmoSnap || io.KeyCtrl;
  const float snap[3] = {0.5f, 0.5f, 0.5f};
  const glm::vec3 centre = (low + high) * 0.5f;
  // The world before this frame's change: a drag's undo step goes back to it (commitAssetEdit closes it on release)
  const StreamingWorld worldAtStart = m_worldEdit;
  const bool dirtyAtStart = m_worldDirty;
  glm::mat4 matrix = glm::translate(glm::mat4(1.0f), centre);
  const glm::mat4 before = matrix;
  bool moved = false;
  if (m_gizmoOperation == GizmoOperation::Move) {
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::TRANSLATE, ImGuizmo::WORLD,
                         glm::value_ptr(matrix), nullptr, snapping ? snap : nullptr);
    if (matrix != before) {
      const glm::vec3 step = glm::vec3(matrix[3]) - centre;
      area.min += step;
      area.max += step;
      moved = true;
    }
  } else {
    // The box as offsets from the matrix's origin, which the BOUNDS operation edits in place
    float bounds[6] = {low.x - centre.x, low.y - centre.y, low.z - centre.z,
                       high.x - centre.x, high.y - centre.y, high.z - centre.z};
    const float boundsSnap[3] = {0.5f, 0.5f, 0.5f};
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::BOUNDS, ImGuizmo::LOCAL,
                         glm::value_ptr(matrix), nullptr, nullptr, bounds, snapping ? boundsSnap : nullptr);
    const glm::vec3 origin(matrix[3]);
    const glm::vec3 newLow = origin + glm::vec3(bounds[0], bounds[1], bounds[2]);
    const glm::vec3 newHigh = origin + glm::vec3(bounds[3], bounds[4], bounds[5]);
    if (newLow != low || newHigh != high) {
      area.min = newLow;
      area.max = glm::max(newHigh, newLow + glm::vec3(0.01f)); // min below max on every axis
      moved = true;
    }
  }
  if (moved) {
    if (!m_assetHistory.editing())
      m_assetHistory.beginEdit(worldStep(worldAtStart, dirtyAtStart));
    m_worldDirty = true;
    applyWorldEdit(engine);
  }
}
