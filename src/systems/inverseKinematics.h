#pragma once
// Inverse kinematics on bare positions and rotations (no skeleton, no engine): the AnimationSystem uses these on the
// pose after the animation, for feet that stand on the ground and heads that turn toward something.

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace InverseKinematics {

struct TwoBoneSolution {
  // World-space rotations that turn the two bones: `root` about the root joint, then `mid` about the middle joint
  // (the root's own turn carries the whole limb along first, so a bone's total turn is `mid * root`)
  glm::quat root{1.0f, 0.0f, 0.0f, 0.0f};
  glm::quat mid{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 midPosition{0.0f}, endPosition{0.0f}; // where the middle and the end joints end up
  bool reached = true; // false: the target is farther than the limb is long, and the limb is stretched straight at it
};

// An analytic two-bone solver (a leg or an arm): the limb root -> mid -> end is bent so that `end` meets `target`.
// `bendHint` is the direction the middle joint bends toward (a knee points forward): the joint is put on the side of the
// root-target line that it points to; a hint along that line or a zero one keeps the side the limb is bent to now
// (and, when it is straight, an arbitrary one). A target the limb cannot reach clamps to the straight limb pointing at
// it; one too close to fold the limb to leaves it folded as far as its bones allow.
TwoBoneSolution solveTwoBone(const glm::vec3 &root, const glm::vec3 &mid, const glm::vec3 &end, const glm::vec3 &target,
                             const glm::vec3 &bendHint);

// The shortest rotation taking direction `from` to direction `to` (neither needs to be normalized)
glm::quat rotationBetween(const glm::vec3 &from, const glm::vec3 &to);
// The angle of a rotation, in degrees, 0 to 180
float angleOf(const glm::quat &rotation);
// `rotation` with its angle held to `maxDegrees`
glm::quat limitAngle(const glm::quat &rotation, float maxDegrees);

// The turn, about the bone's own position, that points a bone's `forward` (its facing now, in the same space as
// `toTarget`) toward `toTarget`: all of it for weight 1, none for 0, never more than maxDegrees
glm::quat lookAtTurn(const glm::vec3 &forward, const glm::vec3 &toTarget, float weight, float maxDegrees);

// A ground normal as a tilt from straight up, held to maxDegrees (what a foot may lean to a slope)
glm::quat groundTilt(const glm::vec3 &up, const glm::vec3 &normal, float maxDegrees);

// How far a value that is chased at `rate` per second gets in `deltaTime`: 1 - e^(-rate * dt), frame rate independent
float smoothingFactor(float rate, float deltaTime);

} // namespace InverseKinematics

// What an entity's look-at is asked to do (Engine::lookAt, entity:lookAt)
struct LookAtOptions {
  float weight = 1.0f;     // 0 to 1: how much of the turn it takes
  float maxAngle = 70.0f;  // degrees the bones may turn in all, away from where the animation has them
  float speed = 8.0f;      // how fast it follows (1/s): the turn is eased in, and out when it is cleared
  // The bones that turn, by name, root first; the turn is shared between them. Empty: the humanoid's chest and head.
  std::vector<std::string> bones;
  glm::vec3 offset{0.0f};  // added to the target (to aim at an entity's head, not its feet)
};
