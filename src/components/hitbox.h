#pragma once
// A capsule along a weapon (from `start` to `tip` in the entity's space, scaled by its Transform) that sweeps through
// the physics world while a swing's damage window is open, hitting each target at most once per swing.
//
// Set it with GameEntity::setHitbox (or GameEntity::setHitbox) and call GameEntity::sweep(active) each frame: while
// `active` is true it sweeps from the blade's previous pose to its current one (both translation and rotation) and
// returns the targets hit for the first time in this swing; when `active` goes false, the swing ends and the next
// window can hit them again.

#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

// Options for GameEntity::setHitbox / GameEntity::setHitbox; omitted endpoints are fitted along the entity's Model
struct HitboxOptions {
  std::optional<glm::vec3> start;
  std::optional<glm::vec3> tip;
  std::optional<float> radius;
  bool characters = true;          // hit CharacterControllers (enemies, the player) as well as RigidBodies
  std::vector<std::string> layers; // collision layers to hit (empty: all layers)
  Entity ignore = -1;              // extra entity to skip (the weapon's own parent hierarchy is always skipped)
};

struct Hitbox {
  glm::vec3 start{0.0f};
  glm::vec3 tip{0.0f, 1.0f, 0.0f};
  float radius = 0.15f;
  bool characters = true;
  std::vector<std::string> layers;
  Entity ignore = -1;

  // Runtime state of the current swing (not saved in scenes)
  bool active = false;
  bool hasPrevious = false;
  glm::vec3 previousWorldStart{0.0f};
  glm::vec3 previousWorldTip{0.0f};
  std::vector<Entity> struck;
  // What the last sweep covered, in world space (for the editor's "Show hitboxes" view)
  glm::vec3 sweptFromStart{0.0f}, sweptFromTip{0.0f}, sweptToStart{0.0f}, sweptToTip{0.0f};
  float sweptRadius = 0.0f;
};
