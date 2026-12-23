#include "editor/jointHandles.h"

#include "systems/animation/inverseKinematics.h"
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

glm::vec3 jointLocalPoint(const glm::mat4 &entityModel, const glm::vec3 &world) {
  return glm::vec3(glm::inverse(entityModel) * glm::vec4(world, 1.0f));
}

glm::mat3 jointRotation(const glm::mat4 &entityModel) {
  glm::mat3 rotation(entityModel);
  for (int c = 0; c < 3; ++c) {
    const float length = glm::length(rotation[c]);
    rotation[c] = length > 1e-8f ? rotation[c] / length : glm::vec3(c == 0, c == 1, c == 2);
  }
  return rotation;
}

glm::vec3 jointLocalAxis(const glm::mat4 &entityModel, const glm::vec3 &worldDirection) {
  // The axis v with rotation * v along the direction (a rotation's inverse is its transpose)
  const glm::vec3 local = glm::transpose(jointRotation(entityModel)) * worldDirection;
  return glm::length(local) > 1e-6f ? glm::normalize(local) : glm::vec3(0.0f, 1.0f, 0.0f);
}

glm::mat4 jointAxisHandle(const glm::vec3 &origin, const glm::vec3 &axis) {
  const glm::vec3 unit = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
  const glm::mat4 turn = glm::mat4_cast(InverseKinematics::rotationBetween(glm::vec3(0.0f, 1.0f, 0.0f), unit));
  return glm::translate(glm::mat4(1.0f), origin) * turn;
}

glm::mat4 jointFrameHandle(const glm::vec3 &origin, const glm::vec3 &axis, const glm::vec3 &secondary) {
  const glm::vec3 x = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(1.0f, 0.0f, 0.0f);
  glm::vec3 y = secondary - x * glm::dot(secondary, x);
  if (glm::length(y) < 1e-6f) // along the axis: the perpendicular the physics takes (Jolt's GetNormalizedPerpendicular)
    y = std::fabs(x.x) > std::fabs(x.y) ? glm::vec3(x.z, 0.0f, -x.x) : glm::vec3(0.0f, x.z, -x.y);
  y = glm::normalize(y);
  glm::mat4 handle(1.0f);
  handle[0] = glm::vec4(x, 0.0f);
  handle[1] = glm::vec4(y, 0.0f);
  handle[2] = glm::vec4(glm::cross(x, y), 0.0f);
  handle[3] = glm::vec4(origin, 1.0f);
  return handle;
}
