// The Hurtboxes section of the Properties panel (components/hurtboxes.h): how thick they are, each bone on or off, and
// a bone's capsule set by hand, by its numbers or by a handle on its ends ("Edit in viewport").

#include "editor/editorUISystem.h"

#include "components/hurtboxes.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "systems/physics/ragdollSystem.h"
#include <algorithm>
#include <cmath>

namespace {
const HurtboxShape *shapeNamed(const std::vector<HurtboxShape> &shapes, const std::string &bone) {
  const auto found =
      std::find_if(shapes.begin(), shapes.end(), [&](const HurtboxShape &shape) { return shape.name == bone; });
  return found != shapes.end() ? &*found : nullptr;
}

// The bone's entry as a capsule set by hand: when it was the fitted one, it starts as that is now
HurtboxBone &setByHand(Hurtboxes &hurtboxes, const HurtboxShape &fitted) {
  const HurtboxShape now = withSettings(fitted, hurtboxes);
  HurtboxBone &own = hurtboxes.edit(fitted.name);
  if (!own.custom) {
    own.custom = true;
    own.start = now.start;
    own.tip = now.tip;
    own.radius = now.radius / std::max(hurtboxes.scale, 0.01f); // the scale of all multiplies it
  }
  return own;
}

int depthOf(const std::vector<HurtboxShape> &shapes, size_t index) {
  int depth = 0;
  for (int parent = shapes[index].parent; parent >= 0 && depth < 64;
       parent = shapes[static_cast<size_t>(parent)].parent)
    ++depth;
  return depth;
}
} // namespace

void EditorUISystem::drawHurtboxes(Engine &engine, Entity entity, Hurtboxes &hurtboxes) {
  auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
  const std::vector<HurtboxShape> shapes = ragdolls.hurtboxShapesOf(entity);
  if (shapes.empty()) {
    ImGui::TextDisabled("No animated model here or below: nothing to fit them to");
    return;
  }
  ImGui::DragFloat("Thickness##hurtboxes", &hurtboxes.scale, 0.01f, 0.1f, 5.0f, "x %.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How thick all of them are, against their fit to the mesh");

  drawOffsetHandlePicker(engine, engine.getComponentManager(), OffsetHandleOwner::Hurtbox);

  // A tick per bone, indented by how far down the skeleton it is; clicking a name shows its capsule's numbers
  ImGui::BeginChild("##hurtboxBones",
                    ImVec2(0, std::min(200.0f, 26.0f * static_cast<float>(shapes.size())) * m_uiScale),
                    ImGuiChildFlags_Borders);
  for (size_t i = 0; i < shapes.size(); ++i) {
    const std::string &name = shapes[i].name;
    const HurtboxBone *own = hurtboxes.find(name);
    bool enabled = !own || own->enabled;
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::Checkbox("##on", &enabled))
      hurtboxes.edit(name).enabled = enabled;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Off: weapons pass through this bone (entity:setHurtboxEnabled in a script)");
    ImGui::SameLine(0.0f, (6.0f + 10.0f * static_cast<float>(depthOf(shapes, i))) * m_uiScale);
    const bool custom = own && own->custom;
    if (ImGui::Selectable((name + (custom ? " *" : "") + "##bone").c_str(), m_hurtboxBone == name))
      m_hurtboxBone = name;
    ImGui::PopID();
  }
  ImGui::EndChild();

  const HurtboxShape *fitted = shapeNamed(shapes, m_hurtboxBone);
  if (!fitted) {
    ImGui::TextDisabled("Select a bone to edit its capsule (or click it in the view, with Edit in viewport)");
    return;
  }
  ImGui::SeparatorText(fitted->name.c_str());
  const HurtboxShape now = withSettings(*fitted, hurtboxes);
  glm::vec3 start = now.start, tip = now.tip;
  float radius = now.radius / std::max(hurtboxes.scale, 0.01f);
  if (ImGui::DragFloat3("Start##hurtboxes", &start.x, 0.005f))
    setByHand(hurtboxes, *fitted).start = start;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("One end of the capsule, in the bone's own space (model units)");
  if (ImGui::DragFloat3("Tip##hurtboxes", &tip.x, 0.005f))
    setByHand(hurtboxes, *fitted).tip = tip;
  if (ImGui::DragFloat("Radius##hurtboxes", &radius, 0.002f, 0.001f, 100.0f, "%.3f"))
    setByHand(hurtboxes, *fitted).radius = std::max(radius, 0.001f);
  if (const HurtboxBone *own = hurtboxes.find(fitted->name); own && own->custom) {
    if (ImGui::Button("Back to the fit##hurtboxes"))
      hurtboxes.edit(fitted->name).custom = false;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Drops the capsule set by hand: the one fitted to the mesh again");
  } else {
    ImGui::TextDisabled(fitted->fitted ? "Fitted to the mesh" : "The ragdoll's capsule (too few vertices to fit)");
  }
  // The same on the other side, for a bone whose name has one
  if (const HurtboxTwin twin = hurtboxTwin(shapes, fitted->name); twin.index >= 0) {
    const auto copyFrom = [&](const std::string &bone) {
      const std::optional<HurtboxBone> other = ragdolls.mirroredHurtbox(entity, hurtboxes, bone);
      // One that is as every bone is by default needs no entry
      if (other && (!other->enabled || other->custom || hurtboxes.find(other->bone)))
        hurtboxes.edit(other->bone) = *other;
    };
    if (ImGui::Button(("Copy to " + shapes[static_cast<size_t>(twin.index)].name + "###mirrorBone").c_str()))
      copyFrom(fitted->name);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Gives the bone on the other side this capsule, mirrored, and the same on or off");
    if (ImGui::Button(twin.left ? "Copy the whole left side to the right###mirrorSide"
                                : "Copy the whole right side to the left###mirrorSide"))
      for (const HurtboxShape &shape : shapes)
        if (const HurtboxTwin pair = hurtboxTwin(shapes, shape.name); pair.index >= 0 && pair.left == twin.left)
          copyFrom(shape.name);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The same for every bone of this side that has a pair; a fitted one leaves its pair fitted");
  }
  ImGui::TextDisabled("All drawn by Settings > Debug views > Show hitboxes");
}

std::optional<EditorUISystem::PickedHurtbox> EditorUISystem::pickedHurtbox(SystemManager &systemManager,
                                                                           ComponentManager &componentManager) {
  Hurtboxes *hurtboxes = componentManager.tryGet<Hurtboxes>(selectedEntity);
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  const std::optional<glm::mat4> frame =
      hurtboxes ? ragdolls.hurtboxFrame(selectedEntity, m_hurtboxBone) : std::optional<glm::mat4>{};
  if (!frame)
    return std::nullopt;
  const std::vector<HurtboxShape> shapes = ragdolls.hurtboxShapesOf(selectedEntity);
  return PickedHurtbox{hurtboxes, *shapeNamed(shapes, m_hurtboxBone), *frame};
}

std::optional<glm::mat4> EditorUISystem::hurtboxHandleMatrix(SystemManager &systemManager,
                                                             ComponentManager &componentManager, OffsetHandle handle) {
  const std::optional<PickedHurtbox> picked = pickedHurtbox(systemManager, componentManager);
  if (!picked)
    return std::nullopt;
  const HurtboxShape now = withSettings(picked->fitted, *picked->hurtboxes);
  const glm::vec3 end = handle == OffsetHandle::HurtboxStart ? now.start
                        : handle == OffsetHandle::HurtboxTip ? now.tip
                                                             : (now.start + now.tip) * 0.5f;
  const glm::vec3 along = glm::length(now.tip - now.start) > 1e-5f ? now.tip - now.start : now.axis;
  return jointAxisHandle(glm::vec3(picked->frame * glm::vec4(end, 1.0f)),
                         glm::normalize(glm::mat3(picked->frame) * along));
}

void EditorUISystem::setHurtboxHandle(SystemManager &systemManager, ComponentManager &componentManager,
                                      OffsetHandle handle, const glm::vec3 &point) {
  const std::optional<PickedHurtbox> picked = pickedHurtbox(systemManager, componentManager);
  if (!picked)
    return;
  const glm::vec3 local(glm::inverse(picked->frame) * glm::vec4(point, 1.0f));
  if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z))
    return;
  HurtboxBone &own = setByHand(*picked->hurtboxes, picked->fitted);
  if (handle == OffsetHandle::HurtboxCenter) {
    const glm::vec3 moved = local - (own.start + own.tip) * 0.5f;
    own.start += moved;
    own.tip += moved;
  } else {
    (handle == OffsetHandle::HurtboxStart ? own.start : own.tip) = local;
  }
}

void EditorUISystem::setHurtboxRadius(SystemManager &systemManager, ComponentManager &componentManager, float radius) {
  const std::optional<PickedHurtbox> picked = pickedHurtbox(systemManager, componentManager);
  const float scale =
      picked ? glm::length(glm::vec3(picked->frame[0])) * std::max(picked->hurtboxes->scale, 0.01f) : 0.0f;
  if (scale > 0.0f && std::isfinite(radius / scale))
    setByHand(*picked->hurtboxes, picked->fitted).radius = std::max(radius / scale, 1e-4f);
}
