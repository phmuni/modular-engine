#pragma once
// Hurtboxes (docs/characters.md, "Hurtboxes"): weapons (Hitbox sweeps) hit a capsule on each bone of the entity's
// animated model, posed by the animation or by its limp body, instead of its CharacterController's capsule or its body,
// and the hit says which bone (SweepHit::bone). The capsules are fitted to the mesh around the bones; this holds only
// what differs from that. No physics bodies are made for them: the capsules are tested against the swept blade.
//
// It sits on the character (the entity with the CharacterController) or on its model; the one nearer to the model wins.
// Without a character (an animal with a RigidBody), on the entity that has the body, the model's own or one above it.

#include <glm/glm.hpp>
#include <string>
#include <vector>

// What one bone has of its own
struct HurtboxBone {
  std::string bone;
  bool enabled = true; // off: weapons pass through it (a bone behind a shield, a part that is gone)
  // With `custom`, a capsule set by hand in place of the fitted one: its ends in the bone's own space (as the model
  // file has it, turned and moved with the bone) and its radius, in the model's units
  bool custom = false;
  glm::vec3 start{0.0f};
  glm::vec3 tip{0.0f};
  float radius = 0.1f;
};

struct Hurtboxes {
  float scale = 1.0f; // how thick all of them are, against their fit (or the radius set by hand)
  std::vector<HurtboxBone> bones;

  const HurtboxBone *find(const std::string &bone) const {
    for (const HurtboxBone &own : bones)
      if (own.bone == bone)
        return &own;
    return nullptr;
  }
  // The bone's entry, added when it has none
  HurtboxBone &edit(const std::string &bone) {
    for (HurtboxBone &own : bones)
      if (own.bone == bone)
        return own;
    HurtboxBone &added = bones.emplace_back();
    added.bone = bone;
    return added;
  }
};
