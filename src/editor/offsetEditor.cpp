// "Edit in viewport" of the Light, Particle Emitter, Hitbox and Hurtboxes sections: while it is on, the selected
// entity's gizmo is replaced by a handle on one of the component's own points or directions (editor/offsetHandles.h).
// Each drag is one undo step (the gizmo's click opens it, see beginEditTracking).

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <glm/gtc/type_ptr.hpp>
#include <imgui/imgui_internal.h>

void EditorUISystem::editOffset(OffsetHandle handle) {
  m_offsetHandle = handle;
  if (handle != OffsetHandle::None)
    m_jointEdit = m_navLinkEdit = false; // one set of handles at a time
}

OffsetHandle EditorUISystem::offsetHandle(Engine &engine) {
  ComponentManager &componentManager = engine.getComponentManager();
  if (m_offsetHandle == OffsetHandle::None || selectedEntity == -1 || engine.editing().isTesting())
    return OffsetHandle::None;
  const std::vector<OffsetHandle> handles =
      offsetHandlesOf(componentManager, selectedEntity, offsetHandleOwner(m_offsetHandle));
  if (handles.empty())
    return OffsetHandle::None;
  if (offsetHandleOwner(m_offsetHandle) == OffsetHandleOwner::Hurtbox &&
      !hurtboxHandleMatrix(engine.getSystemManager(), componentManager, m_offsetHandle))
    return OffsetHandle::None; // no bone picked, or not one of this model's
  // The component may have lost the one that was picked (a spot light made a point light)
  return std::find(handles.begin(), handles.end(), m_offsetHandle) != handles.end() ? m_offsetHandle : handles.front();
}

void EditorUISystem::drawOffsetHandlePicker(Engine &engine, ComponentManager &componentManager,
                                            OffsetHandleOwner owner) {
  const std::vector<OffsetHandle> handles = offsetHandlesOf(componentManager, selectedEntity, owner);
  if (handles.empty()) // no Transform to place it by
    return;
  ImGui::PushID("offsetHandles");
  ImGui::PushID(static_cast<int>(owner));
  const bool testing = engine.editing().isTesting();
  bool on = m_offsetHandle != OffsetHandle::None && offsetHandleOwner(m_offsetHandle) == owner;
  ImGui::BeginDisabled(testing);
  if (ImGui::Checkbox("Edit in viewport", &on))
    editOffset(on ? handles.front() : OffsetHandle::None);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", testing ? "Works while editing: stop the game first"
                                    : "Replaces the entity's gizmo with a handle on this component alone; the entity\n"
                                      "stays in its place. Each drag is one undo step.");
  if (on && !testing && handles.size() > 1) {
    const OffsetHandle shown = offsetHandle(engine);
    for (size_t i = 0; i < handles.size(); ++i) {
      if (i > 0)
        ImGui::SameLine();
      if (ImGui::RadioButton(offsetHandleName(handles[i]), shown == handles[i]))
        editOffset(handles[i]);
    }
  }
  ImGui::PopID();
  ImGui::PopID();
}

void EditorUISystem::renderOffsetGizmo(SystemManager &systemManager, ComponentManager &componentManager,
                                       OffsetHandle handle) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  const bool hurtbox = offsetHandleOwner(handle) == OffsetHandleOwner::Hurtbox;
  const std::optional<glm::mat4> place = hurtbox ? hurtboxHandleMatrix(systemManager, componentManager, handle)
                                                 : offsetHandleMatrix(componentManager, selectedEntity, handle);
  if (!camera || !place)
    return;
  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  if ((hurtbox || offsetHandleOwner(handle) == OffsetHandleOwner::Hitbox) && !m_showHitboxes)
    drawHitboxes(systemManager, componentManager, selectedEntity); // what its ends make
  if (handle == OffsetHandle::EmitterDirection) {                  // a light draws its own arrow (drawLightGizmo)
    const glm::vec3 from((*place)[3]);
    const glm::vec4 a = projection * view * glm::vec4(from, 1.0f);
    const glm::vec4 b = projection * view * glm::vec4(from + glm::vec3((*place)[1]) * 1.5f, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f) {
      ImGui::GetBackgroundDrawList()->AddLine(fromClip(a), fromClip(b), IM_COL32(255, 170, 70, 240), 2.0f);
      ImGui::GetBackgroundDrawList()->AddCircleFilled(fromClip(b), 4.0f, IM_COL32(255, 170, 70, 240));
    }
  }

  m_gizmo.begin(toolView());
  const bool turns = offsetHandleTurns(handle);
  const float snap[3] = {0.1f, 0.1f, 0.1f};
  glm::mat4 matrix = *place;
  ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), turns ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE,
                       ImGuizmo::WORLD, glm::value_ptr(matrix), nullptr, m_gizmo.snapping() && !turns ? snap : nullptr);
  if (matrix != *place && hurtbox)
    setHurtboxHandle(systemManager, componentManager, handle, glm::vec3(matrix[3]));
  else if (matrix != *place)
    setOffsetHandle(componentManager, selectedEntity, handle, matrix);
}
