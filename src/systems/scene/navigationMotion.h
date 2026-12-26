#pragma once
// What agents and climbers share (navigationSystem.cpp and navigationClimbing.cpp).

#include "components/transform.h"
#include <cmath>
#include <glm/glm.hpp>

constexpr float kAgentTeleport = 1.0f; // a body this far from its agent's place is a jump: the agent starts over

// Turns it at most `step` degrees to face that way on the ground; a way straight up or down leaves it as it is
inline void turnToward(Transform &transform, const glm::vec3 &way, float step) {
  if (step <= 0.0f || glm::length(glm::vec2(way.x, way.z)) < 1e-3f)
    return;
  const float wanted = glm::degrees(std::atan2(-way.x, -way.z)); // a heading of 0 looks down -Z
  const float difference =
      std::fmod(std::fmod(wanted - transform.rotation.y + 180.0f, 360.0f) + 360.0f, 360.0f) - 180.0f;
  transform.rotation.y += glm::clamp(difference, -step, step);
}
