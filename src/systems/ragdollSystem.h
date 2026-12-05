#pragma once
// Ragdolls (README, "Ragdoll"): a character that goes limp and falls by physics. Turning one on makes a jointed capsule
// per bone (ragdollDescription.h, PhysicsSystem::createRagdoll) at the pose the character has now, moving as it moves;
// the CharacterController steps out of the physics world, the animation stops posing the bones that have a body, and
// each frame the skeleton follows the bodies. Turning it off blends the pose back to the animation, with the character
// standing where the hips ended. Nothing of it is saved: it is a runtime state.

#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/ragdollDescription.h"
#include "systems/ragdollOptions.h"
#include <glm/glm.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <optional>
#include <unordered_map>
#include <vector>

class AnimationSystem;
class PhysicsSystem;
class ResourceSystem;
class TransformSystem;
class CollisionLayers;

class RagdollSystem : public BaseSystem {
public:
  RagdollSystem(ComponentManager &componentManager, ResourceSystem &resourceSystem, PhysicsSystem &physics,
                AnimationSystem &animation, TransformSystem &transforms)
      : m_components(componentManager), m_resources(resourceSystem), m_physics(physics), m_animation(animation),
        m_transforms(transforms) {}

  // Turns the ragdoll of `entity`'s model on or off. `entity` is the animated model, the character that has the
  // CharacterController, or a parent of either. False (and a warning) when there is no skinned humanoid model to be
  // made limp.
  bool set(Entity entity, bool on, const RagdollOptions &options);
  // Whether the physical ragdoll is there (not while the pose is blending back)
  bool isRagdoll(Entity entity) const;

  // Before physics: the character follows its hips, blends advance, ragdolls of gone entities are dropped
  void update(float deltaTime);
  // After the transforms, before the animation: hands the bodies' pose to the AnimationSystem
  void pose();

  // The ragdolls that exist, blending back ones included, and the id of the entity's in PhysicsSystem (0: none)
  size_t count() const { return m_ragdolls.size(); }
  int physicsId(Entity entity) const;
  // The entity's pieces in the world (frames of the bodies), for tests and the editor; the description it is made from
  const RagdollDescription *description(Entity entity) const;

  // The entity itself when it has a skinned model, else the first of its descendants that has one; -1 for none
  Entity animatedModelOf(Entity entity) const;

  // The ragdoll editor (editor/ragdollEditor.cpp). By model mesh: the description the ragdolls use now (the file's
  // overrides, or the ones set in memory), the overrides in effect (the
  // file's content until they are set), and their path in assets/ragdolls.
  std::shared_ptr<const RagdollDescription> descriptionOf(uint32_t meshHandle);
  nlohmann::json overridesOf(uint32_t meshHandle);
  std::string overridesPath(uint32_t meshHandle) const;
  // Replaces the overrides in effect (and the description new ragdolls use); the file is not touched
  void setOverrides(uint32_t meshHandle, const nlohmann::json &overrides);
  // Forgets the overrides set in memory: the next use reads the file again (Revert)
  void reloadOverrides(uint32_t meshHandle);
  // Writes the overrides to the model's file; false with the reason in `error` when it cannot be written
  bool saveOverrides(uint32_t meshHandle, const nlohmann::json &overrides, std::string *error = nullptr);
  // The models that are limp now, and the frames of a limp model's bodies (false when it is not limp)
  std::vector<Entity> limpModels() const;
  bool bodyFrames(Entity model, std::vector<glm::mat4> &frames) const;

private:
  struct Ragdoll {
    Entity model = -1, character = -1, followed = -1;
    uint32_t mesh = 0;
    int physics = 0; // 0 while it is only blending back
    std::shared_ptr<const RagdollDescription> description;
    glm::vec3 hipsOffset{0.0f}; // the hips relative to the followed entity when it started, kept
    // Blending back: the pose it was in (model space, per node, nodes of bones flagged) and how far the blend is
    std::vector<glm::mat4> snapshot;
    std::vector<uint8_t> active;
    float blendTime = 0.0f, blendDuration = 0.0f;
  };
  ComponentManager &m_components;
  ResourceSystem &m_resources;
  PhysicsSystem &m_physics;
  AnimationSystem &m_animation;
  TransformSystem &m_transforms;
  std::unordered_map<Entity, Ragdoll> m_ragdolls; // by model entity
  std::unordered_map<uint32_t, std::shared_ptr<const RagdollDescription>> m_descriptions; // by mesh handle
  std::unordered_map<uint32_t, nlohmann::json> m_overrides;                                // by mesh handle

  Entity characterOf(Entity model) const;
  Ragdoll *find(Entity entity);
  const Ragdoll *find(Entity entity) const;
  std::shared_ptr<const RagdollDescription> describe(uint32_t meshHandle);
  void drop(Entity model, bool restoreCharacter);
  bool turnOn(Entity model, const RagdollOptions &options);
  void turnOff(Entity model, const RagdollOptions &options);
};
