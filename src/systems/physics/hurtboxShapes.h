#pragma once
// The hurtbox of each bone of an animated model (see components/hurtboxes.h), at rest and fitted to its mesh. Pure
// data, like the ragdoll's description; the RagdollSystem places them in the pose.
//
// A humanoid has one per bone of its ragdoll description. Any other skeleton (an animal, a tentacle) has one per joint
// that moves enough of the mesh; the small ones (fingers, ears) go with the joint above them.

#include "rendering/resources/mesh.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

struct HurtboxBone;
struct Hurtboxes;
struct RagdollDescription;

struct HurtboxShape {
  int node = -1;   // in the skeleton
  int parent = -1; // index in the list of the one it hangs from; -1 for none
  std::string name;
  glm::vec3 start{0.0f}, tip{0.0f}; // the segment's ends, in the node's own space, model units
  glm::vec3 axis{0.0f, 1.0f, 0.0f}; // from start to tip, unit; what a ball (start == tip) would grow along
  float radius = 0.03f;
  bool fitted = false; // to the mesh (false: the ragdoll's capsule, for a bone with too few vertices)
};

// A capsule around points: along `axis` from `origin`, its line moved by `center` (across the axis), its segment from
// `start` to `end`. It holds 95 % of the points across, and all but the outermost 1 % at each end.
struct FittedCapsule {
  glm::vec3 center{0.0f};
  float start = 0.0f, end = 0.0f, radius = 0.0f;
};
constexpr size_t kMinFitPoints = 8; // fewer say nothing about a bone's shape
FittedCapsule fitCapsule(const std::vector<glm::vec3> &points, const glm::vec3 &origin, const glm::vec3 &axis);

std::vector<HurtboxShape> hurtboxShapes(const RagdollDescription &humanoid);
std::vector<HurtboxShape> hurtboxShapes(const MeshAnimation &animation);

// The shape with what the component says of it: a capsule set by hand, and the scale of all. A shape set by hand that
// is not finite is left out (the fitted one stands).
HurtboxShape withSettings(HurtboxShape shape, const Hurtboxes &settings);

// The bone's pair on the other side of the body, by name: the same but for the side ("upperarm.l", "LeftArm",
// "Bip001 L Thigh", "ThighL")
struct HurtboxTwin {
  int index = -1;    // in the list; -1 for none
  bool left = false; // whether the bone asked about is the left one
};
HurtboxTwin hurtboxTwin(const std::vector<HurtboxShape> &shapes, const std::string &bone);
// What the pair of `bone` is to have for the two to be alike: on or off, and the capsule set by hand seen in a mirror
// across the skeleton at rest (or the fitted one). Nothing without a pair.
std::optional<HurtboxBone> mirroredHurtbox(const Skeleton &skeleton, const std::vector<HurtboxShape> &shapes,
                                           const Hurtboxes &settings, const std::string &bone);
