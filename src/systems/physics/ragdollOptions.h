#pragma once
// What GameEntity::ragdoll and entity:ragdoll are asked to do (see RagdollSystem).

#include <glm/glm.hpp>
#include <optional>

struct RagdollOptions {
  glm::vec3 impulse{0.0f};     // a push when turning on (the killing blow), kg * units/s
  std::optional<glm::vec3> at; // where in the world it lands; default: the middle of the chest
  // turning off: seconds to blend from the ragdoll's pose to the animation's (0: at once); not given: the
  // RagdollSettings' blendBack of the character, or 0
  std::optional<float> blendBack;
};
