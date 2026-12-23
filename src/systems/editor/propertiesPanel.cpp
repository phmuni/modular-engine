// The Properties panel: the components of the selected entity, to edit, add and remove.

#include "systems/editorUISystem.h"

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hitbox.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/saveId.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/mesh.h"
#include "systems/animationGraph.h"
#include "systems/animationSystem.h"
#include "systems/audioSystem.h"
#include "systems/editor/editorShared.h"
#include "systems/editor/sceneFilter.h"
#include "systems/editor/sharedClips.h"
#include "systems/lightSystem.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/sceneSky.h"
#include "systems/scriptSystem.h"
#include "systems/stateSystem.h"
#include "systems/windowSystem.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace EditorShared;

namespace {
// A dropdown of the collision layers; true when another was picked. A name no layer has (a scene made for other
// layers) is shown as it is, and counts as "default" until changed.
bool layerCombo(const char *label, std::string &layer, const CollisionLayers &layers) {
  bool changed = false;
  const std::string shown = layers.indexOf(layer) < 0 ? layer + " (no such layer)" : layer;
  if (ImGui::BeginCombo(label, shown.c_str())) {
    for (const std::string &name : layers.names())
      if (ImGui::Selectable(name.c_str(), name == layer)) {
        layer = name;
        changed = true;
      }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Which layers it collides with is set in Settings, Collision layers");
  return changed;
}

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

void drawReflectedField(const ReflectedField &field, void *component) {
  void *data = field.access(component);
  switch (field.kind) {
  case FieldKind::Float: ImGui::DragFloat(field.name.c_str(), static_cast<float *>(data), 0.05f); break;
  case FieldKind::Int: ImGui::DragInt(field.name.c_str(), static_cast<int *>(data)); break;
  case FieldKind::Bool: ImGui::Checkbox(field.name.c_str(), static_cast<bool *>(data)); break;
  case FieldKind::String: editString(field.name.c_str(), *static_cast<std::string *>(data)); break;
  case FieldKind::Vec2: editFloats(field.name, &static_cast<glm::vec2 *>(data)->x, 2); break;
  case FieldKind::Vec3: editFloats(field.name, &static_cast<glm::vec3 *>(data)->x, 3); break;
  case FieldKind::Vec4: editFloats(field.name, &static_cast<glm::vec4 *>(data)->x, 4); break;
  }
}

// The Animation State Machine section: the definition file (typed, or dropped from the asset browser), the state it
// is in, and a widget per parameter, so a character can be driven from here while the game plays
// Returns true when "Open in Animator" was pressed
bool drawAnimationStateMachine(Engine &engine, SystemManager &systemManager, Entity entity,
                               AnimationStateMachine &machine) {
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
    ImGui::SetTooltip("Relative to the assets folder, e.g. animators/character.json (Enter applies); drop a file from the Assets panel here");
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Animator &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      path = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  if (path) {
    engine.setAnimator(entity, *path);
    // setAnimator with "" removed the component
    if (!engine.has<AnimationStateMachine>(entity))
      return false;
  }

  auto &animationSystem = systemManager.getSystem<AnimationSystem>();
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
  ImGui::Text("State: %s", engine.getAnimationState(entity).c_str());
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
    engine.setAnimator(entity, machine.path);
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
} // namespace

void EditorUISystem::renderPropertiesPanel(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  auto &renderSystem = systemManager.getSystem<RenderSystem>();
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto *window = systemManager.getSystem<WindowSystem>().getWindow();

  // Docked at the right, the whole height
  bool propOpen = true;
  ImGui::Begin("Properties", &propOpen);
  if (selectedEntity == -1) {
    if (m_environmentSelected)
      renderEnvironmentSection(engine, systemManager, componentManager);
    else if (m_selectedSceneArea >= 0)
      renderSceneAreaSection(engine);
    else if (sceneSelected(engine))
      renderSceneSection(engine, systemManager, componentManager);
    else
      ImGui::TextDisabled("Nothing selected");
    ImGui::End();
    return;
  }

  if (!propOpen) {
    selectOnly(-1);
    ImGui::End();
    return;
  }

  // --- All early-out actions (Remove buttons, Delete entity) set this flag.
  //     We NEVER return early from inside BeginChild/End — we always let the
  //     stack unwind cleanly first.
  bool earlyOut = false;

  ImGui::BeginChild("PropertiesScroll", ImVec2(0, 0), false, ImGuiWindowFlags_None);

  if (!earlyOut) {
    auto *nc = componentManager.tryGet<Name>(selectedEntity);
    if (nc) {
      char buf[64];
      std::strncpy(buf, nc->name.c_str(), sizeof(buf) - 1);
      buf[sizeof(buf) - 1] = '\0';
      if (ImGui::InputText("Name", buf, sizeof(buf))) {
        nc->name = buf;
      }
    }
    ImGui::Text("Entity ID: %d", selectedEntity);
    // Save games (components/saveId.h): the id the scene file gives it, and whether a bonfire rest brings it back
    if (!engine.isRuntime(selectedEntity)) {
      const SaveId *saveId = componentManager.tryGet<SaveId>(selectedEntity);
      bool respawns = saveId && saveId->respawns;
      if (ImGui::Checkbox("Respawns", &respawns)) {
        if (SaveId *existing = componentManager.tryGet<SaveId>(selectedEntity))
          existing->respawns = respawns;
        else
          componentManager.addInPlace<SaveId>(selectedEntity, SaveId{std::string(), respawns});
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Save games: once the game destroys it, it stays gone in that save slot.\n"
                          "With Respawns it comes back when the game calls save.respawn()\n"
                          "(resting at a bonfire), and its saved state is forgotten.");
      ImGui::SameLine();
      ImGui::TextDisabled("save id: %s", saveId && !saveId->id.empty() ? saveId->id.c_str() : "(given on save)");
    }
    if (m_selection.size() > 1) {
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%zu selected; showing the last one clicked", m_selection.size());
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Position, rotation and scale edits here apply to all of them (as changes);\n"
                          "the gizmo moves, turns and scales them together.\nA light's Mode applies to all the lights selected");
    }
    renderParentAndPrefab(engine, systemManager, componentManager);
    renderPrefabLink(engine, systemManager, componentManager);
    ImGui::Separator();
  }

  // Transform
  if (!earlyOut && componentManager.has<Transform>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      // No Remove, as in Unity: the render, physics, camera and children all read an entity's Transform
      {
        auto &t = componentManager.get<Transform>(selectedEntity);
        if (!componentManager.has<Camera>(selectedEntity))
          renderGizmoControls();
        const Transform editedFrom = t;
        const bool movedField = ImGui::DragFloat3("Position##t", &t.position.x, 0.1f);
        const bool turnedField = ImGui::DragFloat3("Rotation##t", &t.rotation.x, 0.1f);
        const bool scaledField = ImGui::DragFloat3("Scale##t", &t.scale.x, 0.01f);
        // With several selected, the same change goes to the others (the roots, which carry their children)
        if ((movedField || turnedField || scaledField) && m_selection.size() > 1)
          for (Entity other : selectionRoots(componentManager)) {
            Transform *otherTransform = componentManager.tryGet<Transform>(other);
            if (other == selectedEntity || !otherTransform || componentManager.has<Camera>(other))
              continue;
            if (movedField)
              otherTransform->position += t.position - editedFrom.position;
            if (turnedField)
              otherTransform->rotation += t.rotation - editedFrom.rotation;
            if (scaledField)
              otherTransform->scale = glm::max(otherTransform->scale + (t.scale - editedFrom.scale), glm::vec3(0.001f));
          }
      }
    }
  }

  // Camera
  if (!earlyOut && componentManager.has<Camera>(selectedEntity)) {
    earlyOut = renderCameraInspector(selectedEntity, systemManager, componentManager, resourceSystem, window);
  }

  // Tags
  if (!earlyOut && componentManager.has<Tags>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Tags", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##tags")) {
        componentManager.removeComponent<Tags>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &tags = componentManager.get<Tags>(selectedEntity).tags;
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
    }
  }

  // Camera rig: follows another entity (only while the free camera is off, which the panel says)
  if (!earlyOut && componentManager.has<CameraRig>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Camera Rig", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##rig")) {
        componentManager.removeComponent<CameraRig>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &rig = componentManager.get<CameraRig>(selectedEntity);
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
        if (systemManager.getSystem<StateSystem>().isToggled(Toggle::FreeCamera))
          ImGui::TextDisabled("Off while Free camera is on (Settings)");
      }
    }
  }

  // Light
  if (!earlyOut && componentManager.has<Light>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##light")) {
        systemManager.getSystem<LightSystem>().destroyLight(selectedEntity);
        componentManager.removeComponent<Light>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &light = componentManager.get<Light>(selectedEntity);
        const char *types[] = {"Directional", "Point", "Spot"};
        int type = static_cast<int>(light.type);
        if (ImGui::Combo("Type##light", &type, types, IM_ARRAYSIZE(types))) {
          if (light.type != LightType::Directional && type == static_cast<int>(LightType::Directional))
            light.castShadows = true; // a light made a sun casts the sun shadow, as a new sun does
          light.type = static_cast<LightType>(type);
        }
        const char *modes[] = {"Realtime", "Mixed", "Baked"};
        const bool differ = std::any_of(m_selection.begin(), m_selection.end(), [&](Entity other) {
          const Light *otherLight = componentManager.tryGet<Light>(other);
          return otherLight && otherLight->mode != light.mode;
        });
        // Not a Combo, which says nothing when the one shown is picked again for the others to follow
        const bool modesOpen = ImGui::BeginCombo("Mode##light", differ ? "(several)" : modes[static_cast<int>(light.mode)]);
        const bool modeHovered = ImGui::IsItemHovered();
        if (modesOpen) {
          for (int i = 0; i < IM_ARRAYSIZE(modes); ++i)
            if (ImGui::Selectable(modes[i], !differ && static_cast<int>(light.mode) == i))
              setSelectedLightModes(componentManager, static_cast<LightMode>(i));
          ImGui::EndCombo();
        }
        if (modeHovered)
          ImGui::SetTooltip("Realtime: nothing is baked.\nMixed: direct light and shadows stay real time; the light it "
                            "bounces off static\nmodels is baked into the lightmap and the light probe volumes.\n"
                            "Baked: all of it is baked, so it costs nothing as the game runs, but nothing\nthat moves "
                            "casts a shadow from it. The scene needs a Lightmap.\n\nThen Lighting > Bake Lighting.\n"
                            "With several lights selected, it changes them all.");
        ImGui::DragFloat3("Local offset##lp", &light.position.x, 0.1f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where the light is, relative to the entity (turned by its rotation)");
        ImGui::DragFloat3("Local direction##ld", &light.direction.x, 0.01f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where the light shines, relative to the entity: rotate the entity (or its parent) to aim it. "
                            "Default (0, -1, 0): straight down.");
        ImGui::ColorEdit3("Color##lc", &light.color.x);
        ImGui::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 50.0f);
        int flicker = static_cast<int>(light.flicker);
        if (ImGui::Combo("Flicker##light", &flicker, "None\0Torch\0Pulse\0Faulty\0Script\0"))
          for (Entity each : m_selection)
            if (Light *other = componentManager.tryGet<Light>(each))
              other->flicker = static_cast<LightFlicker>(flicker);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How its brightness changes by itself.\nTorch: trembles like a flame.\nPulse: up and down.\n"
                            "Faulty: fits of going off and on, like a bad lamp.\nScript: only when a script changes "
                            "light.dimmer.\n\nOn a Mixed or Baked light, bake again after changing from or to None:\n"
                            "the light it bounces then follows.");
        if (light.flicker != LightFlicker::None && light.flicker != LightFlicker::Script) {
          ImGui::DragFloat("Flicker speed", &light.flickerSpeed, 0.01f, 0.0f, 20.0f, "%.2f");
          ImGui::DragFloat("Flicker amount", &light.flickerAmount, 0.01f, 0.0f, 1.0f, "%.2f");
        }
        ImGui::DragFloat("Dimmer", &light.dimmer, 0.01f, 0.0f, 10.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Times the intensity: 0 is off. What scripts change to put a light out (light.dimmer).");

        if (light.type == LightType::Spot) {
          ImGui::DragFloat("Cutoff", &light.cutOff, 0.01f, 0.0f, glm::min(light.outerCutOff - 0.01f, 0.98f));
          ImGui::DragFloat("Outer Cutoff", &light.outerCutOff, 0.01f, light.cutOff + 0.01f, 0.98f);
        }
        if (light.type == LightType::Directional) {
          ImGui::Checkbox("Cast shadows##light", &light.castShadows);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The sun shadow. One sun casts it: the active scene's first with this on (then the Game "
                              "layer's).\nWith none on, there is no sun shadow. The others light without it (a baked "
                              "shadow still shows).");
          const Entity shadowed =
              systemManager.getSystem<LightSystem>().shadowSun(componentManager, &engine.getEntityManager());
          if (light.castShadows && shadowed != -1 && shadowed != selectedEntity) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "(one sun at a time: \"%s\" casts it)",
                               displayName(componentManager, shadowed).c_str());
          }
        }
        if (light.type == LightType::Point || light.type == LightType::Spot) {
          ImGui::Checkbox("Cast shadows##light", &light.castShadows);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Cube shadow map; up to %d lights at once", EngineConfig::MAX_POINT_SHADOWS);
          if (light.castShadows)
            ImGui::DragFloat("Shadow range", &light.shadowRange, 0.5f, 1.0f, 500.0f);
          ImGui::DragFloat("Range", &light.range, 0.1f, 0.0f, 500.0f);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("How far the light reaches (world units). It falls off like the inverse square of the "
                              "distance and is exactly 0 at the range.");
        }
      }
    }
  }

  // Model / Material
  if (!earlyOut && componentManager.has<Model>(selectedEntity)) {
    earlyOut = renderModelInspector(engine, selectedEntity, componentManager, resourceSystem, renderSystem, window);
  }

  // Particle
  if (!earlyOut && componentManager.has<ParticleEmitter>(selectedEntity)) {
    earlyOut = renderParticleInspector(selectedEntity, componentManager);
  }

  // Trail
  if (!earlyOut && componentManager.has<Trail>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Trail", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##trail")) {
        componentManager.removeComponent<Trail>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        Trail &trail = componentManager.get<Trail>(selectedEntity);
        ImGui::Checkbox("Active##trail", &trail.active);
        ImGui::SameLine();
        ImGui::Checkbox("Additive##trail", &trail.additive);
        ImGui::DragFloat3("Start##trail", &trail.start.x, 0.005f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("One end of the edge that leaves the ribbon, in this entity's own space");
        ImGui::DragFloat3("Tip##trail", &trail.tip.x, 0.005f);
        if (const Hitbox *hitbox = componentManager.tryGet<Hitbox>(selectedEntity))
          if (ImGui::Button("From the hitbox##trail")) {
            trail.start = hitbox->start;
            trail.tip = hitbox->tip;
          }
        ImGui::DragFloat("Lifetime##trail", &trail.lifetime, 0.01f, 0.01f, 10.0f, "%.2f s");
        ImGui::ColorEdit4("At the edge##trail", &trail.startColor.x);
        ImGui::ColorEdit4("At the end##trail", &trail.endColor.x);
        ImGui::TextDisabled("Seen while the game runs");
      }
    }
  }

  // Collision
  if (!earlyOut && componentManager.has<Collision>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Collision (AABB)", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##collision")) {
        componentManager.removeComponent<Collision>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &col = componentManager.get<Collision>(selectedEntity);
        ImGui::Checkbox("Static", &col.isStatic);
        layerCombo("Layer##col", col.layer, engine.layers());
        ImGui::DragFloat3("Min##col", &col.min.x, 0.05f);
        ImGui::DragFloat3("Max##col", &col.max.x, 0.05f);
      }
    }
  }

  // Audio source
  if (!earlyOut && componentManager.has<AudioSource>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Audio Source", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##audio")) {
        componentManager.removeComponent<AudioSource>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &src = componentManager.get<AudioSource>(selectedEntity);
        // Static: the file dialog fills it after this frame. Applied on Enter or Load, not on every keystroke.
        static char audioPath[256] = "";
        static Entity audioPathEntity = -1;
        if (audioPathEntity != selectedEntity) {
          audioPathEntity = selectedEntity;
          std::strncpy(audioPath, src.path.c_str(), sizeof(audioPath) - 1);
          audioPath[sizeof(audioPath) - 1] = '\0';
        }
        ImGui::SetNextItemWidth(140.0f);
        bool apply = ImGui::InputText("##audioPath", audioPath, sizeof(audioPath),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        pickFileButton("pick_audio", audioPath, sizeof(audioPath), window);
        ImGui::SameLine();
        if ((ImGui::Button("Load##audio") || apply) && src.path != audioPath) {
          src.path = audioPath;
          src.playing = true;
        }
        ImGui::Checkbox("Playing##audio", &src.playing);
        ImGui::SameLine();
        ImGui::Checkbox("Loop##audio", &src.loop);
        ImGui::SameLine();
        ImGui::Checkbox("Spatial##audio", &src.spatial);
        ImGui::Checkbox("Occlusion##audio", &src.occlusion);
        if (!engine.isFrozen() && src.spatial) {
          const auto &audioSystem = systemManager.getSystem<AudioSystem>();
          const float occ = audioSystem.entityOcclusion(selectedEntity);
          const float cutoff = audioSystem.entityCutoff(selectedEntity);
          ImGui::SameLine();
          ImGui::TextDisabled("Current: %.2f (%.0f Hz)", occ, cutoff);
        }
        ImGui::SliderFloat("Volume##audio", &src.volume, 0.0f, 2.0f, "%.2f");
        ImGui::SliderFloat("Pitch##audio", &src.pitch, 0.1f, 3.0f, "%.2f");
        if (src.spatial) {
          ImGui::DragFloat("Min distance##audio", &src.minDistance, 0.1f, 0.01f, src.maxDistance);
          ImGui::DragFloat("Max distance##audio", &src.maxDistance, 0.5f, src.minDistance, 1000.0f);
          ImGui::DragFloat("Rolloff##audio", &src.rolloff, 0.05f, 0.0f, 10.0f);
        }
      }
    }
  }

  // Reverb zone
  if (!earlyOut && componentManager.has<ReverbZone>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Reverb Zone", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##reverb")) {
        componentManager.removeComponent<ReverbZone>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &zone = componentManager.get<ReverbZone>(selectedEntity);
        static const char *const kPresets[] = {"small", "room", "bathroom", "hall", "cave"};
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::BeginCombo("Preset##reverb", "Apply...")) {
          for (const char *preset : kPresets)
            if (ImGui::Selectable(preset))
              zone.applyPreset(preset);
          ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Sets the room size, damping, wet and width; radius and priority stay");
        ImGui::DragFloat("Radius##reverb", &zone.radius, 0.1f, 0.0f, 1000.0f, "%.1f m");
        ImGui::DragFloat("Blend##reverb", &zone.blendDistance, 0.1f, 0.0f, 1000.0f, "%.1f m");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("The reverb fades in over this distance inside the edge");
        ImGui::DragInt("Priority##reverb", &zone.priority, 0.1f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where zones overlap, the higher priority is laid over the lower (a room inside a cave)");
        ImGui::SliderFloat("Room size##reverb", &zone.roomSize, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Damping##reverb", &zone.damping, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How fast the high frequencies die out: soft rooms high, stone and tile low");
        ImGui::SliderFloat("Wet##reverb", &zone.wet, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Width##reverb", &zone.width, 0.0f, 1.0f, "%.2f");
        if (!engine.isFrozen()) {
          const AudioSystem::Reverb now = engine.audioReverb();
          ImGui::TextDisabled("Heard now: wet %.2f, room %.2f", now.wet, now.roomSize);
        }
        ImGui::TextDisabled("Sound effects only; music stays dry");
      }
    }
  }

  // Rigid body
  if (!earlyOut && componentManager.has<RigidBody>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Rigid Body", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##body")) {
        componentManager.removeComponent<RigidBody>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // Edited on a copy: the body is rebuilt when its settings change, so not on every drag step's write
        RigidBody body = componentManager.get<RigidBody>(selectedEntity);
        int type = static_cast<int>(body.type);
        ImGui::Combo("Type##body", &type, "Static\0Dynamic\0Kinematic\0");
        body.type = static_cast<BodyType>(type);
        int shape = static_cast<int>(body.shape);
        ImGui::Combo("Shape##body", &shape, "Box\0Sphere\0Capsule\0Convex hull\0Mesh\0");
        body.shape = static_cast<BodyShape>(shape);
        ImGui::DragFloat3("Size##body", &body.size.x, 0.05f, 0.0f, 1000.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("All zero: the model's bounds");
        if (body.type == BodyType::Dynamic) {
          ImGui::DragFloat("Mass##body", &body.mass, 0.1f, 0.0f, 100000.0f, body.mass > 0.0f ? "%.1f kg" : "from volume");
          ImGui::SliderFloat("Gravity##body", &body.gravityScale, -2.0f, 4.0f, "%.2fx");
          ImGui::Checkbox("Lock rotation##body", &body.lockRotation);
        }
        ImGui::SliderFloat("Friction##body", &body.friction, 0.0f, 2.0f, "%.2f");
        ImGui::SliderFloat("Bounce##body", &body.restitution, 0.0f, 1.0f, "%.2f");
        ImGui::Checkbox("Sensor##body", &body.sensor);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Reports contacts but lets things pass through");
        layerCombo("Layer##body", body.layer, engine.layers());
        componentManager.get<RigidBody>(selectedEntity) = body;
      }
    }
  }

  // Joint
  if (!earlyOut && componentManager.has<Joint>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Joint", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##joint")) {
        componentManager.removeComponent<Joint>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // Edited on a copy, like the body: the constraint is built again only when what it is made of changes
        Joint joint = componentManager.get<Joint>(selectedEntity);
        drawJoint(engine, selectedEntity, joint);
        componentManager.get<Joint>(selectedEntity) = joint;
      }
    }
  }

  // Ragdoll: a skinned humanoid model (the entity's or a child's) with a valid description
  if (!earlyOut)
    drawRagdollSection(engine, selectedEntity);

  // Spring Bones
  if (!earlyOut && componentManager.has<SpringBones>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Spring Bones", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##springBones")) {
        engine.removeSpringBones(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        SpringBones &springs = componentManager.get<SpringBones>(selectedEntity);
        const std::vector<std::string> bones = engine.getAnimationBones(selectedEntity);
        ImGui::SliderFloat("Weight##springBones", &springs.weight, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Blend of the simulated pose over the animated one (0: off, 1: full)");

        auto boneCombo = [&](const char *label, std::string &value) {
          if (ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str())) {
            if (ImGui::Selectable("(none)", value.empty()))
              value.clear();
            for (const std::string &bone : bones) {
              if (ImGui::Selectable(bone.c_str(), bone == value))
                value = bone;
            }
            ImGui::EndCombo();
          }
        };

        ImGui::Spacing();
        ImGui::TextUnformatted("Chains");
        int removeChain = -1;
        for (size_t i = 0; i < springs.chains.size(); ++i) {
          SpringChain &chain = springs.chains[i];
          ImGui::PushID(static_cast<int>(i));
          ImGui::Separator();
          ImGui::Checkbox("##enabled", &chain.enabled);
          ImGui::SameLine();
          ImGui::SetNextItemWidth(150.0f);
          boneCombo("Root##chainRoot", chain.root);
          ImGui::SameLine();
          if (ImGui::SmallButton("X##delChain"))
            removeChain = static_cast<int>(i);
          ImGui::DragFloat("Stiffness##chain", &chain.stiffness, 0.05f, 0.0f, 20.0f, "%.2f");
          ImGui::SliderFloat("Drag##chain", &chain.drag, 0.0f, 1.0f, "%.2f");
          ImGui::DragFloat3("Gravity##chain", &chain.gravity.x, 0.05f);
          ImGui::DragFloat("Radius##chain", &chain.radius, 0.002f, 0.0f, 5.0f, "%.3f");
          chain.radius = std::max(chain.radius, 0.0f);
          ImGui::PopID();
        }
        if (removeChain >= 0)
          springs.chains.erase(springs.chains.begin() + removeChain);
        if (ImGui::SmallButton("+ Add chain##springBones"))
          springs.chains.emplace_back();

        ImGui::Spacing();
        ImGui::TextUnformatted("Colliders");
        int removeCollider = -1;
        for (size_t i = 0; i < springs.colliders.size(); ++i) {
          SpringCollider &col = springs.colliders[i];
          ImGui::PushID(10000 + static_cast<int>(i));
          ImGui::Separator();
          ImGui::SetNextItemWidth(170.0f);
          boneCombo("Bone##colBone", col.bone);
          ImGui::SameLine();
          if (ImGui::SmallButton("X##delCol"))
            removeCollider = static_cast<int>(i);
          ImGui::DragFloat3("Offset##col", &col.offset.x, 0.01f);
          ImGui::DragFloat3("Tail##col", &col.tail.x, 0.01f);
          ImGui::DragFloat("Radius##col", &col.radius, 0.005f, 0.0f, 10.0f, "%.3f");
          col.radius = std::max(col.radius, 0.0f);
          ImGui::PopID();
        }
        if (removeCollider >= 0)
          springs.colliders.erase(springs.colliders.begin() + removeCollider);
        if (ImGui::SmallButton("+ Add collider##springBones"))
          springs.colliders.emplace_back();

        ImGui::TextDisabled("Drawn by Settings > Debug views > Show spring bones");
      }
    }
  }

  // Hitbox
  if (!earlyOut && componentManager.has<Hitbox>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Hitbox", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##hitbox")) {
        componentManager.removeComponent<Hitbox>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        Hitbox &hitbox = componentManager.get<Hitbox>(selectedEntity);
        bool edited = ImGui::DragFloat3("Start##hitbox", &hitbox.start.x, 0.005f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Base of the blade capsule, in this entity's own space (scaled by its Transform)");
        edited |= ImGui::DragFloat3("Tip##hitbox", &hitbox.tip.x, 0.005f);
        edited |= ImGui::DragFloat("Radius##hitbox", &hitbox.radius, 0.002f, 0.001f, 100.0f, "%.3f");
        hitbox.radius = std::max(hitbox.radius, 0.001f);
        if (componentManager.has<Model>(selectedEntity)) {
          if (ImGui::Button("Fit to model##hitbox"))
            engine.fitHitboxToModel(selectedEntity);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Lays the capsule along the longest axis of this entity's model");
        }
        ImGui::Checkbox("Hit characters##hitbox", &hitbox.characters);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Also strikes CharacterControllers (enemies, the player), not only physics bodies");
        std::string layersShown = hitbox.layers.empty() ? "(all layers)" : "";
        for (const std::string &layer : hitbox.layers)
          layersShown += (layersShown.empty() ? "" : ", ") + layer;
        if (ImGui::BeginCombo("Layers##hitbox", layersShown.c_str())) {
          for (const std::string &name : engine.layers().names()) {
            const auto found = std::find(hitbox.layers.begin(), hitbox.layers.end(), name);
            if (ImGui::Selectable(name.c_str(), found != hitbox.layers.end(), ImGuiSelectableFlags_DontClosePopups)) {
              if (found != hitbox.layers.end())
                hitbox.layers.erase(found);
              else
                hitbox.layers.push_back(name);
            }
          }
          ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Only bodies on these layers are struck; none ticked means every layer");
        if (edited)
          hitbox.hasPrevious = false;
        ImGui::TextDisabled("Drawn by Settings > Debug views > Show hitboxes");
      }
    }
  }

  // Script
  if (!earlyOut && componentManager.has<Script>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Script", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##script")) {
        componentManager.removeComponent<Script>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &script = componentManager.get<Script>(selectedEntity);
        static char scriptPath[256] = "";
        static Entity scriptPathEntity = -1;
        if (scriptPathEntity != selectedEntity) {
          scriptPathEntity = selectedEntity;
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
        if (std::filesystem::exists(file)) {
          if (ImGui::Button("Open##script"))
            openInEditor(file);
        } else if (!script.path.empty() && ImGui::Button("Create##script")) {
          std::filesystem::create_directories(std::filesystem::path(file).parent_path());
          std::ofstream out(file);
          out << "-- " << std::filesystem::path(file).filename().string() << "\n\n"
              << "function onStart(self)\nend\n\n"
              << "function onUpdate(self, dt)\nend\n";
          out.close();
          openInEditor(file);
        }
        ImGui::TextDisabled("Saved changes to the file reload while the game runs");
        drawScriptProperties(script, engine.scripts().getProperties(selectedEntity));
      }
    }
  }

  // Animator
  if (!earlyOut && componentManager.has<Animator>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Animator", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##anim")) {
        componentManager.removeComponent<Animator>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &animator = componentManager.get<Animator>(selectedEntity);
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        const MeshAnimation *animation =
            model ? systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr;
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
          const std::string modelPath(systemManager.getSystem<ResourceSystem>().getMeshPath(model->meshHandle));
          drawSharedClips(engine, selectedEntity, modelPath, *animation);
          ImGui::Button("Drop a model here to share its clips##anim", ImVec2(-1.0f, 0.0f));
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Every entity of this model gets the clips of the other: one of the same\n"
                              "rig, or another humanoid. "
                              "Saved in %s.import.json", modelPath.substr(modelPath.rfind('/') + 1).c_str());
          if (ImGui::BeginDragDropTarget()) {
            const ImGuiPayload *asset = ImGui::GetDragDropPayload();
            if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
                AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Model)
              if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
                const std::string file = static_cast<const char *>(payload->Data);
                if (shareClips(engine, selectedEntity, modelPath, file))
                  setStatus("Its clips are now this model's too: see the Animator section for how the bones matched");
                else
                  setStatus("No clips to share there (see the log)", true);
              }
            ImGui::EndDragDropTarget();
          }
        }
      }
    }
  }

  // Animation State Machine
  if (!earlyOut && componentManager.has<AnimationStateMachine>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Animation State Machine", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##statemachine")) {
        componentManager.removeComponent<AnimationStateMachine>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        AnimationStateMachine &machine = componentManager.get<AnimationStateMachine>(selectedEntity);
        if (drawAnimationStateMachine(engine, systemManager, selectedEntity, machine))
          openAnimator(machine.path, selectedEntity);
      }
    }
  }

  // Character controller
  if (!earlyOut && componentManager.has<CharacterController>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Character Controller", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##character")) {
        componentManager.removeComponent<CharacterController>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &character = componentManager.get<CharacterController>(selectedEntity);
        ImGui::DragFloat("Radius##character", &character.radius, 0.01f, 0.05f, 5.0f, "%.2f");
        ImGui::DragFloat("Height##character", &character.height, 0.01f, 0.1f, 10.0f, "%.2f");
        ImGui::SliderFloat("Max slope##character", &character.maxSlope, 0.0f, 89.0f, "%.0f deg");
        ImGui::DragFloat("Step height##character", &character.stepHeight, 0.01f, 0.0f, 2.0f, "%.2f");
        layerCombo("Layer##character", character.layer, engine.layers());
        ImGui::Text("On ground: %s   speed: %.2f", character.onGround ? "yes" : "no", glm::length(character.velocity));
      }
    }
  }

  if (!earlyOut && componentManager.has<NavLink>(selectedEntity))
    earlyOut = renderNavLinkSection(engine, componentManager);

  // Navigation agent
  if (!earlyOut && componentManager.has<NavAgent>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Nav Agent", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##navagent")) {
        componentManager.removeComponent<NavAgent>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &agent = componentManager.get<NavAgent>(selectedEntity);
        ImGui::DragFloat("Radius##navagent", &agent.radius, 0.01f, 0.05f, 5.0f, "%.2f");
        ImGui::DragFloat("Height##navagent", &agent.height, 0.01f, 0.1f, 10.0f, "%.2f");
        ImGui::DragFloat("Max speed##navagent", &agent.maxSpeed, 0.05f, 0.0f, 50.0f, "%.2f");
        ImGui::DragFloat("Max acceleration##navagent", &agent.maxAcceleration, 0.1f, 0.1f, 100.0f, "%.1f");
        ImGui::DragFloat("Stopping distance##navagent", &agent.stoppingDistance, 0.01f, 0.0f, 10.0f, "%.2f");
        int avoidance = static_cast<int>(agent.avoidance);
        if (ImGui::Combo("Avoidance##navagent", &avoidance, "Off\0Low\0Medium\0High\0"))
          agent.avoidance = static_cast<AgentAvoidance>(avoidance);
        ImGui::DragFloat("Separation##navagent", &agent.separation, 0.05f, 0.0f, 20.0f, "%.2f");
        ImGui::Checkbox("Face movement##navagent", &agent.faceMovement);
        if (agent.faceMovement)
          ImGui::DragFloat("Turn speed##navagent", &agent.turnSpeed, 1.0f, 1.0f, 2000.0f, "%.0f deg/s");
        ImGui::Checkbox("Use links##navagent", &agent.useLinks);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Goes over Nav Links: jumps, ladders");
        const AgentState state = engine.navigation().agentState(selectedEntity);
        ImGui::Text("State: %s", state == AgentState::Moving        ? "moving"
                                 : state == AgentState::Arrived     ? "arrived"
                                 : state == AgentState::Unreachable ? "unreachable"
                                                                    : "idle");
        if (!componentManager.has<CharacterController>(selectedEntity))
          ImGui::TextDisabled("Without a Character Controller the Transform is at its feet.");
      }
    }
  }

  // Skybox
  if (!earlyOut && componentManager.has<Skybox>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Skybox / Environment", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##sky")) {
        componentManager.removeComponent<Skybox>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // A scene has one sky: a second one in the active scene does nothing (sceneSky.h)
        if (engine.getEntityManager().sceneOf(selectedEntity) == engine.getEntityManager().activeScene()) {
          const Entity used = findSceneSkyEntity(componentManager, &engine.getEntityManager(), true);
          if (used != -1 && used != selectedEntity)
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                               "Ignored: \"%s\" is this scene's sky.\nA scene has one Skybox; remove this one.",
                               displayName(componentManager, used).c_str());
        }
        auto &sky = componentManager.get<Skybox>(selectedEntity);
        // Applied on Enter or Load, like the audio path
        static char skyPath[256] = "";
        static Entity skyPathEntity = -1;
        if (skyPathEntity != selectedEntity) {
          skyPathEntity = selectedEntity;
          std::strncpy(skyPath, sky.path.c_str(), sizeof(skyPath) - 1);
          skyPath[sizeof(skyPath) - 1] = '\0';
        }
        ImGui::SetNextItemWidth(140.0f);
        bool apply = ImGui::InputText("##skyPath", skyPath, sizeof(skyPath), ImGuiInputTextFlags_EnterReturnsTrue);
        pickFileButton("pick_sky", skyPath, sizeof(skyPath), window);
        ImGui::SameLine();
        if (ImGui::Button("Load##sky") || apply)
          sky.path = skyPath;
        ImGui::DragFloat("Intensity##sky", &sky.intensity, 0.02f, 0.0f, 20.0f, "%.2f");
        ImGui::SliderFloat("Rotation##sky", &sky.rotation, -180.0f, 180.0f, "%.0f deg");
        ImGui::ColorEdit3("Sky color##sky", &sky.color.x); // the background; the panorama draws over it

        ImGui::Separator();
        ImGui::Checkbox("Fog##sky", &sky.fog.enabled);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Lit things blend toward the fog color with distance from the camera");
        if (sky.fog.enabled) {
          int mode = static_cast<int>(sky.fog.mode);
          ImGui::Combo("Mode##fog", &mode, "Linear\0Exponential\0");
          sky.fog.mode = static_cast<FogMode>(mode);
          ImGui::Checkbox("Match sky color##fog", &sky.fog.matchSky);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Distant things fade into the sky color; a panorama is not matched, pick its color");
          if (!sky.fog.matchSky)
            ImGui::ColorEdit3("Fog color##fog", &sky.fog.color.x);
          if (sky.fog.mode == FogMode::Linear) {
            ImGui::DragFloat("Start##fog", &sky.fog.start, 0.5f, 0.0f, 10000.0f, "%.1f");
            ImGui::DragFloat("Finish##fog", &sky.fog.finish, 0.5f, 0.0f, 10000.0f, "%.1f");
          } else {
            ImGui::DragFloat("Density##fog", &sky.fog.density, 0.0005f, 0.0f, 1.0f, "%.4f");
          }
        }
        drawVolumetricFog(sky.volumetricFog);
        ImGui::Text("Ambient occlusion");
        ImGui::DragFloat("Radius##ssao", &sky.ssaoRadius, 0.01f, SsaoSettings::kMinRadius, SsaoSettings::kMaxRadius,
                         "%.2f");
        ImGui::DragFloat("Intensity##ssao", &sky.ssaoIntensity, 0.01f, 0.0f, SsaoSettings::kMaxIntensity, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How far geometry shades a point (world units) and how dark; saved with the scene. "
                            "Whether it is on is the player's setting.");
        ImGui::DragFloat("Sky lighting##environment", &sky.environmentIntensity, 0.01f, 0.0f, 10.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How strongly the sky lights things: diffuse light and reflections from the panorama "
                            "(evenly from the sky color without one); 0 turns it off");
        ImGui::Text("Ambient light");
        ImGui::ColorEdit3("Color##ambient", &sky.ambientColor.x);
        ImGui::DragFloat("Intensity##ambient", &sky.ambientIntensity, 0.01f, 0.0f, 5.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Light added to everything, from nowhere (color times intensity); 0 adds nothing");
      }
    }
  }

  // Cubemap
  if (!earlyOut && componentManager.has<Cubemap>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Cubemap", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##probe")) {
        componentManager.removeComponent<Cubemap>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawCubemap(engine, selectedEntity, componentManager.get<Cubemap>(selectedEntity));
    }
  }

  // Decal
  if (!earlyOut && componentManager.has<Decal>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Decal", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##decal")) {
        componentManager.removeComponent<Decal>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawDecal(engine, componentManager.get<Decal>(selectedEntity));
    }
  }

  // Lightmap
  if (!earlyOut && componentManager.has<Lightmap>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Lightmap", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##lightmap")) {
        componentManager.removeComponent<Lightmap>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawLightmap(engine, selectedEntity, componentManager.get<Lightmap>(selectedEntity));
    }
  }

  // Terrain
  if (!earlyOut && componentManager.has<Terrain>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##terrain")) {
        componentManager.removeComponent<Terrain>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawTerrain(engine, selectedEntity, componentManager.get<Terrain>(selectedEntity), window);
    }
  }

  // Far model
  if (!earlyOut && componentManager.has<FarModel>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Far Model", ImGuiTreeNodeFlags_DefaultOpen))
      drawFarModel(engine, selectedEntity, componentManager.get<FarModel>(selectedEntity));
  }

  // Light probe volume
  if (!earlyOut && componentManager.has<LightProbeVolume>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Light Probe Volume", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##lightvolume")) {
        componentManager.removeComponent<LightProbeVolume>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawLightProbeVolume(engine, selectedEntity, componentManager.get<LightProbeVolume>(selectedEntity));
    }
  }

  // The game's own components, registered with Engine::registerComponent
  for (const ReflectedComponent &reflected : engine.getReflectedComponents()) {
    void *component = earlyOut ? nullptr : reflected.get(componentManager, selectedEntity);
    if (!component)
      continue;
    ImGui::PushID(reflected.name.c_str());
    if (ImGui::CollapsingHeader(reflected.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove")) {
        reflected.remove(componentManager, selectedEntity);
        earlyOut = true;
      } else {
        ImGui::Separator();
        for (const ReflectedField &field : reflected.fields)
          drawReflectedField(field, component);
      }
    }
    ImGui::PopID();
  }

  // Add Component button with searchable popup
  if (!earlyOut) {
    ImGui::Separator();
    static char compFilter[64] = "";
    static bool focusCompFilter = false;
    ImGui::BeginDisabled(engine.isTesting());
    if (ImGui::Button("+ Add Component", ImVec2(-1, 0))) {
      compFilter[0] = '\0';
      focusCompFilter = true;
      ImGui::OpenPopup("AddComponentPopup");
    }
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("AddComponentPopup")) {
      ImGui::SetNextItemWidth(220.0f);
      if (focusCompFilter) {
        ImGui::SetKeyboardFocusHere();
        focusCompFilter = false;
      }
      const bool enterPressed =
          ImGui::InputTextWithHint("##compFilter", "Search component...", compFilter, sizeof(compFilter),
                                   ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::Separator();

      std::string queryLower(compFilter);
      std::transform(queryLower.begin(), queryLower.end(), queryLower.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      auto matches = [&](const char *label) {
        if (queryLower.empty())
          return true;
        std::string lower(label);
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return lower.find(queryLower) != std::string::npos;
      };

      bool picked = false;
      bool anyShown = false;
      auto compItem = [&](const char *label, const std::function<void()> &addFn) {
        if (!matches(label))
          return;
        anyShown = true;
        if (ImGui::MenuItem(label) || (enterPressed && !picked)) {
          engine.beginCheckpoint();
          addFn();
          engine.endCheckpoint();
          picked = true;
          ImGui::CloseCurrentPopup();
        }
      };

      if (!componentManager.has<Model>(selectedEntity)) {
        compItem("Model...", [&] {
          m_pendingFileCreate = {PendingFileCreate::Kind::AttachModel, selectedEntity, {}};
          static const SDL_DialogFileFilter filters[] = {{"3D Models", "glb;gltf;obj;fbx"}};
          SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1,
                                 nullptr, false);
        });
      }
      if (!componentManager.has<Light>(selectedEntity)) {
        compItem("Light", [&] {
          componentManager.addInPlace<Light>(selectedEntity);
          systemManager.getSystem<LightSystem>().createLight(selectedEntity);
        });
      }
      if (!componentManager.has<Camera>(selectedEntity)) {
        compItem("Camera", [&] { componentManager.addInPlace<Camera>(selectedEntity); });
      }
      if (componentManager.has<Camera>(selectedEntity) && !componentManager.has<CameraRig>(selectedEntity)) {
        compItem("Camera Rig", [&] { componentManager.addInPlace<CameraRig>(selectedEntity); });
      }
      if (!componentManager.has<ParticleEmitter>(selectedEntity)) {
        compItem("Particle Emitter", [&] { componentManager.addInPlace<ParticleEmitter>(selectedEntity); });
      }
      if (!componentManager.has<Trail>(selectedEntity)) {
        compItem("Trail", [&] { engine.entity(selectedEntity).addTrail(); });
      }
      if (!componentManager.has<Cubemap>(selectedEntity)) {
        compItem("Cubemap", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<Cubemap>(selectedEntity);
        });
      }
      if (!componentManager.has<Decal>(selectedEntity)) {
        compItem("Decal", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<Decal>(selectedEntity);
        });
      }
      if (!componentManager.has<Lightmap>(selectedEntity))
        compItem("Lightmap", [&] { componentManager.addInPlace<Lightmap>(selectedEntity); });
      if (!componentManager.has<LightProbeVolume>(selectedEntity)) {
        compItem("Light Probe Volume", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<LightProbeVolume>(selectedEntity);
        });
      }
      if (!componentManager.has<Terrain>(selectedEntity) && !componentManager.has<Model>(selectedEntity)) {
        compItem("Terrain", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          Terrain &terrain = componentManager.addInPlace<Terrain>(selectedEntity);
          terrain.path = systemManager.getSystem<SceneSerializer>().freeTerrainPath();
          terrain.edit();
        });
      }
      if (!componentManager.has<Skybox>(selectedEntity)) {
        compItem("Skybox / Environment", [&] { componentManager.addInPlace<Skybox>(selectedEntity); });
      }
      if (!componentManager.has<RigidBody>(selectedEntity) && !componentManager.has<CharacterController>(selectedEntity)) {
        compItem("Rigid Body", [&] { componentManager.addInPlace<RigidBody>(selectedEntity); });
        compItem("Character Controller", [&] { componentManager.addInPlace<CharacterController>(selectedEntity); });
      }
      if (!componentManager.has<Collision>(selectedEntity)) {
        compItem("Collision (AABB)", [&] { componentManager.addInPlace<Collision>(selectedEntity); });
      }
      if (!componentManager.has<Joint>(selectedEntity) && componentManager.has<RigidBody>(selectedEntity)) {
        compItem("Joint", [&] { componentManager.addInPlace<Joint>(selectedEntity); });
      }
      if (!componentManager.has<Hitbox>(selectedEntity)) {
        compItem("Hitbox", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          engine.setHitbox(selectedEntity);
        });
      }
      if (!componentManager.has<NavAgent>(selectedEntity)) {
        compItem("Nav Agent", [&] { componentManager.addInPlace<NavAgent>(selectedEntity); });
      }
      if (!componentManager.has<NavLink>(selectedEntity)) {
        compItem("Nav Link", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<NavLink>(selectedEntity);
        });
      }
      if (!componentManager.has<Script>(selectedEntity)) {
        compItem("Script", [&] {
          std::string name = "entity";
          if (const Name *entityName = componentManager.tryGet<Name>(selectedEntity))
            name = entityName->name;
          std::transform(name.begin(), name.end(), name.begin(),
                         [](unsigned char c) { return std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_'; });
          componentManager.addInPlace<Script>(selectedEntity, "scripts/" + name + ".lua");
        });
      }
      if (!componentManager.has<AudioSource>(selectedEntity)) {
        compItem("Audio Source", [&] {
          auto &src = componentManager.addInPlace<AudioSource>(selectedEntity);
          src.playing = false;
        });
      }
      if (!componentManager.has<ReverbZone>(selectedEntity))
        compItem("Reverb Zone", [&] { componentManager.addInPlace<ReverbZone>(selectedEntity); });
      if (!componentManager.has<Animator>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Animator", [&] { componentManager.addInPlace<Animator>(selectedEntity); });
      }
      if (!componentManager.has<SpringBones>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Spring Bones", [&] { engine.setSpringBones(selectedEntity, SpringBones()); });
      }
      if (!componentManager.has<AnimationStateMachine>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Animation State Machine", [&] { componentManager.addInPlace<AnimationStateMachine>(selectedEntity); });
      }
      if (!componentManager.has<Tags>(selectedEntity)) {
        compItem("Tags", [&] { componentManager.addInPlace<Tags>(selectedEntity); });
      }
      if (!componentManager.has<Transform>(selectedEntity)) {
        compItem("Transform", [&] { componentManager.addInPlace<Transform>(selectedEntity); });
      }
      for (const ReflectedComponent &reflected : engine.getReflectedComponents()) {
        if (reflected.add && !reflected.get(componentManager, selectedEntity))
          compItem(reflected.name.c_str(), [&] { reflected.add(componentManager, selectedEntity); });
      }
      if (!anyShown)
        ImGui::TextDisabled("No matching component");
      ImGui::EndPopup();
    }

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.15f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.2f, 0.2f, 1.0f));
    const std::string deleteLabel =
        m_selection.size() > 1 ? "Delete " + std::to_string(m_selection.size()) + " Entities" : "Delete Entity";
    if (ImGui::Button(deleteLabel.c_str(), ImVec2(-1, 0))) {
      deleteSelected(engine, systemManager, componentManager);
      earlyOut = true;
    }
    ImGui::PopStyleColor(2);
  }

  // Always close BeginChild and End before any return
  ImGui::EndChild();
  ImGui::End();
}
