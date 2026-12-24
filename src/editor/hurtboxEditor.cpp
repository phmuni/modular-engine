// The Hurtboxes section of the Properties panel (components/hurtboxes.h): how thick they are, each bone on or off, and
// a bone's capsule set by hand, by its numbers or by a handle on its ends ("Edit in viewport").

#include "editor/editorUISystem.h"

#include "components/hurtboxes.h"
#include "engine/engine.h"
#include "systems/physics/ragdollSystem.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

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
    ImGui::TextDisabled("Select a bone to edit its capsule");
    return;
  }
  ImGui::SeparatorText(fitted->name.c_str());
  drawOffsetHandlePicker(engine, engine.getComponentManager(), OffsetHandleOwner::Hurtbox);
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
  ImGui::TextDisabled("All drawn by Settings > Debug views > Show hitboxes");
}

std::optional<glm::mat4> EditorUISystem::hurtboxHandleMatrix(SystemManager &systemManager,
                                                             ComponentManager &componentManager, OffsetHandle handle) {
  const Hurtboxes *hurtboxes = componentManager.tryGet<Hurtboxes>(selectedEntity);
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  const std::optional<glm::mat4> frame =
      hurtboxes ? ragdolls.hurtboxFrame(selectedEntity, m_hurtboxBone) : std::optional<glm::mat4>{};
  if (!frame)
    return std::nullopt;
  const std::vector<HurtboxShape> shapes = ragdolls.hurtboxShapesOf(selectedEntity);
  const HurtboxShape now = withSettings(*shapeNamed(shapes, m_hurtboxBone), *hurtboxes);
  const glm::vec3 &end = handle == OffsetHandle::HurtboxStart ? now.start : now.tip;
  return glm::translate(glm::mat4(1.0f), glm::vec3(*frame * glm::vec4(end, 1.0f)));
}

void EditorUISystem::setHurtboxHandle(SystemManager &systemManager, ComponentManager &componentManager,
                                      OffsetHandle handle, const glm::vec3 &point) {
  Hurtboxes *hurtboxes = componentManager.tryGet<Hurtboxes>(selectedEntity);
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  const std::optional<glm::mat4> frame =
      hurtboxes ? ragdolls.hurtboxFrame(selectedEntity, m_hurtboxBone) : std::optional<glm::mat4>{};
  if (!frame)
    return;
  const glm::vec3 local(glm::inverse(*frame) * glm::vec4(point, 1.0f));
  if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z))
    return;
  const std::vector<HurtboxShape> shapes = ragdolls.hurtboxShapesOf(selectedEntity);
  HurtboxBone &own = setByHand(*hurtboxes, *shapeNamed(shapes, m_hurtboxBone));
  (handle == OffsetHandle::HurtboxStart ? own.start : own.tip) = local;
}
