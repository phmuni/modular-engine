#pragma once
// A character that walks on what physics bodies make up: an upright capsule that stays on the ground, climbs slopes
// up to maxSlope and steps up stairs up to stepHeight, is pushed by nothing and pushes dynamic bodies, which land on
// it and bump into it (physics raycasts pass through it). Its Transform is the capsule's middle. Each frame the game
// sets `move` (and `jump` to jump); PhysicsSystem moves it and fills in `onGround` and `velocity`.

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <string>

struct CharacterController {
  // The capsule's size before the Transform's scale (see characterCapsule): what it is in the world at scale 1
  float radius = 0.35f;
  float height = 1.8f;    // total, both round ends included
  float maxSlope = 50.0f; // degrees
  float stepHeight = 0.35f;
  float gravityScale = 1.0f;
  // The collision layer it is on, by name (see CollisionLayers): it walks through what its layer does not collide with
  std::string layer = "default";

  // In: the horizontal velocity it wants this frame (world units per second; y is ignored), and a jump speed
  // (used, then reset to 0, when it stands on the ground)
  glm::vec3 move{0.0f};
  float jump = 0.0f;

  // Out, after each update
  bool onGround = false;
  glm::vec3 velocity{0.0f};
};

// The capsule as it is in the world, as in Unity: the radius scaled by the larger of the Transform's x and z scales,
// the height by its y scale. It stays upright whatever the rotation.
struct CharacterCapsule {
  float radius, height;
};
inline CharacterCapsule characterCapsule(const CharacterController &controller, const glm::vec3 &scale) {
  return {controller.radius * std::max(std::abs(scale.x), std::abs(scale.z)), controller.height * std::abs(scale.y)};
}
// How far the Transform is above the feet: half the capsule, or nothing for an entity with no controller
inline glm::vec3 characterAboveFeet(const CharacterController *controller, const glm::vec3 &scale) {
  return glm::vec3(0.0f, controller ? characterCapsule(*controller, scale).height * 0.5f : 0.0f, 0.0f);
}
