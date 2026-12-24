#include "components/lightPlacement.h"

#include "components/modelMatrix.h"
#include <cmath>

namespace {
// The Transform's rotation alone (no scale), built as the model matrix builds it
glm::mat3 rotationOf(const Transform &transform) {
  Transform rotation;
  rotation.rotation = transform.rotation;
  return glm::mat3(modelMatrixOf(rotation));
}
} // namespace

glm::vec3 lightWorldPosition(const Light &light, const Transform *transform) {
  return transform ? transform->position + rotationOf(*transform) * light.position : light.position;
}

glm::vec3 lightWorldDirection(const Light &light, const Transform *transform) {
  const glm::vec3 direction = transform ? rotationOf(*transform) * light.direction : light.direction;
  // A zero (or broken) direction would light, and cast shadows, with NaN: such a light points down
  const float length = glm::length(direction);
  return std::isfinite(length) && length > 1e-6f ? direction : glm::vec3(0.0f, -1.0f, 0.0f);
}

glm::vec3 lightLocalPosition(const glm::vec3 &world, const Transform &transform) {
  return glm::transpose(rotationOf(transform)) * (world - transform.position);
}

glm::vec3 lightLocalDirection(const glm::vec3 &world, const Transform &transform) {
  return glm::transpose(rotationOf(transform)) * world;
}
