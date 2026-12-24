// "Edit in viewport" of the Light, Particle Emitter, Hitbox and Hurtboxes sections: while it is on, the selected
// entity's gizmo is replaced by a handle on one of the component's own points or directions (editor/offsetHandles.h).
// Each drag is one undo step (the gizmo's click opens it, see beginEditTracking).

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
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

namespace {
// The blade in the world, as thick as its sweep is
std::optional<ComponentHandles::Capsule> hitboxCapsule(ComponentManager &components, Entity entity) {
  const Hitbox *hitbox = components.tryGet<Hitbox>(entity);
  const Transform *transform = components.tryGet<Transform>(entity);
  if (!hitbox || !transform)
    return std::nullopt;
  const glm::mat4 model = TransformSystem::calculateModelMatrix(*transform);
  const float scale =
      std::max({glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))});
  return ComponentHandles::Capsule{glm::vec3(model * glm::vec4(hitbox->start, 1.0f)),
                                   glm::vec3(model * glm::vec4(hitbox->tip, 1.0f)), hitbox->radius * scale};
}
} // namespace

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
    // The lengths with a dot of their own: a capsule's radius (in the world `scale` times the component's), a light's
    // range and a spot's angles
    std::vector<ComponentHandles::Slider> sliders;
    float scale = 1.0f;
    if (hurtbox) {
      if (const std::optional<PickedHurtbox> bone = pickedHurtbox(systemManager, componentManager)) {
        const HurtboxShape now = withSettings(bone->fitted, *bone->hurtboxes);
        sliders = {m_handles.thickness({glm::vec3(bone->frame * glm::vec4(now.start, 1.0f)),
                                        glm::vec3(bone->frame * glm::vec4(now.tip, 1.0f)),
                                        now.radius * glm::length(glm::vec3(bone->frame[0]))})};
      }
    } else if (const std::optional<ComponentHandles::Capsule> blade = hitboxCapsule(componentManager, selectedEntity);
               blade && owner == OffsetHandleOwner::Hitbox) {
      scale = blade->radius / componentManager.get<Hitbox>(selectedEntity).radius;
      if (std::isfinite(scale) && scale > 1e-6f)
        sliders = {m_handles.thickness(*blade)};
    } else if (owner == OffsetHandleOwner::Light) {
      sliders = lightSliders(componentManager);
    }
    if (const int picked = m_handles.points(points, active, sliders); picked != active) {
      handle = handles[static_cast<size_t>(picked)];
      editOffset(handle);
    }
    if (const std::optional<ComponentHandles::Slid> slid = m_handles.slide(sliders)) {
      if (hurtbox) {
        setHurtboxRadius(systemManager, componentManager, slid->value);
      } else if (owner == OffsetHandleOwner::Hitbox) {
        Hitbox &hitbox = componentManager.get<Hitbox>(selectedEntity);
        hitbox.radius = std::max(slid->value / scale, 0.001f);
        hitbox.hasPrevious = false;
      } else {
        setLightSlider(componentManager, *slid);
      }
    }
    // Dragged by the body, it is the whole of it that goes, whichever point is picked
    const OffsetHandle whole = owner == OffsetHandleOwner::Light     ? OffsetHandle::LightOffset
                               : owner == OffsetHandleOwner::Emitter ? OffsetHandle::EmitterOffset
                               : hurtbox                             ? OffsetHandle::HurtboxCenter
                                                                     : OffsetHandle::HitboxCenter;
    if (const std::optional<glm::mat4> body = m_handles.grabbing() ? placeOf(whole) : std::nullopt)
      if (const std::optional<glm::vec3> to = m_handles.grabbed(glm::vec3((*body)[3]))) {
        if (hurtbox)
          setHurtboxHandle(systemManager, componentManager, whole, *to);
        else
          setOffsetHandle(componentManager, selectedEntity, whole, glm::translate(glm::mat4(1.0f), *to));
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

  // A press on a capsule grabs it by the body, and picks its bone
  m_hurtboxHovered.clear();
  m_hitboxHovered = false;
  std::vector<RagdollSystem::HurtCapsule> bones;
  std::vector<ComponentHandles::Capsule> capsules;
  if (hurtbox) {
    systemManager.getSystem<RagdollSystem>().hurtCapsules(selectedEntity, bones, true);
    for (const RagdollSystem::HurtCapsule &bone : bones)
      capsules.push_back({bone.a, bone.b, bone.radius});
  } else if (owner == OffsetHandleOwner::Hitbox) {
    if (const std::optional<ComponentHandles::Capsule> blade = hitboxCapsule(componentManager, selectedEntity))
      capsules.push_back(*blade);
  }
  const int under = m_handles.capsuleUnderCursor(capsules);
  if (under < 0)
    return;
  m_hitboxHovered = !hurtbox;
  if (hurtbox)
    m_hurtboxHovered = bones[static_cast<size_t>(under)].bone;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (hurtbox)
      m_hurtboxBone = m_hurtboxHovered;
    m_handles.grab(m_handles.hitPoint());
  }
}

std::vector<ComponentHandles::Slider> EditorUISystem::lightSliders(ComponentManager &componentManager) const {
  const Light &light = componentManager.get<Light>(selectedEntity);
  const Transform *transform = componentManager.tryGet<Transform>(selectedEntity);
  if (light.type == LightType::Directional)
    return {};
  const glm::vec3 at = lightWorldPosition(light, transform);
  if (light.type == LightType::Point)
    return {{at, m_handles.across(at, glm::vec3(0.0f)), light.range, "Range"}};
  glm::vec3 direction = lightWorldDirection(light, transform);
  if (!(glm::length(direction) > 1e-6f))
    return {};
  direction = glm::normalize(direction);
  // The angles where the arrow ends, on either side of it
  const float ahead = lightArrowLength(light);
  const glm::vec3 middle = at + direction * ahead, side = m_handles.across(middle, direction);
  const auto rim = [ahead](float cosine) { return ahead * std::tan(std::acos(glm::clamp(cosine, 0.02f, 1.0f))); };
  return {{at, direction, light.range, "Range"},
          {middle, side, rim(light.outerCutOff), "Outer angle", false},
          {middle, -side, rim(light.cutOff), "Inner angle", false}};
}

void EditorUISystem::setLightSlider(ComponentManager &componentManager, const ComponentHandles::Slid &slid) {
  Light &light = componentManager.get<Light>(selectedEntity);
  if (slid.index == 0) {
    light.range = std::max(slid.value, 0.01f);
    return;
  }
  // The inner one never goes past the outer: the other gives way
  float degrees = glm::degrees(std::atan2(slid.value, lightArrowLength(light)));
  if (m_gizmo.snapping())
    degrees = std::round(degrees / m_handles.angle()) * m_handles.angle();
  const float cosine = std::cos(glm::radians(glm::clamp(degrees, 0.5f, 88.0f)));
  if (slid.index == 1) {
    light.outerCutOff = cosine;
    light.cutOff = std::max(light.cutOff, cosine);
  } else {
    light.cutOff = cosine;
    light.outerCutOff = std::min(light.outerCutOff, cosine);
  }
}
