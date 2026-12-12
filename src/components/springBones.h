#pragma once
// Spring bones (README, "Spring bones"): secondary motion for capes, hair, ropes, tails and banners.
// Each chain hangs from a root bone and simulates all skeleton nodes below it in world space after the animation,
// pushed out of the component's own sphere and capsule colliders.

#include <glm/glm.hpp>
#include <string>
#include <vector>

// A sphere (tail == offset) or a capsule (offset to tail) on a bone of the same skeleton, in that bone's space, in
// the model's units. The bone's scale is not applied to the radius; the entity's scale is.
struct SpringCollider {
  std::string bone;
  glm::vec3 offset{0.0f};
  glm::vec3 tail{0.0f};
  float radius = 0.1f;

  bool operator==(const SpringCollider &other) const {
    return bone == other.bone && offset == other.offset && tail == other.tail && radius == other.radius;
  }
  bool operator!=(const SpringCollider &other) const { return !(*this == other); }
};

// A chain: `root` and every skeleton node below it swing. The root itself stays as the animation poses it; only its
// descendants are simulated (the root is where the chain hangs from, e.g. the cape's top bone under the chest).
struct SpringChain {
  std::string root;
  float stiffness = 1.0f;          // how strongly each bone returns to its animated direction (0: none, a rope)
  float drag = 0.4f;               // 0..1: how much of the velocity is lost each step (1: no swing at all)
  glm::vec3 gravity{0, -1, 0};     // world direction times strength, as VRM: added to each step's motion times the step
  float radius = 0.02f;            // the bones' own thickness against the colliders, in the model's units
  bool enabled = true;

  bool operator==(const SpringChain &other) const {
    return root == other.root && stiffness == other.stiffness && drag == other.drag && gravity == other.gravity &&
           radius == other.radius && enabled == other.enabled;
  }
  bool operator!=(const SpringChain &other) const { return !(*this == other); }
};

struct SpringBones {
  std::vector<SpringChain> chains;
  std::vector<SpringCollider> colliders; // shared by every chain
  // 0..1: blend of the simulated pose over the animated one, joint by joint in local space like an animation layer
  // (each bone turns that part of the way from its animated rotation toward its simulated one; the tip is not
  // placed on the straight line between the two poses)
  float weight = 1.0f;
};
