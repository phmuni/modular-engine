#include "systems/animation/inverseKinematics.h"

#include <algorithm>
#include <cmath>

namespace InverseKinematics {
namespace {
constexpr float kEpsilon = 1e-6f;

glm::vec3 anyPerpendicular(const glm::vec3 &v) {
  const glm::vec3 axis = std::abs(v.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
  return glm::normalize(glm::cross(v, axis));
}
} // namespace

glm::quat rotationBetween(const glm::vec3 &from, const glm::vec3 &to) {
  const float lengths = glm::length(from) * glm::length(to);
  if (lengths < kEpsilon)
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  const glm::vec3 a = from / glm::length(from), b = to / glm::length(to);
  const float cosine = glm::clamp(glm::dot(a, b), -1.0f, 1.0f);
  if (cosine > 1.0f - 1e-7f)
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  if (cosine < -1.0f + 1e-7f)
    return glm::angleAxis(glm::pi<float>(), anyPerpendicular(a));
  const glm::vec3 axis = glm::normalize(glm::cross(a, b));
  return glm::angleAxis(std::acos(cosine), axis);
}

float angleOf(const glm::quat &rotation) {
  return glm::degrees(2.0f * std::acos(glm::clamp(std::abs(rotation.w), 0.0f, 1.0f)));
}

glm::quat limitAngle(const glm::quat &rotation, float maxDegrees) {
  const glm::quat q = rotation.w < 0.0f ? -rotation : rotation; // the short way round
  const float angle = angleOf(q);
  if (angle <= maxDegrees || angle < 1e-4f)
    return q;
  return glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), q, std::max(maxDegrees, 0.0f) / angle);
}

glm::quat lookAtTurn(const glm::vec3 &forward, const glm::vec3 &toTarget, float weight, float maxDegrees) {
  const glm::quat full = rotationBetween(forward, toTarget);
  return glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), limitAngle(full, maxDegrees), glm::clamp(weight, 0.0f, 1.0f));
}

glm::quat groundTilt(const glm::vec3 &up, const glm::vec3 &normal, float maxDegrees) {
  return limitAngle(rotationBetween(up, normal), maxDegrees);
}

float smoothingFactor(float rate, float deltaTime) {
  return rate <= 0.0f ? 1.0f : 1.0f - std::exp(-rate * std::max(deltaTime, 0.0f));
}

TwoBoneSolution solveTwoBone(const glm::vec3 &root, const glm::vec3 &mid, const glm::vec3 &end, const glm::vec3 &target,
                             const glm::vec3 &bendHint) {
  TwoBoneSolution solution;
  const float upper = glm::length(mid - root), lower = glm::length(end - mid);
  solution.midPosition = mid;
  solution.endPosition = end;
  if (upper < kEpsilon || lower < kEpsilon)
    return solution;

  glm::vec3 toTarget = target - root;
  float distance = glm::length(toTarget);
  if (distance < kEpsilon) {
    toTarget = end - root; // nothing to aim at: keep the way it points
    distance = glm::length(toTarget);
  }
  const glm::vec3 direction = toTarget / std::max(distance, kEpsilon);
  const float reach = upper + lower;
  solution.reached = distance <= reach + 1e-5f;
  // Fully folded is the other limit: the bones can come no closer than their difference
  const float clamped = glm::clamp(distance, std::abs(upper - lower) + 1e-4f, reach);

  // The side the middle joint goes to: the hint's part across the root-target line, else where it is now
  auto across = [&](const glm::vec3 &v) { return v - direction * glm::dot(v, direction); };
  glm::vec3 side = across(bendHint);
  if (glm::length(side) < 1e-4f)
    side = across(mid - root);
  if (glm::length(side) < 1e-4f)
    side = anyPerpendicular(direction);
  side = glm::normalize(side);

  // The middle joint on the circle of points `upper` from the root and `lower` from the target
  const float along = (upper * upper - lower * lower + clamped * clamped) / (2.0f * clamped);
  const float height = std::sqrt(std::max(upper * upper - along * along, 0.0f));
  solution.midPosition = root + direction * along + side * height;
  solution.endPosition = root + direction * clamped;

  solution.root = rotationBetween(mid - root, solution.midPosition - root);
  // The root's turn has carried the end along: the middle bone turns the rest of the way
  const glm::vec3 carried = solution.root * (end - root) + root;
  solution.mid = rotationBetween(carried - solution.midPosition, solution.endPosition - solution.midPosition);
  return solution;
}

} // namespace InverseKinematics
