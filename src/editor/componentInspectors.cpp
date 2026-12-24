// The Properties panel's sections for single components: decals, probes, lightmaps, far models, joints, cameras and
// particles (the model's is in modelInspector.cpp).

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "systems/app/cameraSystem.h"
#include "systems/render/resourceSystem.h"

#include <algorithm>
#include <cstring>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <memory>
#include <string>
#include <vector>

// The Decal section of the Properties panel
void EditorUISystem::drawDecal(Engine &engine, Decal &decal) {
  const auto tip = [](const char *text) {
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", text);
  };
  const auto image = [&](const char *label, std::string &path) {
    char text[512];
    std::strncpy(text, path.c_str(), sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() * 1.5f);
    ImGui::InputText((std::string("##decal") + label).c_str(), text, sizeof(text));
    if (ImGui::IsItemDeactivatedAfterEdit())
      path = text;
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
        path = static_cast<const char *>(payload->Data);
      ImGui::EndDragDropTarget();
    }
    char picked[512] = "";
    pickFileButton((std::string("decal_") + label).c_str(), picked, sizeof(picked), m_window);
    if (picked[0]) {
      engine.editing().endCheckpoint();
      engine.editing().beginCheckpoint();
      path = EngineConfig::relativePath(picked);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
  };
  ImGui::TextDisabled("Paints the ground and the models\ninside its box, down its Y");
  image("Texture", decal.texture);
  image("Normal map", decal.normalMap);
  ImGui::ColorEdit3("Color##decal", &decal.color.x);
  ImGui::SliderFloat("Opacity##decal", &decal.opacity, 0.0f, 1.0f, "%.2f");
  ImGui::DragFloat2("Size##decal", &decal.size.x, 0.02f, 0.01f, 100.0f, "%.2f");
  ImGui::DragFloat("Depth##decal", &decal.depth, 0.02f, 0.01f, 100.0f, "%.2f");
  tip("How tall its box is: surfaces inside it are painted");
  ImGui::SliderFloat("Max angle##decal", &decal.maxAngle, 0.0f, 89.0f, "%.0f");
  tip("How much a surface can be turned away (degrees) and still be painted");
  int blend = static_cast<int>(decal.blend);
  if (ImGui::Combo("Blend##decal", &blend, "Lit\0Multiply\0"))
    decal.blend = static_cast<DecalBlend>(blend);
  tip("Lit covers the surface. Multiply darkens it and keeps its look: stains, soot, blood");
  if (decal.blend == DecalBlend::Lit) {
    ImGui::SliderFloat("Roughness##decal", &decal.roughness, 0.05f, 1.0f, "%.2f");
    ImGui::SliderFloat("Metallic##decal", &decal.metallic, 0.0f, 1.0f, "%.2f");
  }
}

// The Cubemap section of the Properties panel
void EditorUISystem::drawCubemap(Engine &engine, Entity entity, Cubemap &probe) {
  const bool testing = engine.editing().isTesting();
  ImGui::DragFloat3("Size##probe", &probe.size.x, 0.1f, 0.1f, 1000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "The influence box, centered on the entity and aligned to the world axes. Things inside it are lit\n"
        "by this probe instead of the sky: make it reach a little past the walls of the room.");
  ImGui::DragFloat("Blend distance##probe", &probe.blendDistance, 0.05f, 0.0f, 100.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far in from the box's faces the probe fades from nothing to full strength (into the sky or\n"
                      "the next probe)");
  ImGui::DragFloat("Intensity##probe", &probe.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  ImGui::Checkbox("Box projection##probe", &probe.boxProjection);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Reflections are corrected for the box, so a wall appears where it is. Right for a room that\n"
                      "fills its box; off for open spaces.");
  int choice = probe.resolution <= 64 ? 0 : (probe.resolution >= 256 ? 2 : 1);
  if (ImGui::Combo("Resolution##probe", &choice,
                   "64\0"
                   "128\0"
                   "256\0"))
    probe.resolution = 64 << choice;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Size of a face of the capture; the stored reflections are 128 across whatever this is");

  ImGui::Separator();
  const bool stale = engine.entity(entity).isCubemapStale();
  if (probe.bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: captured when the scene loads");
  else if (stale)
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: moved or resized since it was baked");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked");
  if (!probe.bakedPath.empty())
    ImGui::TextDisabled("%s", probe.bakedPath.c_str());
  if (testing)
    ImGui::BeginDisabled();
  if (ImGui::Button("Bake##probe"))
    engine.entity(entity).bakeCubemap();
  if (testing)
    ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", testing ? "Stop the game to bake"
                                    : "Captures the room from here and writes assets/probes/<scene>/<name>.probe; "
                                      "save the scene to keep the path");
  ImGui::SameLine();
  if (ImGui::Button("Capture (no file)##probe"))
    engine.entity(entity).refreshCubemap();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Captures it again into memory only, to preview; the baked file is not touched");
}

// The Light Probe Volume section of the Properties panel
void EditorUISystem::drawLightProbeVolume(Engine &engine, Entity entity, LightProbeVolume &volume) {
  ImGui::DragFloat3("Size##lightvolume", &volume.size.x, 0.1f, 0.1f, 1000.0f, "%.1f");
  ImGui::DragFloat("Spacing##lightvolume", &volume.spacing, 0.05f, 0.25f, 50.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Distance between the points that remember the light. Closer follows the light better and takes "
                      "longer to bake.");
  ImGui::DragFloat("Blend distance##lightvolume", &volume.blendDistance, 0.05f, 0.0f, 100.0f, "%.2f");
  ImGui::DragFloat("Intensity##lightvolume", &volume.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  const glm::ivec3 counts = volume.pointCounts();
  ImGui::TextDisabled("%d x %d x %d points", counts.x, counts.y, counts.z);
  drawBakedStatus(engine, entity, volume.bakedPath);
}

void EditorUISystem::drawBakedStatus(Engine &engine, Entity entity, const std::string &bakedPath) {
  ImGui::Separator();
  ImGui::PushID("baked");
  if (bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: does nothing yet");
  else if (engine.isLightingStale(entity))
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: something static or a light changed");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked");
  const bool testing = engine.editing().isTesting();
  ImGui::BeginDisabled(testing || engine.editing().lightingBakeProgress() >= 0.0f);
  if (ImGui::Button("Bake Lighting"))
    engine.editing().startLightingBake();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(
        "%s", testing ? "Stop the game to bake"
                      : "Bakes every lightmap and light probe volume of the open scenes; save the scenes to keep it");
  ImGui::PopID();
}

MaterialPreview &EditorUISystem::materialPreview() {
  if (!m_materialPreview)
    m_materialPreview = std::make_unique<MaterialPreview>();
  return *m_materialPreview;
}

void EditorUISystem::materialPreviewImage(uint32_t materialHandle, float side) {
  const gpu::Texture texture = materialPreview().request(materialHandle);
  if (!texture) {
    ImGui::Dummy(ImVec2(side, side));
    return;
  }
  // Its first row is the bottom one
  ImGui::Image(texture.id, ImVec2(side, side), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
  if (ImGui::IsItemHovered() && side < ui(128.0f)) {
    ImGui::BeginTooltip();
    ImGui::Image(texture.id, ImVec2(ui(160.0f), ui(160.0f)), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
    ImGui::EndTooltip();
  }
}

// The Far Model section of the Properties panel
void EditorUISystem::drawFarModel(Engine &engine, Entity entity, FarModel &far) {
  ImGui::DragFloat("Distance##far", &far.distance, 1.0f, 1.0f, 20000.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far from the camera it takes the place of the models");
  ImGui::SliderFloat("Detail##far", &far.detail, 0.01f, 1.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How much of the models' triangles it keeps");
  if (ImGui::BeginCombo("Texture##far", std::to_string(far.textureSize).c_str())) {
    for (int size : {256, 512, 1024, 2048, 4096})
      if (ImGui::Selectable(std::to_string(size).c_str(), far.textureSize == size))
        far.textureSize = size;
    ImGui::EndCombo();
  }
  // Which models
  const std::vector<StreamingArea> areas = engine.streaming().areas();
  if (!areas.empty() || !far.area.empty()) {
    if (ImGui::BeginCombo("Area##far", far.area.empty() ? "(none)" : far.area.c_str())) {
      if (ImGui::Selectable("(none)", far.area.empty()))
        far.area.clear();
      for (const StreamingArea &area : areas)
        if (ImGui::Selectable(area.scene.c_str(), far.area == area.scene))
          far.area = area.scene;
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The streaming area whose models it stands for, seen also while that is not loaded.\n"
                        "None: the models under this entity's parent, or of all its scene if it has none.");
  }
  // What it stands for, and the setups that are seldom what is meant
  const std::vector<Entity> parts = engine.editing().farModelStandsFor(entity);
  const bool inGroup = engine.has<Parent>(entity);
  if (!far.area.empty() && parts.empty())
    ImGui::TextDisabled("Stands for the models of %s (not loaded now)", far.area.c_str());
  else {
    ImGui::Text("Stands for %zu model%s", parts.size(), parts.size() == 1 ? "" : "s");
    if (ImGui::IsItemHovered()) {
      m_farModelHighlight = parts;
      ImGui::SetTooltip("Outlined in the Game view");
    }
  }
  if (far.area.empty() && !inGroup) {
    const EntityManager &entities = engine.getEntityManager();
    const EntityManager::Scene *scene = entities.findScene(entities.sceneOf(entity));
    if (scene && scene->kind == "area")
      ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "In an area scene it unloads with the area, so it is never\n"
                                                          "seen in its place. Put it in the main scene and pick this\n"
                                                          "area under Area.");
    else
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Outside any group: stands for all the static models of\n"
                                                         "the scene. Drag it into a group, or pick an Area.");
  }
  ImGui::Separator();
  if (far.bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: does nothing yet");
  else if (engine.editing().isFarModelStale(entity))
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: the models changed");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked%s", far.shown ? " (shown now)" : "");
  ImGui::BeginDisabled(engine.editing().isTesting() || engine.editing().isBakingFarModel());
  if (ImGui::Button(engine.editing().isBakingFarModel() ? "Baking...###bakefar" : "Bake Far Model###bakefar"))
    engine.editing().startFarModelBake(entity);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Makes one simple model out of all of them; again when they change. Save the scene to keep it.");
}

// The Lightmap section of the Properties panel
void EditorUISystem::drawLightmap(Engine &engine, Entity entity, Lightmap &lightmap) {
  ImGui::DragFloat("Texels per unit", &lightmap.texelsPerUnit, 0.05f, 0.1f, 64.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Resolution. Twice as much shows shadows twice as fine, and takes 4 times the memory and the time.");
  ImGui::DragInt("Samples", &lightmap.samples, 2.0f, 16, 4096);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Light paths per texel: more is smoother and takes longer");
  ImGui::DragInt("Bounces", &lightmap.bounces, 0.05f, 1, 8);
  ImGui::DragFloat("Intensity##lightmap", &lightmap.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  drawBakedStatus(engine, entity, lightmap.bakedPath);
}

// The Joint section of the Properties panel
void EditorUISystem::drawJoint(Engine &engine, Entity entity, Joint &joint) {
  auto &componentManager = engine.getComponentManager();
  int type = static_cast<int>(joint.type);
  ImGui::Combo("Type##joint", &type, "Hinge\0Fixed\0Distance\0Slider\0Configurable\0");
  joint.type = static_cast<JointType>(type);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Hinge: turns about an axis (door, wheel). Slider: moves along an axis (drawer, elevator).\n"
        "Fixed: welded in the current pose. Distance: keeps two points apart (rod, rope, bungee).\n"
        "Configurable: each of the six degrees of freedom locked, limited or free (a ball joint, a shoulder).");

  // The target: the world, or an entity with a body, picked by name
  const std::string shown = joint.target.empty() ? "World" : joint.target;
  if (ImGui::BeginCombo("Target##joint", shown.c_str())) {
    if (ImGui::Selectable("World", joint.target.empty()))
      joint.target.clear();
    componentManager.forEachComponent<RigidBody>([&](Entity candidate, RigidBody &) {
      const Name *name = componentManager.tryGet<Name>(candidate);
      if (candidate != entity && name && !name->name.empty() &&
          ImGui::Selectable((name->name + "##" + std::to_string(candidate)).c_str(), name->name == joint.target))
        joint.target = name->name;
    });
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("What it is joined to: the world (a fixed point) or another entity with a Rigid Body, by name.\n"
                      "The joint holds this entity's body, so it is normally a dynamic one.");

  ImGui::DragFloat3("Anchor##joint", &joint.anchor.x, 0.02f, -100.0f, 100.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The pivot (or attach point), in this entity's own space: a unit box has its faces at +-0.5.\n"
                      "Scaled with the entity.");
  // Edit in viewport: handles over the scene replace the entity's gizmo (editor/jointEditor.cpp); not while playing
  ImGui::BeginDisabled(engine.editing().isTesting());
  if (ImGui::Checkbox("Edit in viewport##joint", &m_jointEdit) && m_jointEdit)
    m_offsetHandle = OffsetHandle::None;
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(engine.editing().isTesting()
                          ? "Works while editing: stop the game first"
                          : "Replaces the entity's gizmo with handles on the joint: a move handle on the\n"
                            "anchor (or the target anchor, see the picker below) and a rotate handle that\n"
                            "sets a hinge's or slider's axis, or turns a configurable joint's frame.\n"
                            "Each drag is one undo step.");
  if (m_jointEdit && !engine.editing().isTesting()) {
    const bool configurable = joint.type == JointType::Configurable;
    const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider || configurable;
    if ((m_jointHandle == JointHandle::TargetAnchor && joint.type != JointType::Distance) ||
        (m_jointHandle == JointHandle::Axis && !moves))
      m_jointHandle = JointHandle::Anchor;
    int handle = static_cast<int>(m_jointHandle);
    ImGui::RadioButton("Anchor##jointHandle", &handle, 0);
    if (joint.type == JointType::Distance) {
      ImGui::SameLine();
      ImGui::RadioButton("Target anchor##jointHandle", &handle, 1);
    }
    if (moves) {
      ImGui::SameLine();
      ImGui::RadioButton(configurable ? "Frame##jointHandle" : "Axis##jointHandle", &handle, 2);
    }
    m_jointHandle = static_cast<JointHandle>(handle);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Which handle the viewport shows: Anchor (move the pivot), Target anchor (the other end of a\n"
          "distance joint, or the world point when the target is World), Axis (rotate the hinge or slider)\n"
          "or Frame (turn a configurable joint's X, cyan, and Y, magenta, together)");
  }
  if (joint.type == JointType::Distance) {
    ImGui::DragFloat3("Target anchor##joint", &joint.targetAnchor.x, 0.02f, -1000.0f, 1000.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The other end: in the target's own space, or a point in the world when the target is World");
    ImGui::DragFloat("Min distance##joint", &joint.minDistance, 0.02f, 0.0f, 1000.0f, "%.2f");
    ImGui::DragFloat("Max distance##joint", &joint.maxDistance, 0.02f, 0.0f, 1000.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Both 0: the distance the points are at when the joint is built. Equal: a rod; min 0: a rope.");
  }
  const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider;
  if (moves) {
    ImGui::DragFloat3("Axis##joint", &joint.axis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The hinge's turning axis or the slider's direction, in this entity's own space");
    const bool hinge = joint.type == JointType::Hinge;
    ImGui::Checkbox("Limits##joint", &joint.limits);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Stops at min and max, measured from the pose the joint is built in (when the scene loads or\n"
                        "the joint changes)");
    if (joint.limits) {
      ImGui::DragFloat("Min##joint", &joint.min, hinge ? 1.0f : 0.02f, hinge ? -180.0f : -1000.0f, 0.0f,
                       hinge ? "%.0f deg" : "%.2f");
      ImGui::DragFloat("Max##joint", &joint.max, hinge ? 1.0f : 0.02f, 0.0f, hinge ? 180.0f : 1000.0f,
                       hinge ? "%.0f deg" : "%.2f");
    }
    int motor = static_cast<int>(joint.motor);
    ImGui::Combo("Motor##joint", &motor, "Off\0Velocity\0Position\0");
    joint.motor = static_cast<JointMotor>(motor);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Velocity: keeps a speed up. Position: goes to a target and holds it like a spring\n"
                        "(a door that swings back shut: Position, target 0, a low frequency).");
    if (joint.motor == JointMotor::Velocity)
      ImGui::DragFloat("Speed##joint", &joint.motorSpeed, hinge ? 1.0f : 0.05f, -10000.0f, 10000.0f,
                       hinge ? "%.1f deg/s" : "%.2f /s");
    if (joint.motor == JointMotor::Position)
      ImGui::DragFloat("Target pose##joint", &joint.motorTarget, hinge ? 1.0f : 0.02f, -10000.0f, 10000.0f,
                       hinge ? "%.1f deg" : "%.2f");
    if (joint.motor != JointMotor::Off) {
      ImGui::DragFloat("Max force##joint", &joint.maxMotorForce, 100.0f, 0.0f, 1.0e9f, hinge ? "%.0f N*m" : "%.0f N");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The most the motor pushes. Finite so that a motor blocked by something stalls instead of\n"
                          "forcing its way through (a wall turned into a pillar stops there).");
    }
  }
  if ((moves && joint.motor == JointMotor::Position) || joint.type == JointType::Distance) {
    ImGui::DragFloat("Spring frequency##joint", &joint.springFrequency, 0.05f, 0.0f, 30.0f,
                     joint.springFrequency > 0.0f ? "%.2f Hz" : (moves ? "stiff (10 Hz)" : "hard"));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(moves ? "How stiffly the position motor pulls to its target; low values make a soft door that\n"
                                "gives way to pushes"
                              : "0: hard limits. Above 0 the limits are a spring: a rope that stretches, a bungee.");
    ImGui::DragFloat("Spring damping##joint", &joint.springDamping, 0.01f, 0.0f, 2.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("0 keeps oscillating, 1 settles without overshoot");
  }
  if (joint.type == JointType::Configurable) {
    ImGui::DragFloat3("Axis (X)##joint", &joint.axis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    ImGui::DragFloat3("Secondary axis (Y)##joint", &joint.secondaryAxis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "The joint's frame, in this entity's own space: X along Axis, Y along this (made perpendicular),\n"
          "Z their cross. Turning about X is a twist, about Y and Z a swing.");
    const char *const modes = "Locked\0Limited\0Free\0";
    const char *const names[3] = {"X", "Y", "Z"};
    JointAxis *linear[3] = {&joint.linearX, &joint.linearY, &joint.linearZ};
    JointAxis *angular[3] = {&joint.angularX, &joint.angularY, &joint.angularZ};
    ImGui::SeparatorText("Position");
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i);
      int mode = static_cast<int>(*linear[i]);
      ImGui::SetNextItemWidth(ui(90.0f));
      ImGui::Combo((std::string("Move ") + names[i] + "##joint").c_str(), &mode, modes);
      *linear[i] = static_cast<JointAxis>(mode);
      if (*linear[i] == JointAxis::Limited) {
        ImGui::SameLine();
        float range[2] = {joint.linearMin[i], joint.linearMax[i]};
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::DragFloat2("##linearRange", range, 0.02f, -1000.0f, 1000.0f, "%.2f")) {
          joint.linearMin[i] = std::min(range[0], 0.0f);
          joint.linearMax[i] = std::max(range[1], 0.0f);
        }
      }
      ImGui::PopID();
    }
    ImGui::SeparatorText("Rotation");
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i + 3);
      int mode = static_cast<int>(*angular[i]);
      ImGui::SetNextItemWidth(ui(90.0f));
      ImGui::Combo((std::string(i == 0 ? "Twist " : "Swing ") + names[i] + "##joint").c_str(), &mode, modes);
      *angular[i] = static_cast<JointAxis>(mode);
      if (*angular[i] == JointAxis::Limited) {
        ImGui::SameLine();
        float range[2] = {joint.angularMin[i], joint.angularMax[i]};
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::DragFloat2("##angularRange", range, 1.0f, -180.0f, 180.0f, "%.0f deg")) {
          joint.angularMin[i] = std::clamp(range[0], -180.0f, 0.0f);
          joint.angularMax[i] = std::clamp(range[1], 0.0f, 180.0f);
        }
      }
      ImGui::PopID();
    }
    ImGui::DragFloat("Spring frequency##joint", &joint.springFrequency, 0.05f, 0.0f, 30.0f,
                     joint.springFrequency > 0.0f ? "%.2f Hz" : "hard");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("0: hard position limits. Above 0 they are a spring (rotation limits stay hard).");
    if (joint.springFrequency > 0.0f)
      ImGui::DragFloat("Spring damping##joint", &joint.springDamping, 0.01f, 0.0f, 2.0f, "%.2f");
  }
  ImGui::Checkbox("Collide connected##joint", &joint.collideConnected);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Whether the two joined bodies collide with each other (off: a door and its frame ignore each other)");
  ImGui::DragFloat("Break force##joint", &joint.breakForce, 50.0f, 0.0f, 1.0e9f,
                   joint.breakForce > 0.0f ? "%.0f N" : "never");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Past this force in one physics step the joint breaks for good (the script hears onJointBroken).\n"
        "0: never. A body of 1 kg resting on a joint pulls about 10 N; a hard hit pulls far more for a step.");
  ImGui::DragFloat("Break torque##joint", &joint.breakTorque, 50.0f, 0.0f, 1.0e9f,
                   joint.breakTorque > 0.0f ? "%.0f N*m" : "never");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Past this force or torque in one physics step the joint breaks for good (the script hears\n"
                      "onJointBroken). 0: never. A body of 1 kg resting on a joint pulls about 10 N.");

  ImGui::Separator();
  if (!componentManager.has<RigidBody>(entity)) {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Needs a Rigid Body on this entity");
  } else if (engine.getSystemManager().getSystem<PhysicsSystem>().isJointBroken(entity)) {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Broken");
    ImGui::SameLine();
    if (ImGui::SmallButton("Rebuild##joint"))
      engine.getSystemManager().getSystem<PhysicsSystem>().forgetJointBreak(entity);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Joins the bodies again where they are now (so does a change to the joint's type, target,\n"
                        "anchor, axes or limits, or setJoint from a script)");
  } else if (engine.getSystemManager().getSystem<PhysicsSystem>().isJointBuilt(entity)) {
    if (joint.type == JointType::Hinge)
      ImGui::TextDisabled("Angle: %.1f deg",
                          engine.getSystemManager().getSystem<PhysicsSystem>().getJointAngle(entity));
    else if (joint.type == JointType::Slider)
      ImGui::TextDisabled("Position: %.2f",
                          engine.getSystemManager().getSystem<PhysicsSystem>().getJointPosition(entity));
    else
      ImGui::TextDisabled("Built");
  } else {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not built: %s",
                       joint.target.empty() ? "waiting for the bodies"
                                            : "the target needs to exist and have a Rigid Body");
  }
}

// Returns true if the component was removed (caller should set earlyOut).
bool EditorUISystem::renderCameraInspector(Entity entity, SystemManager &systemManager,
                                           ComponentManager &componentManager, ResourceSystem & /*resourceSystem*/,
                                           SDL_Window * /*window*/) {

  if (!ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  auto &camSys = systemManager.getSystem<CameraSystem>();
  if (ImGui::SmallButton("Remove##ce")) {
    if (camSys.getActiveCamera() == entity) {
      camSys.removeActiveCamera();
    }
    componentManager.removeComponent<Camera>(entity);
    return true;
  }

  ImGui::Separator();
  auto &cam = componentManager.get<Camera>(entity);

  bool camToogle = (camSys.getActiveCamera() == entity);

  ImGui::Checkbox("Active##ce", &camToogle);
  ImGui::SameLine();
  ImGui::Checkbox("Relative to Transform##ce", &cam.isRelative);
  ImGui::DragFloat3("Position##ce", &cam.position.x, 0.1f);
  // The editor sees through a view of its own once it is flown (CameraSystem::movableView)
  if (ImGui::Button("Align with view##ce"))
    camSys.alignWithView(entity);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Puts this camera where the editor sees from now, looking the same way.\n"
                      "A Camera Rig that follows something places it again when the game runs.");
  ImGui::SameLine();
  if (ImGui::Button("Look through##ce"))
    camSys.lookThrough(entity);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The editor sees what this camera sees, until it flies away from there");
  ImGui::DragFloat("FOV##ce", &cam.fov, 0.5f, 20.0f, 120.0f);
  ImGui::DragFloat("View distance##ce", &cam.viewDistance, 1.0f, 1.0f, 20000.0f, "%.0f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far the camera sees; nothing further is drawn");
  ImGui::DragFloat("Shadow distance##ce", &cam.shadowDistance, 1.0f, 1.0f, 2000.0f, "%.0f",
                   ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far the sun's shadows go: farther is less sharp up close");
  ImGui::DragFloat("Move speed##ce", &cam.moveSpeed, 0.1f, 0.5f, 50.0f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Of the free camera, when the game is flown through (Settings > Camera).\n"
                      "The editor's own is in Settings > Camera > Editor view.");
  ImGui::DragFloat("Sensitivity##ce", &cam.mouseSensitivity, 0.05f, 0.1f, 5.0f);
  ImGui::DragFloat("Yaw##ce", &cam.yaw, 0.5f);
  ImGui::DragFloat("Pitch##ce", &cam.pitch, 0.5f, -89.0f, 89.0f);

  if (camToogle) {
    camSys.setActiveCamera(entity);
  } else if (camSys.getActiveCamera() == entity) {
    camSys.removeActiveCamera();
  }

  return false;
}

// Returns true if the component was removed (caller should set earlyOut).
bool EditorUISystem::renderParticleInspector(Engine &engine, Entity entity, ComponentManager &componentManager) {
  if (!ImGui::CollapsingHeader("Particle Emitter", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  if (ImGui::SmallButton("Remove##pe")) {
    componentManager.removeComponent<ParticleEmitter>(entity);
    return true;
  }

  ImGui::Separator();
  auto &p = componentManager.get<ParticleEmitter>(entity);

  ImGui::Checkbox("Active##pe", &p.active);
  ImGui::SameLine();
  ImGui::Checkbox("Additive Blend##pe", &p.additiveBlending);

  ImGui::DragFloat("Emit Rate", &p.emitRate, 1.0f, 1.0f, 10000.0f);
  ImGui::DragFloat("Lifetime", &p.particleLifetime, 0.1f, 0.1f, 100.0f);
  ImGui::DragInt("Max Particles", &p.maxParticles, 1, 10, 50000);
  ImGui::Separator();

  ImGui::Text("Motion");
  int shape = static_cast<int>(p.emissionShape);
  if (ImGui::Combo("Emitter Shape##pe", &shape, "Cone\0Sphere\0Box\0Ring\0")) {
    p.emissionShape = static_cast<EmissionShape>(shape);
  }

  if (p.emissionShape == EmissionShape::Sphere) {
    ImGui::DragFloat("Sphere Radius##pe", &p.sphereRadius, 0.05f, 0.0f, 100.0f);
    ImGui::Checkbox("Surface Only##pe", &p.sphereSurfaceOnly);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Particles start on the sphere's surface instead of inside it");
  } else if (p.emissionShape == EmissionShape::Box) {
    ImGui::DragFloat3("Box Half Extents##pe", &p.boxHalfExtents.x, 0.05f, 0.0f, 100.0f);
  } else if (p.emissionShape == EmissionShape::Ring) {
    ImGui::DragFloat("Inner Radius##pe", &p.ringInnerRadius, 0.05f, 0.0f, 100.0f);
    ImGui::DragFloat("Outer Radius##pe", &p.ringOuterRadius, 0.05f, 0.0f, 100.0f);
    ImGui::DragFloat("Ring Thickness##pe", &p.ringThickness, 0.01f, 0.0f, 100.0f);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Half of the ring's height");
  }

  ImGui::DragFloat("Speed", &p.speed, 0.1f, 0.0f, 100.0f);
  ImGui::DragFloat("Speed Variance", &p.speedVariance, 0.1f, 0.0f, 50.0f);

  // Of a sphere and a ring they leave outward
  if (p.emissionShape == EmissionShape::Cone || p.emissionShape == EmissionShape::Box) {
    ImGui::DragFloat3("Direction##pe", &p.emitDirection.x, 0.01f);
    ImGui::DragFloat("Spread", &p.spread, 0.01f, 0.0f, 10.0f);
  }

  ImGui::DragFloat3("Offset##pe", &p.offset.x, 0.05f);
  drawOffsetHandlePicker(engine, componentManager, OffsetHandleOwner::Emitter);
  ImGui::DragFloat3("Gravity##pe", &p.gravity.x, 0.05f);
  ImGui::Checkbox("Emit Tangentially##pe", &p.emitTangentially);
  ImGui::DragFloat("Tangent Variance##pe", &p.tangentVariance, 0.01f, 0.0f, 10.0f);
  ImGui::DragFloat("Friction##pe", &p.friction, 0.01f, 0.0f, 5.0f);
  ImGui::Separator();

  ImGui::Text("Appearance");
  ImGui::DragFloat("Size##pe", &p.size, 0.01f, 0.01f, 10.0f);
  ImGui::DragFloat("Size Decay", &p.sizeDecay, 0.1f, 0.0f, 20.0f);
  ImGui::ColorEdit4("Start Color", &p.startColor.x);
  ImGui::ColorEdit4("End Color", &p.endColor.x);
  ImGui::Checkbox("Distance-Based Color##pe", &p.distBasedColor);
  ImGui::DragFloat("Color Radius##pe", &p.colorRadius, 1.0f, 0.1f, 500.0f);
  ImGui::Separator();

  ImGui::Text("Attraction");
  ImGui::Checkbox("Attract Mode##pe", &p.attractMode);
  ImGui::SameLine();
  ImGui::Checkbox("Attract Point Relative##pe", &p.attractPointRelative);
  ImGui::Checkbox("Enable Recycling##pe", &p.enableRecycling);
  ImGui::DragFloat3("Attract Point##pe", &p.attractPoint.x, 0.1f);
  ImGui::DragFloat("Attract Strength##pe", &p.attractStrength, 0.05f, 0.0f, 100.0f);
  ImGui::DragFloat("Tangent Strength##pe", &p.tangentStrength, 0.050f, 0.0f, 100.0f);
  ImGui::DragFloat("Reset Radius##pe", &p.resetRadius, 0.1f, 0.0f, 500.0f);
  ImGui::Separator();

  int alive = static_cast<int>(p.particles.size());
  ImGui::Text("Alive: %d / %d", alive, p.maxParticles);
  ImGui::ProgressBar(p.maxParticles > 0 ? static_cast<float>(alive) / static_cast<float>(p.maxParticles) : 0.0f);

  return false;
}
