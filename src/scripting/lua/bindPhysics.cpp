// Lua bindings: the physics (raycasts, layers, gravity) and nav (pathfinding) tables.
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/inputSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindPhysics() {
  // physics
  sol::table physics = lua.create_named_table("physics");
  // physics.raycast(origin, direction, distance, { layers = {"enemy", "static"}, ignore = self, characters = true }):
  // the nearest body, or nil. Only bodies on the listed layers count (all of them without `layers`; a name that is no
  // layer is an error), the entity or list of entities in `ignore` are skipped, and character controllers are hit only
  // with `characters` (the hit's entity is the character's).
  physics.set_function("raycast",
                       [this](const glm::vec3 &origin, const glm::vec3 &direction, Optional<float> distance,
                              Optional<sol::table> options) -> sol::object {
                         const auto hit = engine.physics().raycast(origin, direction, distance.value_or(1000.0f),
                                                                   queryOptions(options));
                         if (!hit)
                           return sol::lua_nil;
                         return hitTable(*hit);
                       });
  // physics.raycastBoxes(origin, direction, distance, { layers = {...}, ignore = ... }): the same for the Collision
  // boxes (the ones engine.create makes with collision = true, and isTouching tests), which are not physics bodies
  physics.set_function("raycastBoxes",
                       [this](const glm::vec3 &origin, const glm::vec3 &direction, Optional<float> distance,
                              Optional<sol::table> options) -> sol::object {
                         const auto hit = engine.physics().raycastBoxes(origin, direction, distance.value_or(1000.0f),
                                                                        queryOptions(options));
                         return hit ? sol::object(hitTable(*hit)) : sol::object(sol::lua_nil);
                       });
  // physics.overlapSphere(center, radius, options) and physics.overlapBox(center, halfExtents, rotation, options): the
  // entities whose physics bodies overlap the shape, as a list; the options are the raycast's (layers, ignore,
  // characters), rotation is in degrees like an entity's
  physics.set_function("overlapSphere", [this](const glm::vec3 &center, float radius, Optional<sol::table> options) {
    return entityList(engine.physics().overlapSphere(center, radius, queryOptions(options)));
  });
  physics.set_function("overlapBox", [this](const glm::vec3 &center, const glm::vec3 &halfExtents,
                                            Optional<glm::vec3> rotation, Optional<sol::table> options) {
    return entityList(
        engine.physics().overlapBox(center, halfExtents, rotation.value_or(glm::vec3(0.0f)), queryOptions(options)));
  });
  physics.set_function("sweepCapsule", [this](const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                                              const glm::vec3 &toStart, const glm::vec3 &toTip, float radius,
                                              Optional<sol::table> options) {
    return hitList(engine.physics().sweepCapsule(fromStart, fromTip, toStart, toTip, radius, queryOptions(options)));
  });
  // physics.raycastModels(origin, direction, distance): the nearest triangle of a visible model, with the surface
  // normal there (physics.raycast stops at the body's shape); distance is unlimited without one
  physics.set_function(
      "raycastModels",
      [this](const glm::vec3 &origin, const glm::vec3 &direction, Optional<float> distance) -> sol::object {
        const auto hit =
            engine.physics().raycastModels(origin, direction, distance.value_or(std::numeric_limits<float>::max()));
        return hit ? sol::object(hitTable(*hit)) : sol::object(sol::lua_nil);
      });
  // Collision layers: bodies, characters and Collision boxes are on one (entity.layer, or layer = in engine.create),
  // and layers that do not collide pass through each other. "default", "static", "player", "enemy", "projectile" and
  // "trigger" exist; addLayer defines more (32 in all). Everything collides until setLayersCollide says otherwise.
  physics.set_function("addLayer", [this](const std::string &name) {
    if (engine.physics().layers().add(name) < 0)
      throw std::runtime_error("physics.addLayer: cannot define \"" + name +
                               "\" (the name is empty or all 32 layers are taken)");
  });
  physics.set_function("layers",
                       [this]() { return sol::as_table(std::vector<std::string>(engine.physics().layers().names())); });
  physics.set_function("setLayersCollide", [this](const std::string &a, const std::string &b, bool collide) {
    requireLayer("physics.setLayersCollide", a);
    requireLayer("physics.setLayersCollide", b);
    engine.physics().layers().setCollide(a, b, collide);
  });
  physics.set_function("layersCollide", [this](const std::string &a, const std::string &b) {
    requireLayer("physics.layersCollide", a);
    requireLayer("physics.layersCollide", b);
    return engine.physics().layers().collide(a, b);
  });
  physics.set_function("gravity", [this]() { return engine.physics().gravity(); });
  physics.set_function("setGravity", [this](const glm::vec3 &gravity) { engine.physics().setGravity(gravity); });
  physics.set_function("interpolation", [this]() { return engine.physics().interpolation(); });
  physics.set_function("setInterpolation", [this](bool on) { engine.physics().setInterpolation(on); });

  // navigation
  // nav.build({ min = vec3, max = vec3, cellSize = 0.5, agentRadius = 0.35, agentHeight = 1.8, maxSlope = 45,
  //             stepHeight = 0.35, minRegionArea = 8 }): every field is optional; without min and max the map covers
  //             the static bodies
  sol::table nav = lua.create_named_table("nav");
  nav.set_function("build", [this](Optional<sol::table> options) {
    NavigationSettings settings;
    std::optional<glm::vec3> min, max;
    if (options) {
      const sol::table &o = *options;
      settings.cellSize = fieldOr(o, "cellSize", settings.cellSize);
      settings.agentRadius = fieldOr(o, "agentRadius", settings.agentRadius);
      settings.agentHeight = fieldOr(o, "agentHeight", settings.agentHeight);
      settings.maxSlope = fieldOr(o, "maxSlope", settings.maxSlope);
      settings.stepHeight = fieldOr(o, "stepHeight", settings.stepHeight);
      settings.minRegionArea = fieldOr(o, "minRegionArea", settings.minRegionArea);
      min = vectorField(o, "min");
      max = vectorField(o, "max");
    }
    return min && max ? engine.navigation().build(*min, *max, settings) : engine.navigation().build(settings);
  });
  // The points to walk, on the ground, or nil when there is no way (or no map)
  nav.set_function("path", [this](const glm::vec3 &from, const glm::vec3 &to) -> sol::object {
    const std::vector<glm::vec3> points = engine.navigation().findPath(from, to);
    if (points.empty())
      return sol::lua_nil;
    return sol::make_object(lua, sol::as_table(points));
  });
  nav.set_function("walkable", [this](const glm::vec3 &point) { return engine.navigation().isWalkable(point); });
  // Builds again only the tiles the box touches (after a door opened or a wall fell); whether it did
  nav.set_function(
      "rebuild", [this](const glm::vec3 &min, const glm::vec3 &max) { return engine.navigation().rebuild(min, max); });
  // The nearest walkable ground within maxDistance (1 by default) of the point, or nil
  nav.set_function("nearest", [this](const glm::vec3 &point, Optional<float> maxDistance) -> sol::object {
    const std::optional<glm::vec3> found = engine.navigation().nearestWalkable(point, maxDistance.value_or(1.0f));
    if (!found)
      return sol::lua_nil;
    return sol::make_object(lua, *found);
  });
}
