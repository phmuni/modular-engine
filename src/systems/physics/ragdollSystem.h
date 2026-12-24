#pragma once
// Ragdolls (docs/characters.md, "Ragdoll"): a character that goes limp and falls by physics. Turning one on makes a
// jointed capsule per bone (ragdollDescription.h, PhysicsSystem::createRagdoll) at the pose the character has now,
// moving as it moves; the CharacterController steps out of the physics world, the animation stops posing the bones that
// have a body, and each frame the skeleton follows the bodies. Turning it off blends the pose back to the animation,
// with the character standing where the hips ended. Nothing of it is saved: it is a runtime state.

#include "components/ragdoll.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/physics/hurtboxShapes.h"
#include "systems/physics/ragdollDescription.h"
#include "systems/physics/ragdollOptions.h"
#include <glm/glm.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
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
  // Carries out RagdollSettings::startLimp for the characters that have it and have not gone limp yet (once per
  // component; retried while the model is not ready). Called by the Engine while the game runs.
  void startLimp();
  // The total mass of the entity's ragdoll bodies, with the settings' massScale (0 when there is no ragdoll)
  float massOf(Entity entity) const;
  // The ragdoll file the entity's character uses (RagdollSettings::asset; empty: the model's own)
  std::string assetOf(Entity entity) const;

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
  // `asset` picks the file, as RagdollSettings::asset does: empty for the model's own, else a path under assets/.
  std::shared_ptr<const RagdollDescription> descriptionOf(uint32_t meshHandle, const std::string &asset = {});
  nlohmann::json overridesOf(uint32_t meshHandle, const std::string &asset = {});
  std::string overridesPath(uint32_t meshHandle, const std::string &asset = {}) const;
  // Replaces the overrides in effect (and the description new ragdolls use); the file is not touched
  void setOverrides(uint32_t meshHandle, const nlohmann::json &overrides, const std::string &asset = {});
  // Forgets the overrides set in memory: the next use reads the file again (Revert)
  void reloadOverrides(uint32_t meshHandle, const std::string &asset = {});
  // Writes the overrides to the file; false with the reason in `error` when it cannot be written
  bool saveOverrides(uint32_t meshHandle, const nlohmann::json &overrides, std::string *error = nullptr,
                     const std::string &asset = {});
  // Hurtboxes (components/hurtboxes.h): a capsule per bone where the bones are now (animated or limp), in the world,
  // for weapon sweeps. False when the character (or its model) does not have them, or has every bone off. With
  // `withDisabled`, the bones that are off come too (what the editor draws).
  struct HurtCapsule {
    glm::vec3 a{0.0f}, b{0.0f}; // the segment's ends
    float radius = 0.0f;
    std::string bone;
    bool enabled = true;
  };
  bool usesHurtboxes(Entity entity) const;
  bool anyHurtboxes() const; // any character has them: else sweeps skip looking for them
  bool hurtCapsules(Entity entity, std::vector<HurtCapsule> &capsules, bool withDisabled = false);
  // How far from `center` to look for the characters whose hurtboxes a blade reaching `reach` around it may touch: at
  // least `reach + margin`, and to where a larger model near enough stands
  float hurtboxSearch(const glm::vec3 &center, float reach, float margin) const;
  // The entity that holds the component for `entity` (the character, or its model); -1 for none
  Entity hurtboxOwner(Entity entity) const;
  // The shapes of `entity`'s animated model as they are fitted, before the component's settings; empty without one
  std::vector<HurtboxShape> hurtboxShapesOf(Entity entity);
  // What the pair of one of its bones, on the other side, is to have to be alike (hurtboxShapes.h)
  std::optional<HurtboxBone> mirroredHurtbox(Entity entity, const Hurtboxes &settings, const std::string &bone);
  // From a bone's own space (HurtboxShape's, HurtboxBone's) to the world, in the pose it has now
  std::optional<glm::mat4> hurtboxFrame(Entity entity, const std::string &bone);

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
    float mass = 0.0f; // of the bodies, with the settings' massScale
  };
  ComponentManager &m_components;
  ResourceSystem &m_resources;
  PhysicsSystem &m_physics;
  AnimationSystem &m_animation;
  TransformSystem &m_transforms;
  std::unordered_map<Entity, Ragdoll> m_ragdolls; // by model entity
  // By cacheKey: the model's mesh and the file in use, so characters sharing a model can use different files
  std::unordered_map<std::string, std::shared_ptr<const RagdollDescription>> m_descriptions;
  std::unordered_map<std::string, nlohmann::json> m_overrides;
  std::unordered_map<std::string, std::vector<HurtboxShape>> m_shapes; // hurtboxes, as m_descriptions
  std::unordered_set<std::string> m_refused;                           // descriptions whose error has been said

  Entity characterOf(Entity model) const;
  Entity hurtboxModelOf(Entity entity) const;
  const std::vector<HurtboxShape> &shapesOf(Entity model);
  Ragdoll *find(Entity entity);
  const Ragdoll *find(Entity entity) const;
  const RagdollSettings *settingsOf(Entity model) const;
  std::string cacheKey(uint32_t meshHandle, const std::string &asset) const;
  std::shared_ptr<const RagdollDescription> describe(uint32_t meshHandle, const std::string &asset);
  void drop(Entity model, bool restoreCharacter);
  bool turnOn(Entity model, const RagdollOptions &options);
  void turnOff(Entity model, const RagdollOptions &options);
};
