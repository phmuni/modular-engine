#pragma once
// GameEntity::teleport's options (also GameEntity::teleport and Lua entity:teleport)

#include <glm/glm.hpp>
#include <optional>

struct TeleportOptions {
  std::optional<glm::vec3> rotation; // degrees, as Transform::rotation; none keeps the entity's
  // While streaming, hold the game (its clock stopped, the loading screen up when it takes long enough) until the areas
  // around the destination are loaded, so the entity does not land in an empty world. False: move at once.
  bool waitForAreas = true;
};
