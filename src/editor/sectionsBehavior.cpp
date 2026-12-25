// The Properties panel's fields for scripts, tags, the camera rig, animation and the components a game registers.

#include "editor/componentSections.h"
#include "editor/editorUISystem.h"

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/behavior.h"
#include "components/cameraRig.h"
#include "components/model.h"
#include "components/script.h"
#include "components/tags.h"
#include "editor/assetBrowser.h"
#include "editor/sharedClips.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentRegistry.h"
#include "rendering/resources/mesh.h"
#include "scripting/scriptSystem.h"
#include "systems/ai/behaviorSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_stdlib.h>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {
// A vec3 or vec4 named "color" or "colour" (any case, as part of a name too: "glowColor") gets a color picker
bool isColorName(const std::string &name) {
  std::string lower = name;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  return lower.find("color") != std::string::npos || lower.find("colour") != std::string::npos;
}

bool editString(const char *label, std::string &text) {
  char buffer[256];
  std::strncpy(buffer, text.c_str(), sizeof(buffer) - 1);
  buffer[sizeof(buffer) - 1] = '\0';
  if (!ImGui::InputText(label, buffer, sizeof(buffer)))
    return false;
  text = buffer;
  return true;
}

// `values` points at 2, 3 or 4 floats; true when edited
bool editFloats(const std::string &name, float *values, int count) {
  if (count >= 3 && isColorName(name))
    return count == 3 ? ImGui::ColorEdit3(name.c_str(), values) : ImGui::ColorEdit4(name.c_str(), values);
  return ImGui::DragScalarN(name.c_str(), ImGuiDataType_Float, values, count, 0.05f);
}

bool editScriptValue(const std::string &name, ScriptValue &value) {
  if (auto *flag = std::get_if<bool>(&value))
    return ImGui::Checkbox(name.c_str(), flag);
  if (auto *number = std::get_if<float>(&value))
    return ImGui::DragFloat(name.c_str(), number, 0.05f);
  if (auto *text = std::get_if<std::string>(&value))
    return editString(name.c_str(), *text);
  return editFloats(name, &std::get<glm::vec3>(value).x, 3);
}

// The script's `properties`: each with the script's value until this entity overrides it
void drawScriptProperties(Script &script, const std::vector<ScriptProperty> &declared) {
  if (declared.empty())
    return;
  ImGui::Separator();
  ImGui::TextDisabled("Properties");
  for (const ScriptProperty &property : declared) {
    ImGui::PushID(property.name.c_str());
    auto own = script.properties.find(property.name);
    // An override of another kind than the script now declares is ignored (and replaced by the next edit)
    const bool overridden = own != script.properties.end() && own->second.index() == property.value.index();
    ScriptValue value = overridden ? own->second : property.value;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    if (editScriptValue(property.name, value)) {
      if (value == property.value)
        script.properties.erase(property.name); // back at the script's value: nothing to keep
      else
        script.properties[property.name] = value;
    }
    if (overridden) {
      ImGui::SameLine();
      if (ImGui::SmallButton("reset"))
        script.properties.erase(property.name);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Back to the script's value");
    }
    ImGui::PopID();
  }
}
} // namespace

void ComponentSections::draw(Tags &component) {
  auto &tags = component.tags;
  int removeIndex = -1;
  for (int i = 0; i < static_cast<int>(tags.size()); ++i) {
    ImGui::PushID(i);
    if (ImGui::SmallButton("x"))
      removeIndex = i;
    ImGui::SameLine();
    ImGui::TextUnformatted(tags[i].c_str());
    ImGui::PopID();
  }
  if (removeIndex >= 0)
    tags.erase(tags.begin() + removeIndex);
  static char newTag[64] = "";
  ImGui::SetNextItemWidth(140.0f);
  const bool enter = ImGui::InputText("##newTag", newTag, sizeof(newTag), ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if ((ImGui::Button("Add tag##tags") || enter) && newTag[0] != '\0') {
    if (std::find(tags.begin(), tags.end(), std::string(newTag)) == tags.end())
      tags.push_back(newTag);
    newTag[0] = '\0';
  }
}

void ComponentSections::draw(CameraRig &rig, bool freeCamera) {
  editString("Target (name)##rig", rig.target);
  ImGui::DragFloat3("Offset##rig", &rig.offset.x, 0.05f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("x: to the target's right, y: up, z: behind it");
  ImGui::DragFloat("Look ahead##rig", &rig.lookAhead, 0.05f, -20.0f, 20.0f, "%.2f");
  ImGui::DragFloat("Position smoothing##rig", &rig.positionSmoothing, 0.01f, 0.0f, 5.0f, "%.2f s");
  ImGui::DragFloat("Rotation smoothing##rig", &rig.rotationSmoothing, 0.01f, 0.0f, 5.0f, "%.2f s");
  ImGui::Checkbox("Turns with the target##rig", &rig.followRotation);
  ImGui::Checkbox("Avoid walls##rig", &rig.avoidWalls);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Comes closer when a wall is between it and the target");
  ImGui::Checkbox("Orbit (mouse, right stick)##rig", &rig.orbit);
  if (rig.orbit) {
    ImGui::DragFloat("Mouse sensitivity##rig", &rig.orbitSensitivity, 0.005f, 0.01f, 2.0f, "%.3f");
    ImGui::DragFloat("Stick speed##rig", &rig.orbitSpeed, 1.0f, 10.0f, 720.0f, "%.0f deg/s");
  }
  if (ImGui::TreeNode("Lock-on##rig")) {
    editString("Tag##rigLock", rig.lockTag);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("camera.lockOn() picks among the entities with this tag");
    ImGui::DragFloat("Range##rigLock", &rig.lockRange, 0.1f, 0.0f, 200.0f, "%.1f");
    ImGui::DragFloat("Break range##rigLock", &rig.lockBreakRange, 0.1f, 0.0f, 200.0f, "%.1f");
    ImGui::DragFloat("Height##rigLock", &rig.lockHeight, 0.05f, -5.0f, 5.0f, "%.2f");
    ImGui::DragFloat("Lost sight after##rigLock", &rig.lockLostSight, 0.05f, 0.0f, 30.0f, "%.2f s");
    ImGui::TreePop();
  }
  if (!rig.target.empty() && rig.targetEntity == -1)
    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "No entity named \"%s\"", rig.target.c_str());
  if (freeCamera)
    ImGui::TextDisabled("Off while Free camera is on (Settings)");
}

void ComponentSections::draw(Script &script, Engine &engine, Entity entity) {
  static char scriptPath[256] = "";
  static Entity scriptPathEntity = -1;
  if (scriptPathEntity != entity) {
    scriptPathEntity = entity;
    std::strncpy(scriptPath, script.path.c_str(), sizeof(scriptPath) - 1);
    scriptPath[sizeof(scriptPath) - 1] = '\0';
  }
  ImGui::SetNextItemWidth(200.0f);
  if (ImGui::InputText("##scriptPath", scriptPath, sizeof(scriptPath), ImGuiInputTextFlags_EnterReturnsTrue))
    script.path = scriptPath;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Relative to the assets folder, e.g. scripts/coin.lua (Enter applies)");
  // The file on disk: open it in the system's editor for .lua files, or create it from a skeleton
  std::string file = script.path;
  if (!file.empty() && file.rfind("../", 0) != 0 && !std::filesystem::path(file).is_absolute())
    file = "../assets/" + file;
  file = EngineConfig::resolvePath(file);
  ImGui::SameLine();
  if (PathUtils::exists(file)) {
    if (ImGui::Button("Open##script"))
      openInEditor(file);
  } else if (!script.path.empty() && ImGui::Button("Create##script")) {
    std::error_code error; // (the file then is not written either)
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), error);
    std::ofstream out(file);
    out << "-- " << std::filesystem::path(file).filename().string() << "\n\n"
        << "function onStart(self)\nend\n\n"
        << "function onUpdate(self, dt)\nend\n";
    out.close();
    openInEditor(file);
  }
  ImGui::TextDisabled("Saved changes to the file reload while the game runs");
  drawScriptProperties(script, engine.scripts().getProperties(entity));
}

// The Behavior Tree section: the file, and this entity's values for what the tree reads from its memory ("$speed")
bool ComponentSections::draw(Behavior &behavior, Engine &engine) {
  bool open = false;
  static std::string typed, shown;
  if (shown != behavior.path)
    typed = shown = behavior.path;
  ImGui::SetNextItemWidth(200.0f);
  if (ImGui::InputText("File##behavior", &typed, ImGuiInputTextFlags_EnterReturnsTrue))
    behavior.path = typed;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Relative to the assets folder, e.g. ai/guard.behavior.json (Enter applies); drop a file from the Assets panel here");
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Behavior &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      behavior.path = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  const bool exists = !behavior.path.empty() && PathUtils::exists(EngineConfig::resolveAsset(behavior.path));
  if (exists) {
    ImGui::SameLine();
    open = ImGui::Button("Open##behavior");
  }
  ImGui::Checkbox("Enabled##behavior", &behavior.enabled);
  if (behavior.path.empty()) {
    ImGui::TextDisabled("No file yet: Create > Behavior Tree in Assets makes one");
    return open;
  }
  if (!exists) {
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "There is no such file");
    return open;
  }
  const std::shared_ptr<const BehaviorTree> tree =
      engine.getSystemManager().getSystem<BehaviorSystem>().tree(behavior.path);
  if (!tree)
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "It has problems: open it to see them");

  ImGui::Separator();
  ImGui::TextDisabled("Its own values");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("What its memory starts with. The ones listed are read by the tree, as $name");
  std::string removed;
  const auto row = [&](const std::string &name, const ScriptValue &initial) {
    ImGui::PushID(name.c_str());
    const auto own = behavior.values.find(name);
    ScriptValue value = own != behavior.values.end() ? own->second : initial;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    if (editScriptValue(name, value))
      behavior.values[name] = value;
    if (own != behavior.values.end()) {
      ImGui::SameLine();
      if (ImGui::SmallButton("x"))
        removed = name;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Back to the tree's value");
    }
    ImGui::PopID();
  };
  std::vector<std::string> listed;
  if (tree) {
    for (const auto &[name, initial] : tree->references()) {
      std::visit(
          [&, &label = name](const auto &value) {
            if constexpr (std::is_constructible_v<ScriptValue, decltype(value)>)
              row(label, value);
          },
          initial);
      listed.push_back(name);
    }
  }
  std::vector<std::string> others; // what its script or its `check` nodes look at
  for (const auto &entry : behavior.values)
    if (std::find(listed.begin(), listed.end(), entry.first) == listed.end())
      others.push_back(entry.first);
  for (const std::string &name : others)
    row(name, behavior.values[name]);
  if (!removed.empty())
    behavior.values.erase(removed);

  static std::string added;
  ImGui::SetNextItemWidth(110.0f);
  editString("##newValue", added);
  ImGui::SameLine();
  ImGui::BeginDisabled(added.empty() || behavior.values.count(added) > 0);
  if (ImGui::Button("Add value"))
    ImGui::OpenPopup("##valueKind");
  ImGui::EndDisabled();
  if (ImGui::BeginPopup("##valueKind")) {
    static const std::pair<const char *, ScriptValue> kinds[] = {
        {"Number", 0.0f}, {"Text", std::string()}, {"Yes / no", true}, {"Place", glm::vec3(0.0f)}};
    for (const auto &[label, value] : kinds)
      if (ImGui::MenuItem(label)) {
        behavior.values[added] = value;
        added.clear();
      }
    ImGui::EndPopup();
  }
  return open;
}

void ComponentSections::draw(const ReflectedField &field, void *component) {
  void *data = field.access(component);
  switch (field.kind) {
  case FieldKind::Float:
    ImGui::DragFloat(field.name.c_str(), static_cast<float *>(data), 0.05f);
    break;
  case FieldKind::Int:
    ImGui::DragInt(field.name.c_str(), static_cast<int *>(data));
    break;
  case FieldKind::Bool:
    ImGui::Checkbox(field.name.c_str(), static_cast<bool *>(data));
    break;
  case FieldKind::String:
    editString(field.name.c_str(), *static_cast<std::string *>(data));
    break;
  case FieldKind::Vec2:
    editFloats(field.name, &static_cast<glm::vec2 *>(data)->x, 2);
    break;
  case FieldKind::Vec3:
    editFloats(field.name, &static_cast<glm::vec3 *>(data)->x, 3);
    break;
  case FieldKind::Vec4:
    editFloats(field.name, &static_cast<glm::vec4 *>(data)->x, 4);
    break;
  }
}

void EditorUISystem::drawAnimator(Engine &engine, Entity entity, Animator &animator) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  const Model *model = engine.getComponentManager().tryGet<Model>(entity);
  const MeshAnimation *animation = model ? resources.getMesh(model->meshHandle).getAnimation() : nullptr;
  if (!animation || animation->clips.empty()) {
    ImGui::TextDisabled("Its model has no animations");
  } else {
    const int current = animator.clip.empty() ? 0 : animation->findClip(animator.clip);
    const char *preview = current >= 0 ? animation->clips[current].name.c_str() : animator.clip.c_str();
    if (ImGui::BeginCombo("Clip##anim", preview)) {
      for (size_t i = 0; i < animation->clips.size(); ++i)
        if (ImGui::Selectable(animation->clips[i].name.c_str(), static_cast<int>(i) == current)) {
          animator.clip = animation->clips[i].name;
          animator.time = 0.0f;
          animator.playing = true;
        }
      ImGui::EndCombo();
    }
    const float duration = current >= 0 ? animation->clips[current].duration : 0.0f;
    ImGui::SliderFloat("Time##anim", &animator.time, 0.0f, std::max(duration, 0.01f), "%.2f s");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Drag to scrub through the clip (pause it first to hold a pose)");
    ImGui::SliderFloat("Speed##anim", &animator.speed, -2.0f, 3.0f, "%.2fx");
    ImGui::Checkbox("Playing##anim", &animator.playing);
    ImGui::SameLine();
    ImGui::Checkbox("Loop##anim", &animator.loop);
  }
  // Clips of another file, noted in the model's import file
  if (animation) {
    const std::string modelPath(resources.getMeshPath(model->meshHandle));
    drawSharedClips(engine, entity, modelPath, *animation);
    ImGui::Button("Drop a model here to share its clips##anim", ImVec2(-1.0f, 0.0f));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Every entity of this model gets the clips of the other: one of the same\n"
                        "rig, or another humanoid. "
                        "Saved in %s.import.json",
                        modelPath.substr(modelPath.rfind('/') + 1).c_str());
    if (ImGui::BeginDragDropTarget()) {
      const ImGuiPayload *asset = ImGui::GetDragDropPayload();
      if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
          AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Model)
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
          const std::string file = static_cast<const char *>(payload->Data);
          if (shareClips(engine, entity, modelPath, file))
            setStatus("Its clips are now this model's too: see the Animator section for how the bones matched");
          else
            setStatus("No clips to share there (see the log)", true);
        }
      ImGui::EndDragDropTarget();
    }
  }
}

// The Animation State Machine section: the definition file (typed, or dropped from the asset browser), the state it
// is in, and a widget per parameter, so a character can be driven from here while the game plays
bool ComponentSections::draw(AnimationStateMachine &machine, Engine &engine, Entity entity) {
  bool openRequested = false;
  static char pathBuffer[256] = "";
  static Entity pathEntity = -1;
  static std::string shownPath;
  if (pathEntity != entity || shownPath != machine.path) {
    pathEntity = entity;
    shownPath = machine.path;
    std::strncpy(pathBuffer, machine.path.c_str(), sizeof(pathBuffer) - 1);
    pathBuffer[sizeof(pathBuffer) - 1] = '\0';
  }
  ImGui::SetNextItemWidth(200.0f);
  std::optional<std::string> path;
  if (ImGui::InputText("File##statemachine", pathBuffer, sizeof(pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue))
    path = pathBuffer;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Relative to the assets folder, e.g. animators/character.json (Enter applies); drop a file from the Assets panel here");
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Animator &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      path = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  if (path) {
    engine.entity(entity).setAnimator(*path);
    // setAnimator with "" removed the component
    if (!engine.has<AnimationStateMachine>(entity))
      return false;
  }

  auto &animationSystem = engine.getSystemManager().getSystem<AnimationSystem>();
  const std::shared_ptr<const AnimationGraph> graph = animationSystem.graph(machine.path);
  if (machine.path.empty()) {
    ImGui::TextDisabled("No file yet");
    return false;
  }
  if (!graph) {
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "The file did not load (see the log)");
    return false;
  }

  // The animation events' windows open in a layer, by name: " [damage, invulnerable]"
  auto windowsOf = [&](const std::string &layer) {
    std::string text;
    for (const std::string &name : animationSystem.openWindows(entity, layer))
      text += (text.empty() ? " [" : ", ") + name;
    return text.empty() ? text : text + "]";
  };
  ImGui::Text("State: %s", engine.entity(entity).animationState().c_str());
  const std::string baseWindows = windowsOf(AnimationGraph::kBaseLayer);
  if (!baseWindows.empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("%s", baseWindows.c_str());
  }
  if (machine.manual) {
    ImGui::SameLine();
    ImGui::TextDisabled("(a clip was played by hand)");
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Restart##statemachine"))
    engine.entity(entity).setAnimator(machine.path);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Back to the default state with the parameters at their initial values");
  ImGui::SameLine();
  if (ImGui::SmallButton("Open in Animator##statemachine"))
    openRequested = true;
  // The layers on top of it: where each is and how much of it shows now (its weight times its presence)
  for (const AnimationStateMachine::LayerState &layer : machine.layers)
    ImGui::TextDisabled("  %s: %s (weight %.2f)%s", layer.name.c_str(), layer.state.c_str(), layer.effectiveWeight,
                        windowsOf(layer.name).c_str());

  for (const auto &[name, param] : graph->params) {
    // A parameter the running machine does not have yet (added to the file while it ran) starts at its initial value
    float &value = machine.params.try_emplace(name, param.initial).first->second;
    const std::string label = name + "##param";
    if (param.source != AnimationGraph::Source::None) {
      ImGui::TextDisabled("%s: %.2f (from the character)", name.c_str(), value);
    } else if (param.type == AnimationGraph::ParamType::Float) {
      ImGui::DragFloat(label.c_str(), &value, 0.05f);
    } else if (param.type == AnimationGraph::ParamType::Bool) {
      bool flag = value != 0.0f;
      if (ImGui::Checkbox(label.c_str(), &flag))
        value = flag ? 1.0f : 0.0f;
    } else {
      if (ImGui::Button((name + "##trigger").c_str()))
        value = 1.0f;
      ImGui::SameLine();
      ImGui::TextDisabled(value != 0.0f ? "trigger (raised)" : "trigger");
    }
  }
  return openRequested;
}
