// The game API for pathfinding: see gameNavigation.h.

#include "engine/gameNavigation.h"

#include "engine/engine.h"

NavigationSystem &GameNavigation::system() const { return m_engine.navigationSystem(); }

bool GameNavigation::build(const NavigationSettings &settings) { return system().buildFromScene(settings); }

bool GameNavigation::build(const glm::vec3 &min, const glm::vec3 &max, const NavigationSettings &settings) {
  return system().build(min, max, settings);
}

bool GameNavigation::rebuild(const glm::vec3 &min, const glm::vec3 &max) { return system().rebuild(min, max); }
void GameNavigation::markDirty() { system().markDirty(); }
void GameNavigation::clear() { system().clear(); }
bool GameNavigation::isBuilt() const { return system().isBuilt(); }
const NavigationSettings &GameNavigation::settings() const { return system().getSettings(); }

std::vector<glm::vec3> GameNavigation::findPath(const glm::vec3 &from, const glm::vec3 &to) {
  return system().findPath(from, to);
}

bool GameNavigation::isWalkable(const glm::vec3 &point) const { return system().isWalkable(point); }

std::optional<glm::vec3> GameNavigation::nearestWalkable(const glm::vec3 &point, float maxDistance) const {
  return system().getNearestWalkable(point, maxDistance);
}
