// The ragdoll editor: the Ragdoll section of the Properties panel (go limp, the bones and their numbers, saved to
// assets/ragdolls) and the Show ragdolls debug view. What a ragdoll is and does is in RagdollSystem; this only draws
// and edits the overrides, which are an asset file (not part of the scene's undo).

#include "systems/editorUISystem.h"

#include "components/model.h"
#include "components/parent.h"
#include "components/ragdoll.h"
#include "components/transform.h"
#include "foundation/core/engine.h"
#include "systems/animationSystem.h"
#include "systems/cameraSystem.h"
#include "systems/ragdollSystem.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/transformSystem.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <any>
#include <cmath>
#include <cstdio>
#include <filesystem>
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
// The ragdoll file's key in the editor's dirty set: its model's mesh and the file in use ("" the model's own)
std::string ragdollKey(uint32_t mesh, const std::string &asset) { return std::to_string(mesh) + "|" + asset; }

// The entity that holds the character's ragdoll settings, the model itself or the nearest parent (as RagdollSystem reads them)
Entity settingsOwner(ComponentManager &components, Entity model) {
  Entity entity = model;
  for (int hops = 0; entity >= 0 && hops < 64; ++hops) {
    if (components.has<RagdollSettings>(entity))
      return entity;
    const Parent *parent = components.tryGet<Parent>(entity);
    entity = parent ? parent->entity : -1;
  }
  return -1;
}

// An asset step of the ragdoll file, with the overrides before the edit
AssetHistory::Step ragdollStep(uint32_t mesh, const std::string &asset, const nlohmann::json &before, bool dirty) {
  AssetHistory::Step step;
  step.kind = "ragdoll";
  step.mesh = mesh;
  step.asset = asset;
  step.before = before;
  step.dirtyBefore = dirty;
  return step;
}
} // namespace

// Ctrl+Z / Ctrl+Y and the Undo / Redo buttons: the newest of the asset edits and the scene's edits goes first
// An asset drag (or click) ends when no widget is held and no gizmo is dragged: that is its one undo step. Done once a
// frame, after every panel and gizmo, so it closes even when the panel that opened it is no longer drawn (another
// selection, the window closed), with the state of the asset the step is about. A new edit, like a new scene edit, is
// then the newest thing in the history: what was undone in the scene can no longer be redone.
void EditorUISystem::commitAssetEdit(Engine &engine) {
  if (!m_assetHistory.editing() || ImGui::IsAnyItemActive() || ImGuizmo::IsUsing())
    return;
  const AssetHistory::Step &step = m_assetHistory.pending();
  bool pushed = false;
  if (step.kind == "ragdoll") {
    auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
    pushed = m_assetHistory.commitEdit(ragdolls.overridesOf(step.mesh, step.asset),
                                       m_ragdollDirty.count(ragdollKey(step.mesh, step.asset)) > 0, true,
                                       engine.undoSequence());
  } else if (step.kind == "material") {
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    pushed = m_assetHistory.commitEdit(resources.materialFileJson(step.asset), m_materialDirty.count(step.asset) > 0,
                                       true, engine.undoSequence());
  } else if (step.kind == "animator" && m_animator.isOpen()) {
    pushed = m_assetHistory.commitEdit(m_animator.document(), m_animator.dirty(), true, engine.undoSequence());
  } else if (step.kind == "shadergraph" && m_shaderGraph.isOpen() && m_shaderGraph.asset == step.asset) {
    pushed = m_assetHistory.commitEdit(m_shaderGraph.json(), m_shaderGraph.dirty(), true, engine.undoSequence());
  } else {
    m_assetHistory.cancelEdit();
  }
  if (pushed)
    engine.clearRedo();
}

void EditorUISystem::undoOrRedo(Engine &engine, bool redo) {
  if (engine.isTesting())
    return; // like the scene's undo: the snapshot taken at Play brings the scene back on Stop
  m_assetHistory.sync(engine.undoSequence());
  const AssetHistory::Apply apply = [this, &engine](const AssetHistory::Step &step, bool undo) {
    applyAssetStep(engine, step, undo);
  };
  if (redo) {
    if (m_assetHistory.nextRedo(engine.newestRedoSequence()) == AssetHistory::Next::Asset)
      m_assetHistory.redo(apply);
    else
      engine.redo();
  } else if (m_assetHistory.nextUndo(engine.newestUndoSequence()) == AssetHistory::Next::Asset) {
    m_assetHistory.undo(apply);
  } else {
    engine.undo();
  }
}

// Puts an asset step's state back in memory (the files are not touched: Save writes them)
void EditorUISystem::applyAssetStep(Engine &engine, const AssetHistory::Step &step, bool undo) {
  const bool dirty = undo ? step.dirtyBefore : step.dirtyAfter;
  if (step.kind == "shadergraph") {
    // The Shader Graph window's graph, as it was (it compiles and runs again on the window's next draw)
    if (m_shaderGraph.isOpen() && m_shaderGraph.asset == step.asset) {
      std::string error;
      shaderGraphFromJson(std::any_cast<std::string>(undo ? step.before : step.after), m_shaderGraph.graph, error);
      if (!m_shaderGraph.graph.find(m_shaderGraph.selected))
        m_shaderGraph.selected = 0;
      m_shaderGraph.dragPort = -1;
      m_shaderGraph.movingNode = false;
    }
    return;
  }
  if (step.kind == "animator") {
    // The Animator window's document: the whole file as it was (the running machines follow in syncAnimatorGraph)
    m_animator.restore(std::any_cast<nlohmann::ordered_json>(undo ? step.before : step.after));
    m_animatorView.event = -1; // its index may name another event in the restored list
    m_animatorView.eventDrag = AnimatorView::EventDrag::None;
    return;
  }
  if (step.kind == "material") {
    // A material file's shared material, as it was in memory; every part using the file follows
    engine.getSystemManager().getSystem<ResourceSystem>().setMaterialFileJson(
        step.asset, std::any_cast<nlohmann::json>(undo ? step.before : step.after));
    engine.getSystemManager().getSystem<RenderSystem>().markBatchesDirty();
    if (dirty)
      m_materialDirty.insert(step.asset);
    else
      m_materialDirty.erase(step.asset);
    return;
  }
  if (step.kind == "ragdoll") {
    const nlohmann::json state = std::any_cast<nlohmann::json>(undo ? step.before : step.after);
    engine.getSystemManager().getSystem<RagdollSystem>().setOverrides(step.mesh, state, step.asset);
    const std::string key = ragdollKey(step.mesh, step.asset);
    if (dirty)
      m_ragdollDirty.insert(key);
    else
      m_ragdollDirty.erase(key);
  }
}

// The Ragdoll section of the Properties panel, for an entity with a skinned humanoid model (its own or a child's). In
// order: the character's ragdoll settings (components/ragdoll.h), Go limp / Get up, then the bones of the file the
// character uses, which every entity naming that file shares.
void EditorUISystem::drawRagdollSection(Engine &engine, Entity entity) {
  auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
  auto &components = engine.getComponentManager();
  const Entity model = ragdolls.animatedModelOf(entity);
  const Model *modelComponent = model >= 0 ? components.tryGet<Model>(model) : nullptr;
  if (!modelComponent)
    return;
  const uint32_t mesh = modelComponent->meshHandle;
  const Entity owner = settingsOwner(components, model);
  RagdollSettings *settings = owner >= 0 ? &components.get<RagdollSettings>(owner) : nullptr;
  const std::string asset = settings ? settings->asset : std::string();
  const std::string key = ragdollKey(mesh, asset);
  const std::shared_ptr<const RagdollDescription> description = ragdolls.descriptionOf(mesh, asset);
  if (!description->valid())
    return;
  const bool dirty = m_ragdollDirty.count(key) > 0;
  const std::string title = dirty ? "Ragdoll*" : "Ragdoll";
  if (!ImGui::CollapsingHeader((title + "##ragdoll").c_str(), ImGuiTreeNodeFlags_DefaultOpen))
    return;

  // The component's fields are scene edits: a click or a drag is one undo step (the checkpoint opens on the press)
  auto sceneEdit = [&engine]() {
    if (ImGui::IsItemActivated() && !engine.hasOpenCheckpoint())
      engine.beginCheckpoint();
    if (ImGui::IsItemDeactivated() && engine.hasOpenCheckpoint())
      engine.endCheckpoint();
  };
  // One ragdoll per character. Its settings show with their defaults whether or not the entity stores them: the
  // first change stores them (the RagdollSettings component, in the same undo step), Reset drops them again.
  ImGui::SeparatorText("This character");
  RagdollSettings shown = settings ? *settings : RagdollSettings();
  const Entity target = settings ? owner : entity;
  auto store = [&]() {
    if (settings)
      *settings = shown;
    else
      engine.setRagdollSettings(target, shown);
  };
  char assetText[256] = {};
  std::snprintf(assetText, sizeof assetText, "%s", shown.asset.c_str());
  const std::string ownFile =
      "ragdolls/" + std::filesystem::path(ragdolls.overridesPath(mesh)).filename().string() + " (the model's)";
  if (ImGui::InputTextWithHint("File##ragdollSettings", ownFile.c_str(), assetText, sizeof assetText)) {
    shown.asset = assetText;
    store();
  }
  sceneEdit();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The ragdoll file this character uses, under assets/ (e.g. ragdolls/boss.json), so characters\n"
                      "sharing a model can differ; empty: the model's own");
  if (ImGui::DragFloat("Mass scale##ragdollSettings", &shown.massScale, 0.01f, 0.01f, 100.0f, "%.2f"))
    store();
  sceneEdit();
  if (ImGui::Checkbox("Start limp##ragdollSettings", &shown.startLimp))
    store();
  sceneEdit();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Goes limp as soon as the game runs (a corpse placed in the level); not while editing");
  if (ImGui::DragFloat("Get-up blend##ragdollSettings", &shown.blendBack, 0.02f, 0.0f, 10.0f, "%.2f s"))
    store();
  sceneEdit();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Seconds to blend from the fallen pose back to the animation when it gets up\n"
                      "(entity:ragdoll(false) without options, and Get up below)");
  if (ImGui::Checkbox("Hurtboxes##ragdollSettings", &shown.hurtboxes))
    store();
  sceneEdit();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Weapons hit the ragdoll's capsules on the bones, as the animation poses them, instead of\n"
                      "the character's capsule, and the hit says which bone (hit.bone): damage by body part");
  if (settings) {
    if (ImGui::SmallButton("Reset##ragdollSettings")) {
      engine.beginCheckpoint();
      engine.removeRagdollSettings(owner);
      engine.endCheckpoint();
      return;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Back to the defaults (the model's file, mass x1, standing, 0.5 s)");
  }

  // Go limp / Get up: play only, the bodies are made in the physics world of a running game. Get up blends back with
  // the character's get-up blend above.
  const bool playing = !engine.isFrozen();
  const bool limp = engine.isRagdoll(entity);
  ImGui::BeginDisabled(!playing);
  if (limp) {
    if (ImGui::Button("Get up##ragdoll"))
      engine.setRagdoll(entity, false, RagdollOptions{glm::vec3(0.0f), std::nullopt, shown.blendBack});
  } else if (ImGui::Button("Go limp##ragdoll")) {
    engine.setRagdoll(entity, true, RagdollOptions());
  }
  ImGui::EndDisabled();
  if (!playing && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Works in Play: the bodies are made in the running game (Stop puts everything back)");
  else if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("The same as entity:ragdoll(true / false) in a script");
  ImGui::SameLine();
  if (limp)
    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.4f, 1.0f), "limp");
  else
    ImGui::TextDisabled("standing");

  // The bones: the file's overrides, shared by every entity that uses this file. Each edit is an asset step (Ctrl+Z),
  // a drag one step; the file is only written by Save
  const std::string fileLabel = asset.empty()
                                    ? "assets/ragdolls/" + std::filesystem::path(ragdolls.overridesPath(mesh)).filename().string()
                                    : "assets/" + asset;
  ImGui::SeparatorText("Bones (shared)");
  ImGui::TextDisabled("%s", fileLabel.c_str());
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Every character using this file has these bones: editing them here changes all of them");
  nlohmann::json overrides = ragdolls.overridesOf(mesh, asset);
  // The overrides as the frame starts: what a drag's step goes back to
  const nlohmann::json overridesAtStart = overrides;
  const bool dirtyAtStart = dirty;
  // The overrides in effect are the file's content until they are edited; every edit regenerates the description
  auto changed = [&]() {
    if (!m_assetHistory.editing())
      m_assetHistory.beginEdit(ragdollStep(mesh, asset, overridesAtStart, dirtyAtStart));
    ragdolls.setOverrides(mesh, overrides, asset);
    m_ragdollDirty.insert(key);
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
  // Every hurtbox thicker or thinner; a bone's own Hurt scale multiplies this one
  float hurtScaleAll = overrides.contains("hurtScale") && overrides["hurtScale"].is_number()
                           ? overrides["hurtScale"].get<float>()
                           : 1.0f;
  if (ImGui::DragFloat("Hurt scale (all)##ragdoll", &hurtScaleAll, 0.01f, 0.1f, 5.0f, "%.2f")) {
    overrides["hurtScale"] = rounded(hurtScaleAll);
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How thick every hurtbox is, against its fit to the mesh (a bone's Hurt scale multiplies it)");

  // The bones, indented by how far down the chain they are; clicking one shows its numbers and highlights its capsule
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
    auto edit = [&](const char *label, const char *fieldKey, float &value, float step, float lo, float hi) {
      if (ImGui::DragFloat(label, &value, step, lo, hi, "%.3f")) {
        nlohmann::json &custom = boneOverrides(overrides, bone.name);
        custom[fieldKey] = rounded(value);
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
    // The hurtbox: fitted to the mesh around the bone (or the ragdoll capsule); the scale thickens it from there
    float hurtScale = 1.0f;
    if (const auto bones = overrides.find("bones"); bones != overrides.end() && bones->is_object())
      if (const auto own = bones->find(bone.name); own != bones->end() && own->is_object())
        if (const auto value = own->find("hurtScale"); value != own->end() && value->is_number())
          hurtScale = value->get<float>();
    edit("Hurt scale (bone)##ragdoll", "hurtScale", hurtScale, 0.01f, 0.1f, 5.0f);
    ImGui::TextDisabled("Hurtbox: radius %.3f (scale %.2f in all), %s", bone.hurtRadius, bone.hurtScale,
                        bone.hurtFitted ? "fitted to the mesh" : "the ragdoll capsule (too few vertices)");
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
    if (ragdolls.saveOverrides(mesh, overrides, &error, asset)) {
      m_ragdollDirty.erase(key);
      m_ragdollError.clear();
    } else {
      m_ragdollError = error;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Revert##ragdoll")) {
    ragdolls.reloadOverrides(mesh, asset);
    m_ragdollDirty.erase(key);
    m_ragdollError.clear();
  }
  if (!m_ragdollError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_ragdollError.c_str());
  else if (dirty)
    ImGui::TextDisabled("Not saved yet: Save writes %s", ragdolls.overridesPath(mesh, asset).c_str());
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
