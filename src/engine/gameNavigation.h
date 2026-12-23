#pragma once
// The game API for pathfinding: the map of walkable ground and the ways over it. Lua's `nav` table is this class (see
// scripting/lua), reached from C++ as engine.navigation(). Build the map once the level exists. An entity that walks
// it on its own is a NavAgent (GameEntity::moveTo), and a NavLink joins places the ground does not. How the map is
// made is told in systems/scene/navigationSystem.h.

#include "systems/scene/navigationSystem.h"
#include <glm/glm.hpp>
#include <optional>
#include <vector>

class Engine;

class GameNavigation {
public:
  explicit GameNavigation(Engine &engine) : m_engine(engine) {}

  // Builds the map from the bodies there are now (those of components just added included), over the bounds of every
  // static body in the scene; false when there are none
  bool build(const NavigationSettings &settings = {});
  // The same for the box between `min` and `max`. False, with a warning, if the box is empty, not finite, would take
  // more than about 2000 tiles (580 x 580 units at the default cell size) or has no geometry to walk on.
  bool build(const glm::vec3 &min, const glm::vec3 &max, const NavigationSettings &settings = {});
  // Builds again, now, only the tiles the box between `min` and `max` touches, for a door opened or a wall that fell;
  // the rest of the map stays as it is. False when there is no map or the box is outside its bounds.
  bool rebuild(const glm::vec3 &min, const glm::vec3 &max);
  // Builds the whole map again, with the same bounds and settings, at the next update (after moving obstacles)
  void markDirty();
  // Forgets the map
  void clear();
  bool isBuilt() const;
  // What the map was built with
  const NavigationSettings &settings() const;

  // A path from `from` to `to` as points on the ground, the first at `from` and the last at `to` (each moved to the
  // nearest walkable ground within a unit if it is not on it). The ground a point stands on is looked for from
  // `stepHeight` above it down to `agentHeight` below it: pass the feet or the middle of a character, and of two
  // floors one above the other it takes the one the point is at, not the other. Empty when there is no map, no
  // walkable ground near either end, or no way between them (never a part of the way).
  std::vector<glm::vec3> findPath(const glm::vec3 &from, const glm::vec3 &to);
  // Whether the point is over walkable ground (found as for findPath, without moving it sideways)
  bool isWalkable(const glm::vec3 &point) const;
  // The point itself on the ground if walkable, else the nearest walkable ground within `maxDistance` sideways
  std::optional<glm::vec3> nearestWalkable(const glm::vec3 &point, float maxDistance = 1.0f) const;

private:
  NavigationSystem &system() const;

  Engine &m_engine;
};
