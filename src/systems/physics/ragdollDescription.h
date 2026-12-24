#pragma once
// What a ragdoll is made of, worked out from a skeleton: a capsule per bone of the main chain with the joint that holds
// it to the bone above. Pure data (no physics, no engine), so it can be looked at and tested on its own; the
// RagdollSystem turns it into bodies at a pose.
//
// By default everything comes from the skeleton: the bones are found by name (skeletonRoles.h), a bone's capsule runs
// from its joint to the next bone's, its thickness is a share of the model's height by the bone's role, its mass a
// share of 70 kg, and its joint is a swing-twist (shoulders, hips, spine, head) or a hinge (elbows, knees) with limits
// a human has. assets/ragdolls/<name>.json, <name> being the model file's name, changes any of it: see
// docs/characters.md.
//
// Any other skeleton (an animal, a tentacle) has one capsule per hurtbox (hurtboxShapes.h), a little thinner, with a
// share of the mass by its volume and joints that are all alike, since nothing says which one is a knee.

#include "rendering/resources/mesh.h"
#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

struct RagdollBoneDescription {
  enum class Joint { None, SwingTwist, Hinge };
  int node = -1;   // in the skeleton
  int parent = -1; // index in the description's bones of the bone it hangs from; -1 for the root
  std::string name;
  glm::vec3 direction{0.0f, 1.0f, 0.0f}; // along the bone, in the node's own space, unit
  glm::vec3 offset{0.0f}; // where the capsule starts, from the node (its own space, model units); zero in a humanoid
  float length = 0.1f;    // model units, from there to where the next bone starts
  float radius = 0.03f;
  float mass = 1.0f; // kg
  Joint joint = Joint::None;
  // SwingTwist: the cone's half-angles and the twist range, degrees. Hinge: `flexMin` to `flexMax` is the range in
  // degrees from the bone's rest pose; `hingeAxis` is the turning axis in the node's own space.
  float swingNormal = 45.0f, swingPlane = 45.0f, twistMin = -30.0f, twistMax = 30.0f;
  float flexMin = 0.0f, flexMax = 140.0f;
  glm::vec3 hingeAxis{1.0f, 0.0f, 0.0f};

  // The bone's hurtbox (components/hurtboxes.h), apart from its ragdoll capsule, which stays thin so a limp body
  // does not catch on itself: a capsule from `hurtStart` to `hurtEnd` along `direction` (model units from the node),
  // its axis moved by `hurtOffset` (the node's own space, model units), `hurtRadius` thick. Fitted to the mesh around
  // the bone when the model's body points are given (the bone's skin, and rigid pieces hung right on it such as a
  // helmet; not what hangs from a hand slot); else the ragdoll capsule. `hurtScale` is what scaled the radius.
  float hurtStart = 0.0f, hurtEnd = 0.1f, hurtRadius = 0.03f, hurtScale = 1.0f;
  glm::vec3 hurtOffset{0.0f};
  bool hurtFitted = false; // fitted to the mesh (false: the ragdoll capsule)
};

struct RagdollDescription {
  std::vector<RagdollBoneDescription> bones; // parents before their children; the first is the root
  std::string error;                         // why there are no bones
  bool humanoid = false;                     // made from the roles of a person's bones
  float mass = 70.0f;                        // kg, the whole (what the bones' shares of it add up to by default)
  bool feet = true;                          // whether the feet have a capsule
  bool valid() const { return !bones.empty(); }
};

// `boundsMin`/`boundsMax` are the model's, to size the bones by. `overrides` is the content of the model's
// assets/ragdolls file (or null).
// `body`, when given, is the model's vertices at rest (MeshAnimation::bodyPoints), which the hurtboxes are fitted to.
RagdollDescription describeRagdoll(const Skeleton &skeleton, const glm::vec3 &boundsMin, const glm::vec3 &boundsMax,
                                   const nlohmann::json *overrides, const std::vector<BodyPoint> *body = nullptr);

// Of any skeleton: as above for a humanoid, else from the mesh each joint moves
RagdollDescription describeRagdoll(const MeshAnimation &animation, const glm::vec3 &boundsMin,
                                   const glm::vec3 &boundsMax, const nlohmann::json *overrides);
