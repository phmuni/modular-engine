// "Edit in viewport" of the Light, Particle Emitter, Hitbox and Hurtboxes sections: while it is on, the selected
// entity's gizmo is replaced by a handle on one of the component's own points or directions (editor/offsetHandles.h).
// Each drag is one undo step (the gizmo's click opens it, see beginEditTracking).

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/light.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cfloat>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui/imgui_internal.h>

void EditorUISystem::editOffset(OffsetHandle handle) {
  if (handle != OffsetHandle::None)
    stopViewportEdit(); // one set of handles at a time
  m_offsetHandle = handle;
}

bool EditorUISystem::viewportEditButton(bool on, bool testing, const char *tooltip) {
  on = on && !testing;
  ImGui::BeginDisabled(testing);
  if (on)
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  const bool pressed =
      ImGui::Button(on ? "Done###editInViewport" : "Edit in viewport###editInViewport", ImVec2(-FLT_MIN, 0.0f));
  if (on)
    ImGui::PopStyleColor();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", testing ? "Works while editing: stop the game first"
                            : on    ? "Back to the entity's own gizmo (Esc)"
                                    : tooltip);
  return pressed;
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
  if (viewportEditButton(on, testing,
                         "Replaces the entity's gizmo with handles on this component alone; the entity\n"
                         "stays in its place. Click a dot to pick it, or drag it right away; Local axes\n"
                         "and Snap count here too. Each drag is one undo step.")) {
    on = !on;
    editOffset(on ? handles.front() : OffsetHandle::None);
  }
  const OffsetHandle shown = on && !testing ? offsetHandle(engine) : OffsetHandle::None;
  if (shown != OffsetHandle::None && handles.size() > 1) {
    for (size_t i = 0; i < handles.size(); ++i) {
      if (i > 0)
        ImGui::SameLine();
      if (ImGui::RadioButton(offsetHandleName(handles[i]), shown == handles[i]))
        editOffset(handles[i]);
    }
  }
  if (on && !testing)
    m_handles.drawSteps(std::any_of(handles.begin(), handles.end(), offsetHandleTurns));
  ImGui::PopID();
  ImGui::PopID();
}

bool EditorUISystem::hurtboxEditActive(Engine &engine) const {
  return m_offsetHandle != OffsetHandle::None && offsetHandleOwner(m_offsetHandle) == OffsetHandleOwner::Hurtbox &&
         selectedEntity != -1 && !engine.editing().isTesting() &&
         engine.getComponentManager().has<Hurtboxes>(selectedEntity);
}

void EditorUISystem::renderOffsetGizmo(SystemManager &systemManager, ComponentManager &componentManager,
                                       OffsetHandle handle) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const OffsetHandleOwner owner = offsetHandleOwner(m_offsetHandle);
  const bool hurtbox = owner == OffsetHandleOwner::Hurtbox;
  const auto placeOf = [&](OffsetHandle each) {
    return hurtbox ? hurtboxHandleMatrix(systemManager, componentManager, each)
                   : offsetHandleMatrix(componentManager, selectedEntity, each);
  };
  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  if ((hurtbox || owner == OffsetHandleOwner::Hitbox) && !m_showHitboxes)
    drawHitboxes(systemManager, componentManager, selectedEntity); // what its ends make
  if (const std::optional<glm::mat4> arrow = placeOf(OffsetHandle::EmitterDirection);
      arrow && owner == OffsetHandleOwner::Emitter) { // a light draws its own (drawLightGizmo)
    const glm::vec3 from((*arrow)[3]);
    const glm::vec4 a = projection * view * glm::vec4(from, 1.0f);
    const glm::vec4 b = projection * view * glm::vec4(from + glm::vec3((*arrow)[1]) * kEmitterArrowLength, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      ImGui::GetBackgroundDrawList()->AddLine(fromClip(a), fromClip(b), IM_COL32(255, 170, 70, 240), 2.0f);
  }

  m_handles.begin(toolView(), view, projection);
  if (handle != OffsetHandle::None) {
    // A dot on each of its points; a direction's is at the end of its arrow
    const std::vector<OffsetHandle> handles = offsetHandlesOf(componentManager, selectedEntity, owner);
    std::vector<ComponentHandles::Point> points;
    int active = 0;
    for (size_t i = 0; i < handles.size(); ++i) {
      const std::optional<glm::mat4> place = placeOf(handles[i]);
      if (!place)
        return;
      const float arrow = !offsetHandleTurns(handles[i]) ? 0.0f
                          : owner == OffsetHandleOwner::Emitter
                              ? kEmitterArrowLength
                              : lightArrowLength(componentManager.get<Light>(selectedEntity));
      points.push_back({glm::vec3((*place)[3]) + glm::vec3((*place)[1]) * arrow, offsetHandleName(handles[i]),
                        offsetHandleTurns(handles[i])});
      if (handles[i] == handle)
        active = static_cast<int>(i);
    }
    // The capsule whose radius has a dot, and what its own radius is multiplied by in the world
    std::optional<ComponentHandles::Capsule> capsule;
    float scale = 1.0f;
    if (hurtbox) {
      if (const std::optional<PickedHurtbox> bone = pickedHurtbox(systemManager, componentManager)) {
        const HurtboxShape now = withSettings(bone->fitted, *bone->hurtboxes);
        capsule = {glm::vec3(bone->frame * glm::vec4(now.start, 1.0f)),
                   glm::vec3(bone->frame * glm::vec4(now.tip, 1.0f)),
                   now.radius * glm::length(glm::vec3(bone->frame[0]))};
      }
    } else if (owner == OffsetHandleOwner::Hitbox) {
      const Hitbox &hitbox = componentManager.get<Hitbox>(selectedEntity);
      const glm::mat4 model = TransformSystem::calculateModelMatrix(componentManager.get<Transform>(selectedEntity));
      scale = std::max(
          {glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))});
      if (scale > 1e-6f)
        capsule = {glm::vec3(model * glm::vec4(hitbox.start, 1.0f)), glm::vec3(model * glm::vec4(hitbox.tip, 1.0f)),
                   hitbox.radius * scale};
    }
    if (const int picked = m_handles.points(points, active, capsule); picked != active) {
      handle = handles[static_cast<size_t>(picked)];
      editOffset(handle);
    }
    if (const std::optional<float> radius = capsule ? m_handles.radius(*capsule) : std::nullopt) {
      if (hurtbox) {
        setHurtboxRadius(systemManager, componentManager, *radius);
      } else {
        Hitbox &hitbox = componentManager.get<Hitbox>(selectedEntity);
        hitbox.radius = std::max(*radius / scale, 0.001f);
        hitbox.hasPrevious = false;
      }
    }
    const std::optional<glm::mat4> place = placeOf(handle);
    if (!place)
      return;
    if (offsetHandleTurns(handle)) {
      if (const std::optional<glm::vec3> direction = m_handles.turn(*place))
        setOffsetHandle(componentManager, selectedEntity, handle, jointAxisHandle(glm::vec3((*place)[3]), *direction));
    } else if (const std::optional<glm::vec3> to = m_handles.move(*place)) {
      if (hurtbox)
        setHurtboxHandle(systemManager, componentManager, handle, *to);
      else
        setOffsetHandle(componentManager, selectedEntity, handle, glm::translate(glm::mat4(1.0f), *to));
    }
  }

  // A click on another bone's capsule picks that bone
  m_hurtboxHovered.clear();
  if (!hurtbox)
    return;
  std::vector<RagdollSystem::HurtCapsule> bones;
  systemManager.getSystem<RagdollSystem>().hurtCapsules(selectedEntity, bones, true);
  std::vector<ComponentHandles::Capsule> capsules;
  for (const RagdollSystem::HurtCapsule &bone : bones)
    capsules.push_back({bone.a, bone.b, bone.radius});
  if (const int under = m_handles.capsuleUnderCursor(capsules); under >= 0) {
    m_hurtboxHovered = bones[static_cast<size_t>(under)].bone;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      m_hurtboxBone = m_hurtboxHovered;
  }
}
