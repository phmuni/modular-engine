// Area bounds auto-fitting, area box gizmo, and area pinning for v3 scenes (SceneWorld).

#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include <ImGuizmo.h>
#include <imgui/imgui_internal.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <unordered_set>

namespace {
constexpr const char *kGamePanel = "Game"; // the docked view ImGuizmo may take the mouse from (see renderGizmoOn)
constexpr float kBoundsEpsilon = 1e-4f;   // auto bounds this close to the scene's are left alone (no edit each frame)
} // namespace

// Once a frame: an area with autoBounds gets its scene's content bounds plus the margin while the scene is loaded.
// Writes into the active scene's SceneWorld without creating an undo step of its own (derived value), marking the
// parent scene dirty only when the box actually changes.
void EditorUISystem::updateAutoBounds(Engine &engine) {
  if (engine.isTesting())
    return;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active || active->world.areas.empty())
    return;
  SceneWorld edited = active->world;
  bool changed = false;
  // A scene edited in the editor, and one that just stopped being dirty (undone back to how it was saved, or saved):
  // its box follows it either way, so undoing a scene move brings the box back too
  std::unordered_set<std::string> dirtyNow;
  for (SceneArea &area : edited.areas) {
    const bool dirty = engine.isSceneDirty(area.scene);
    if (dirty)
      dirtyNow.insert(area.scene);
    if (!area.autoBounds || !(dirty || m_autoBoundsDirty.count(area.scene)))
      continue;
    const auto bounds = engine.sceneBounds(area.scene);
    if (!bounds) // not loaded, or no models: the box stays where it is
      continue;
    const glm::vec3 low = bounds->first - glm::vec3(area.margin), high = bounds->second + glm::vec3(area.margin);
    if (!area.hasBounds || glm::distance(low, area.min) > kBoundsEpsilon ||
        glm::distance(high, area.max) > kBoundsEpsilon) {
      area.hasBounds = true;
      area.min = low;
      area.max = high;
      changed = true;
    }
  }
  m_autoBoundsDirty = std::move(dirtyNow);
  if (!changed)
    return;
  engine.setSceneWorld(active->path, edited, /*recordUndo=*/false);
}

// The selected area's box, and its handles: a move gizmo on the centre (W) and a resize on the box's faces (R, which
// ImGuizmo's BOUNDS operation gives). The area takes the gizmo's place while it is selected in the Explorer.
void EditorUISystem::renderWorldAreaGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
  if (m_selectedSceneArea < 0 || !activeScene ||
      m_selectedSceneArea >= static_cast<int>(activeScene->world.areas.size()))
    return;
  const SceneArea &sa = activeScene->world.areas[m_selectedSceneArea];
  if (sa.load != AreaLoadMode::Distance && !sa.hasBounds)
    return;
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
  const glm::vec3 low = sa.min;
  const glm::vec3 high = sa.max;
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
  // Its label: a trigger box, which moving does not move the scene's content
  const glm::vec4 centreClip = toClip * glm::vec4((low + high) * 0.5f, 1.0f);
  if (centreClip.w > 0.01f)
    drawList->AddText(ImVec2(fromClip(centreClip).x + 6.0f, fromClip(centreClip).y - 6.0f), IM_COL32(255, 230, 80, 255),
                      "Area bounds: moving it does not move the area's content");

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
  m_gizmoShown = true;
  const bool snapping = m_gizmoSnap || io.KeyCtrl;
  const float snap[3] = {0.5f, 0.5f, 0.5f};
  const glm::vec3 centre = (low + high) * 0.5f;
  glm::mat4 matrix = glm::translate(glm::mat4(1.0f), centre);
  const glm::mat4 before = matrix;
  glm::vec3 newLow = low, newHigh = high;
  bool moved = false;
  if (m_gizmoOperation == GizmoOperation::Move) {
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::TRANSLATE, ImGuizmo::WORLD,
                         glm::value_ptr(matrix), nullptr, snapping ? snap : nullptr);
    if (matrix != before) {
      const glm::vec3 step = glm::vec3(matrix[3]) - centre;
      newLow = low + step;
      newHigh = high + step;
      moved = true;
    }
  } else {
    float bounds[6] = {low.x - centre.x, low.y - centre.y, low.z - centre.z,
                       high.x - centre.x, high.y - centre.y, high.z - centre.z};
    const float boundsSnap[3] = {0.5f, 0.5f, 0.5f};
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ImGuizmo::BOUNDS, ImGuizmo::LOCAL,
                         glm::value_ptr(matrix), nullptr, nullptr, bounds, snapping ? boundsSnap : nullptr);
    const glm::vec3 origin(matrix[3]);
    newLow = origin + glm::vec3(bounds[0], bounds[1], bounds[2]);
    newHigh = origin + glm::vec3(bounds[3], bounds[4], bounds[5]);
    if (newLow != low || newHigh != high) {
      newHigh = glm::max(newHigh, newLow + glm::vec3(0.01f));
      moved = true;
    }
  }
  if (moved) {
    SceneWorld edited = activeScene->world;
    edited.areas[m_selectedSceneArea].min = newLow;
    edited.areas[m_selectedSceneArea].max = newHigh;
    edited.areas[m_selectedSceneArea].autoBounds = false;
    engine.setSceneWorld(activeScene->path, edited);
  }
}

void EditorUISystem::loadAndPinArea(Engine &engine, const std::string &scene) {
  engine.pinStreamingArea(scene, true);
  engine.loadArea(scene);
}

void EditorUISystem::setAreaPinned(Engine &engine, const std::string &scene, bool pinned) {
  engine.pinStreamingArea(scene, pinned);
}
