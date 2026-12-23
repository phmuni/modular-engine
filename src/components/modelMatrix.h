#pragma once
// The matrix a Transform stands for.

#include "components/transform.h"
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

// Translation * rotation * scale, the rotation turning about z, then x, then y (degrees)
inline glm::mat4 modelMatrixOf(const Transform &transform) {
  const glm::mat4 moved = glm::translate(glm::mat4(1.0f), transform.position);
  const glm::quat qx = glm::angleAxis(glm::radians(transform.rotation.x), glm::vec3(1, 0, 0));
  const glm::quat qy = glm::angleAxis(glm::radians(transform.rotation.y), glm::vec3(0, 1, 0));
  const glm::quat qz = glm::angleAxis(glm::radians(transform.rotation.z), glm::vec3(0, 0, 1));
  return glm::scale(moved * glm::mat4_cast(qy * qx * qz), transform.scale);
}
