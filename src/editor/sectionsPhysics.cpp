// The Properties panel's fields for bodies, characters, agents, hitboxes and spring bones.

#include "editor/componentSections.h"

#include "components/characterController.h"
#include "components/collision.h"
#include "components/hitbox.h"
#include "components/model.h"
#include "components/navAgent.h"
#include "components/rigidBody.h"
#include "components/springBones.h"
#include "engine/engine.h"
#include "systems/scene/navigationSystem.h"

#include <algorithm>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <string>
#include <vector>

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
} // namespace

void ComponentSections::draw(RigidBody &component, const CollisionLayers &layers) {
  // Edited on a copy: the body is rebuilt when its settings change, so not on every drag step's write
  RigidBody body = component;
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
  layerCombo("Layer##body", body.layer, layers);
  component = body;
}

void ComponentSections::draw(Collision &col, const CollisionLayers &layers) {
  ImGui::Checkbox("Static", &col.isStatic);
  layerCombo("Layer##col", col.layer, layers);
  ImGui::DragFloat3("Min##col", &col.min.x, 0.05f);
  ImGui::DragFloat3("Max##col", &col.max.x, 0.05f);
}

void ComponentSections::draw(CharacterController &character, const CollisionLayers &layers) {
  ImGui::DragFloat("Radius##character", &character.radius, 0.01f, 0.05f, 5.0f, "%.2f");
  ImGui::DragFloat("Height##character", &character.height, 0.01f, 0.1f, 10.0f, "%.2f");
  ImGui::SliderFloat("Max slope##character", &character.maxSlope, 0.0f, 89.0f, "%.0f deg");
  ImGui::DragFloat("Step height##character", &character.stepHeight, 0.01f, 0.0f, 2.0f, "%.2f");
  layerCombo("Layer##character", character.layer, layers);
  ImGui::Text("On ground: %s   speed: %.2f", character.onGround ? "yes" : "no", glm::length(character.velocity));
}

void ComponentSections::draw(NavAgent &agent, Engine &engine, Entity entity) {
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
  const AgentState state = engine.getSystemManager().getSystem<NavigationSystem>().agentState(entity);
  ImGui::Text("State: %s", state == AgentState::Moving        ? "moving"
                           : state == AgentState::Arrived     ? "arrived"
                           : state == AgentState::Unreachable ? "unreachable"
                                                              : "idle");
  if (!engine.getComponentManager().has<CharacterController>(entity))
    ImGui::TextDisabled("Without a Character Controller the Transform is at its feet.");
}

void ComponentSections::draw(Hitbox &hitbox, Engine &engine, Entity entity) {
  bool edited = ImGui::DragFloat3("Start##hitbox", &hitbox.start.x, 0.005f);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Base of the blade capsule, in this entity's own space (scaled by its Transform)");
  edited |= ImGui::DragFloat3("Tip##hitbox", &hitbox.tip.x, 0.005f);
  edited |= ImGui::DragFloat("Radius##hitbox", &hitbox.radius, 0.002f, 0.001f, 100.0f, "%.3f");
  hitbox.radius = std::max(hitbox.radius, 0.001f);
  if (engine.getComponentManager().has<Model>(entity)) {
    if (ImGui::Button("Fit to model##hitbox"))
      engine.entity(entity).fitHitbox();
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
    for (const std::string &name : engine.physics().layers().names()) {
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

void ComponentSections::draw(SpringBones &springs, Engine &engine, Entity entity) {
  const std::vector<std::string> bones = engine.entity(entity).bones();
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
