<!-- Written by tools/generate_api_docs.py from src/engine/gameNavigation.h, src/systems/scene/navigationSystem.h: edit the comments there, not this file. -->

# GameNavigation

Declared in [`engine/gameNavigation.h`](../../../src/engine/gameNavigation.h).

The game API for pathfinding: the map of walkable ground and the ways over it. Lua's `nav` table is this class (see scripting/lua), reached from C++ as engine.navigation(). Build the map once the level exists. An entity that walks it on its own is a NavAgent (GameEntity::moveTo), and a NavLink joins places the ground does not. How the map is made is told in systems/scene/navigationSystem.h.

### `build`

Builds the map from the bodies there are now (those of components just added included), over the bounds of every static body in the scene; false when there are none

```cpp
bool build(const NavigationSettings &settings = {});
```

The same for the box between `min` and `max`. False, with a warning, if the box is empty, not finite, would take more than about 2000 tiles (580 x 580 units at the default cell size) or has no geometry to walk on.

```cpp
bool build(const glm::vec3 &min, const glm::vec3 &max, const NavigationSettings &settings = {});
```

### `rebuild`

Builds again, now, only the tiles the box between `min` and `max` touches, for a door opened or a wall that fell; the rest of the map stays as it is. False when there is no map or the box is outside its bounds.

```cpp
bool rebuild(const glm::vec3 &min, const glm::vec3 &max);
```

### `markDirty`

Builds the whole map again, with the same bounds and settings, at the next update (after moving obstacles)

```cpp
void markDirty();
```

### `clear`, `isBuilt`

Forgets the map

```cpp
void clear();
bool isBuilt() const;
```

### `settings`

What the map was built with

```cpp
const NavigationSettings &settings() const;
```

### `findPath`

A path from `from` to `to` as points on the ground, the first at `from` and the last at `to` (each moved to the nearest walkable ground within a unit if it is not on it). The ground a point stands on is looked for from `stepHeight` above it down to `agentHeight` below it: pass the feet or the middle of a character, and of two floors one above the other it takes the one the point is at, not the other. Empty when there is no map, no walkable ground near either end, or no way between them (never a part of the way).

```cpp
std::vector<glm::vec3> findPath(const glm::vec3 &from, const glm::vec3 &to);
```

### `isWalkable`

Whether the point is over walkable ground (found as for findPath, without moving it sideways)

```cpp
bool isWalkable(const glm::vec3 &point) const;
```

### `nearestWalkable`

The point itself on the ground if walkable, else the nearest walkable ground within `maxDistance` sideways

```cpp
std::optional<glm::vec3> nearestWalkable(const glm::vec3 &point, float maxDistance = 1.0f) const;
```

## NavigationSettings

```cpp
// The voxel's width on the XZ plane (its height is a quarter of that). Smaller sees thinner walls and narrower gaps
// and costs more time and memory: about 4 times as much for half the size. Keep it at most about `agentRadius`.
float cellSize = 0.2f;
float agentRadius = 0.35f;
float agentHeight = 1.8f;
float maxSlope = 45.0f; // degrees
float stepHeight = 0.35f; // the highest ledge an agent walks up, rounded up to a voxel's height
// Islands of ground smaller than this, in square units, are left out (see the file's top); 0 keeps every one
float minRegionArea = 8.0f;
```
