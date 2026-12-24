#pragma once
// Where a light is and where it points, in the world: its own position and direction are relative to its entity's
// Transform (see components/light.h).

#include "components/light.h"
#include "components/transform.h"
#include <glm/glm.hpp>

// Transform.position + R * light.position, R the Transform's rotation (the same Euler order as the model matrix); the
// local offset as it is without a Transform
glm::vec3 lightWorldPosition(const Light &light, const Transform *transform);
// R * light.direction (not normalized; the shaders and shadows normalize it)
glm::vec3 lightWorldDirection(const Light &light, const Transform *transform);
// The reverse: what Light::position or Light::direction is for a place or a direction in the world
glm::vec3 lightLocalPosition(const glm::vec3 &world, const Transform &transform);
glm::vec3 lightLocalDirection(const glm::vec3 &world, const Transform &transform);
