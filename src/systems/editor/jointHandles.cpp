#include "systems/editor/jointHandles.h"

#include "systems/inverseKinematics.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

glm::vec3 jointLocalPoint(const glm::mat4 &entityModel, const glm::vec3 &world) {
  return glm::vec3(glm::inverse(entityModel) * glm::vec4(world, 1.0f));
}

glm::vec3 jointLocalAxis(const glm::mat4 &entityModel, const glm::vec3 &worldDirection) {
  // The axis v with mat3(model) * v along the direction: inverse(mat3(model)) works for any scale
  const glm::vec3 local = glm::inverse(glm::mat3(entityModel)) * worldDirection;
  return glm::length(local) > 1e-6f ? glm::normalize(local) : glm::vec3(0.0f, 1.0f, 0.0f);
}

glm::mat4 jointAxisHandle(const glm::vec3 &origin, const glm::vec3 &axis) {
  const glm::vec3 unit = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
  const glm::mat4 turn = glm::mat4_cast(InverseKinematics::rotationBetween(glm::vec3(0.0f, 1.0f, 0.0f), unit));
  return glm::translate(glm::mat4(1.0f), origin) * turn;
}
