// The ragdoll editor: the Ragdoll section of the Properties panel (go limp, the bones and their numbers, saved to
// assets/ragdolls) and the Show ragdolls debug view. What a ragdoll is and does is in RagdollSystem; this only draws
// and edits the overrides, which are an asset file (not part of the scene's undo).

#include "systems/editorUISystem.h"

#include "components/model.h"
#include "components/transform.h"
#include "foundation/core/engine.h"
#include "systems/animationSystem.h"
#include "systems/cameraSystem.h"
#include "systems/ragdollSystem.h"
#include "systems/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>
#include <optional>

namespace {
// A value as the file keeps it: a float widened to double would be written as 0.10000000149011612
double rounded(float value) { return std::round(static_cast<double>(value) * 10000.0) / 10000.0; }

// The bone's override object, created when it is first edited
nlohmann::json &boneOverrides(nlohmann::json &overrides, const std::string &bone) {
  if (!overrides.contains("bones") || !overrides["bones"].is_object())
    overrides["bones"] = nlohmann::json::object();
  nlohmann::json &custom = overrides["bones"][bone];
  if (!custom.is_object())
    custom = nlohmann::json::object();
  return custom;
}

// The rotation of a matrix with its scale taken out, as a unit basis (what the bodies' frames are made of)
glm::mat3 unitBasis(const glm::mat4 &matrix) {
  glm::mat3 basis(matrix);
  for (int c = 0; c < 3; ++c)
    if (glm::length(basis[c]) > 1e-8f)
      basis[c] = glm::normalize(basis[c]);
  return basis;
}

int depthOf(const RagdollDescription &description, int index) {
  int depth = 0;
  for (int parent = description.bones[index].parent; parent >= 0 && depth < 64;
       parent = description.bones[parent].parent)
    ++depth;
  return depth;
}
} // namespace

// The Ragdoll section of the Properties panel, for an entity with a skinned humanoid model (its own or a child's)
void EditorUISystem::drawRagdollSection(Engine &engine, Entity entity) {
  auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
  const Entity model = ragdolls.animatedModelOf(entity);
  const Model *modelComponent = model >= 0 ? engine.getComponentManager().tryGet<Model>(model) : nullptr;
  if (!modelComponent)
    return;
  const uint32_t mesh = modelComponent->meshHandle;
  const std::shared_ptr<const RagdollDescription> description = ragdolls.descriptionOf(mesh);
  if (!description->valid())
    return;
  const bool dirty = m_ragdollDirty.count(mesh) > 0;
  const std::string title = dirty ? "Ragdoll*" : "Ragdoll";
  if (!ImGui::CollapsingHeader((title + "##ragdoll").c_str(), ImGuiTreeNodeFlags_DefaultOpen))
    return;

  // Going limp is play-only: the bodies are made in the physics world of a running game
  const bool playing = !engine.isFrozen();
  if (engine.isRagdoll(entity))
    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.4f, 1.0f), "Limp now");
  else
    ImGui::TextDisabled("Standing");
  ImGui::BeginDisabled(!playing);
  if (engine.isRagdoll(entity)) {
    if (ImGui::Button("Get up##ragdoll"))
      engine.setRagdoll(entity, false, RagdollOptions{glm::vec3(0.0f), std::nullopt, m_ragdollBlend});
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("0000").x + 40.0f * m_uiScale);
    ImGui::DragFloat("Blend back##ragdoll", &m_ragdollBlend, 0.02f, 0.0f, 10.0f, "%.2f s");
  } else if (ImGui::Button("Go limp##ragdoll")) {
    engine.setRagdoll(entity, true, RagdollOptions());
  }
  ImGui::EndDisabled();
  if (!playing && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Going limp works in Play: the bodies are made in the running game");
  else if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Makes the character a body of jointed capsules (Get up blends its pose back to the animation)");

  ImGui::Separator();
  // The overrides in effect are the asset's content until they are edited; every edit regenerates the description
  nlohmann::json overrides = ragdolls.overridesOf(mesh);
  auto changed = [&]() {
    ragdolls.setOverrides(mesh, overrides);
    m_ragdollDirty.insert(mesh);
  };
  bool feet = description->feet;
  if (ImGui::Checkbox("Feet##ragdoll", &feet)) {
    overrides["feet"] = feet;
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Whether the feet have capsules of their own (off: the shins end the legs)");
  float mass = description->mass;
  if (ImGui::DragFloat("Total mass##ragdoll", &mass, 0.5f, 1.0f, 1000.0f, "%.1f kg")) {
    overrides["mass"] = rounded(mass);
    changed();
  }

  // The bones, indented by how far down the chain they are; clicking one shows its numbers and highlights its capsule
  ImGui::Text("Bones");
  ImGui::BeginChild("##ragdollBones", ImVec2(0, std::min<float>(160.0f, 20.0f * m_uiScale * description->bones.size())),
                    ImGuiChildFlags_Borders);
  for (size_t i = 0; i < description->bones.size(); ++i) {
    const RagdollBoneDescription &bone = description->bones[i];
    ImGui::Indent(12.0f * m_uiScale * depthOf(*description, static_cast<int>(i)));
    if (ImGui::Selectable((bone.name + "##rb" + std::to_string(i)).c_str(), m_ragdollBone == bone.name))
      m_ragdollBone = bone.name;
    ImGui::Unindent(12.0f * m_uiScale * depthOf(*description, static_cast<int>(i)));
  }
  ImGui::EndChild();

  const auto selected = std::find_if(description->bones.begin(), description->bones.end(),
                                     [&](const RagdollBoneDescription &bone) { return bone.name == m_ragdollBone; });
  if (selected != description->bones.end()) {
    const RagdollBoneDescription &bone = *selected;
    ImGui::Text("%s", bone.name.c_str());
    // Each field writes its key of the bone's override object: the reader takes the same names
    auto edit = [&](const char *label, const char *key, float &value, float step, float lo, float hi) {
      if (ImGui::DragFloat(label, &value, step, lo, hi, "%.3f")) {
        nlohmann::json &custom = boneOverrides(overrides, bone.name);
        custom[key] = rounded(value);
        // The older `swing` key sets both cone angles and is read after them: written out as the two it stands for
        if (custom.contains("swing")) {
          const double swing = custom["swing"].get<double>();
          custom.erase("swing");
          for (const char *angle : {"swingNormal", "swingPlane"})
            if (!custom.contains(angle))
              custom[angle] = swing;
        }
        changed();
      }
    };
    float radius = bone.radius, length = bone.length, boneMass = bone.mass;
    edit("Radius##ragdoll", "radius", radius, 0.002f, 0.001f, 10.0f);
    edit("Length##ragdoll", "length", length, 0.002f, 0.001f, 10.0f);
    edit("Mass##ragdoll", "mass", boneMass, 0.05f, 0.01f, 1000.0f);
    if (bone.joint == RagdollBoneDescription::Joint::SwingTwist) {
      float swingNormal = bone.swingNormal, swingPlane = bone.swingPlane;
      edit("Swing normal##ragdoll", "swingNormal", swingNormal, 0.5f, 0.0f, 180.0f);
      edit("Swing plane##ragdoll", "swingPlane", swingPlane, 0.5f, 0.0f, 180.0f);
      float twist[2] = {bone.twistMin, bone.twistMax};
      if (ImGui::DragFloat2("Twist (min, max)##ragdoll", twist, 0.5f, -180.0f, 180.0f, "%.1f")) {
        boneOverrides(overrides, bone.name)["twist"] = {rounded(twist[0]), rounded(twist[1])};
        changed();
      }
    } else if (bone.joint == RagdollBoneDescription::Joint::Hinge) {
      float flex[2] = {bone.flexMin, bone.flexMax};
      if (ImGui::DragFloat2("Flex (min, max)##ragdoll", flex, 0.5f, -180.0f, 180.0f, "%.1f deg")) {
        boneOverrides(overrides, bone.name)["flex"] = {rounded(flex[0]), rounded(flex[1])};
        changed();
      }
    } else {
      ImGui::TextDisabled("The hips: no joint of its own");
    }
  }

  // Saved: what the file had plus what was changed here, in the format the reader takes
  ImGui::Separator();
  if (ImGui::Button("Save##ragdoll")) {
    // The overrides as edited: the file's own content (skipped bones, keys the panel does not show) with the values
    // changed here on top. Not rebuilt from the description, which would also write every bone's mass once the total
    // changes and lose what the description does not carry.
    std::string error;
    if (ragdolls.saveOverrides(mesh, overrides, &error)) {
      m_ragdollDirty.erase(mesh);
      m_ragdollError.clear();
    } else {
      m_ragdollError = error;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Revert##ragdoll")) {
    ragdolls.reloadOverrides(mesh);
    m_ragdollDirty.erase(mesh);
    m_ragdollError.clear();
  }
  if (!m_ragdollError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_ragdollError.c_str());
  else if (dirty)
    ImGui::TextDisabled("Not saved yet: Save writes %s", ragdolls.overridesPath(mesh).c_str());
}

// Each ragdoll's capsules over the scene (Debug views > Show ragdolls): the selected model's bones in its current pose
// (when it is not limp), the bodies of every limp one, and the selected bone brighter
void EditorUISystem::drawRagdolls(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  auto &transforms = systemManager.getSystem<TransformSystem>();
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    const glm::vec4 from = toClip * glm::vec4(a, 1.0f), to = toClip * glm::vec4(b, 1.0f);
    if (from.w > 0.01f && to.w > 0.01f)
      drawList->AddLine(fromClip(from), fromClip(to), color, thickness);
  };
  // A capsule as its axis, a ring at each end and four lines along it
  auto capsule = [&](const glm::vec3 &start, const glm::vec3 &tip, float radius, unsigned color, float thickness) {
    glm::vec3 axis = tip - start;
    const float length = glm::length(axis);
    axis = length > 1e-6f ? axis / length : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 u = glm::normalize(glm::cross(axis, helper)), v = glm::cross(axis, u);
    line(start, tip, color, thickness);
    constexpr int kSegments = 12;
    for (const glm::vec3 &end : {start, tip}) {
      glm::vec3 last = end + u * radius;
      for (int i = 1; i <= kSegments; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / kSegments;
        const glm::vec3 next = end + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        line(last, next, color, thickness);
        last = next;
      }
    }
    for (const glm::vec3 &side : {u, -u, v, -v})
      line(start + side * radius, tip + side * radius, color, thickness);
  };
  const unsigned bodyColor = IM_COL32(255, 120, 200, 200), boneColor = IM_COL32(190, 140, 255, 200);
  const unsigned selectedColor = IM_COL32(255, 230, 80, 255), jointColor = IM_COL32(255, 255, 255, 230);

  // Draws one ragdoll's bones: `frame` gives a bone's place and orientation in the world (the node's, or the body's)
  auto drawBones = [&](const RagdollDescription &description, const glm::mat4 &world,
                       const std::vector<glm::mat4> &frames, bool bodies) {
    const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);
    for (size_t i = 0; i < description.bones.size(); ++i) {
      const RagdollBoneDescription &bone = description.bones[i];
      if (i >= frames.size())
        break;
      const glm::mat4 &frame = frames[i]; // a body's frame, or the node's in model space (world applied below)
      const glm::vec3 origin = bodies ? glm::vec3(frame[3]) : glm::vec3(world * glm::vec4(glm::vec3(frame[3]), 1.0f));
      const glm::mat3 basis = bodies ? unitBasis(frame) : unitBasis(world) * unitBasis(frame);
      const glm::vec3 tip = origin + basis * bone.direction * (bone.length * scale);
      const bool selected = bone.name == m_ragdollBone;
      const unsigned color = selected ? selectedColor : (bodies ? bodyColor : boneColor);
      capsule(origin, tip, std::max(bone.radius * scale, 0.001f), color, selected ? 2.5f : 1.0f);
      if (bone.parent >= 0) { // a marker at the joint the bone hangs from
        const glm::vec3 joint = glm::vec3(frames[bone.parent][3]);
        const glm::vec3 at = bodies ? joint : glm::vec3(world * glm::vec4(joint, 1.0f));
        const glm::vec4 clip = toClip * glm::vec4(at, 1.0f);
        if (clip.w > 0.01f)
          drawList->AddCircleFilled(fromClip(clip), 3.0f, jointColor);
      }
    }
  };

  // Limp models: their bodies, where the physics has them
  for (Entity limp : ragdolls.limpModels()) {
    const Model *model = componentManager.tryGet<Model>(limp);
    const Transform *transform = componentManager.tryGet<Transform>(limp);
    if (!model || !transform)
      continue;
    // The description its bodies were made from, not the mesh's current one: edits made while it lies there (feet,
    // lengths) would otherwise shift the bones against the bodies
    const RagdollDescription *description = ragdolls.description(limp);
    std::vector<glm::mat4> frames;
    if (description && description->valid() && ragdolls.bodyFrames(limp, frames))
      drawBones(*description, transforms.calculateModelMatrix(*transform), frames, true);
  }

  // The selected model, when it stands: its bones in the pose it has now
  const Entity model = selectedEntity != -1 ? ragdolls.animatedModelOf(selectedEntity) : -1;
  const Model *modelComponent = model >= 0 ? componentManager.tryGet<Model>(model) : nullptr;
  const Transform *transform = model >= 0 ? componentManager.tryGet<Transform>(model) : nullptr;
  if (!modelComponent || !transform || ragdolls.isRagdoll(model))
    return;
  const auto description = ragdolls.descriptionOf(modelComponent->meshHandle);
  std::vector<glm::mat4> nodes;
  if (!description->valid() || !systemManager.getSystem<AnimationSystem>().currentGlobals(model, nodes))
    return;
  // Each bone's node in the model space as a frame of its own (the joint's place), in the world below
  std::vector<glm::mat4> frames;
  for (const RagdollBoneDescription &bone : description->bones)
    frames.push_back(nodes[bone.node]);
  drawBones(*description, transforms.calculateModelMatrix(*transform), frames, false);
}
