// Lua bindings: the Entity type, the C++ GameEntity as scripts see it.
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "components/trail.h"
#include "scripting/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/particleEmitter.h"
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

namespace {
// The table of Entity:setJoint as a Joint: a key left out keeps the component's default; a type or motor that is not
// one of the names is an error
Joint luaToJoint(const sol::table &table) {
  Joint joint;
  auto get = [&table](const char *key, auto &field) {
    using T = std::decay_t<decltype(field)>;
    if (sol::optional<T> value = optionalField<T>(table, key))
      field = *value;
  };
  if (sol::optional<std::string> type = optionalField<std::string>(table, "type")) {
    if (*type == "hinge")
      joint.type = JointType::Hinge;
    else if (*type == "fixed")
      joint.type = JointType::Fixed;
    else if (*type == "distance")
      joint.type = JointType::Distance;
    else if (*type == "slider")
      joint.type = JointType::Slider;
    else if (*type == "configurable")
      joint.type = JointType::Configurable;
    else
      throw sol::error("setJoint: type is \"hinge\", \"fixed\", \"distance\", \"slider\" or \"configurable\", not \"" +
                       *type + "\"");
  }
  // Configurable: {"locked", "limited", "free"} for X, Y and Z
  auto axes = [&table](const char *key, JointAxis &x, JointAxis &y, JointAxis &z) {
    sol::optional<sol::table> list = optionalField<sol::table>(table, key);
    if (!list)
      return;
    JointAxis *fields[3] = {&x, &y, &z};
    for (int i = 0; i < 3; ++i) {
      const sol::object entry = (*list)[i + 1];
      if (entry.get_type() == sol::type::lua_nil)
        continue; // fewer than three: the rest keep their defaults
      if (entry.get_type() != sol::type::string)
        throw sol::error(std::string("setJoint: ") + key + " holds \"locked\", \"limited\" or \"free\" for X, Y and Z");
      sol::optional<std::string> mode = entry.as<std::string>();
      if (*mode == "locked")
        *fields[i] = JointAxis::Locked;
      else if (*mode == "limited")
        *fields[i] = JointAxis::Limited;
      else if (*mode == "free")
        *fields[i] = JointAxis::Free;
      else
        throw sol::error(std::string("setJoint: ") + key + " modes are \"locked\", \"limited\" or \"free\", not \"" +
                         *mode + "\"");
    }
  };
  axes("linear", joint.linearX, joint.linearY, joint.linearZ);
  axes("angular", joint.angularX, joint.angularY, joint.angularZ);
  if (sol::optional<std::string> motor = optionalField<std::string>(table, "motor")) {
    if (*motor == "off")
      joint.motor = JointMotor::Off;
    else if (*motor == "velocity")
      joint.motor = JointMotor::Velocity;
    else if (*motor == "position")
      joint.motor = JointMotor::Position;
    else
      throw sol::error("setJoint: motor is \"off\", \"velocity\" or \"position\", not \"" + *motor + "\"");
  }
  get("target", joint.target);
  get("anchor", joint.anchor);
  get("targetAnchor", joint.targetAnchor);
  get("axis", joint.axis);
  get("limits", joint.limits);
  get("min", joint.min);
  get("max", joint.max);
  get("minDistance", joint.minDistance);
  get("maxDistance", joint.maxDistance);
  get("motorSpeed", joint.motorSpeed);
  get("motorTarget", joint.motorTarget);
  get("maxMotorForce", joint.maxMotorForce);
  get("springFrequency", joint.springFrequency);
  get("springDamping", joint.springDamping);
  get("collideConnected", joint.collideConnected);
  get("secondaryAxis", joint.secondaryAxis);
  get("linearMin", joint.linearMin);
  get("linearMax", joint.linearMax);
  get("angularMin", joint.angularMin);
  get("angularMax", joint.angularMax);
  get("breakForce", joint.breakForce);
  get("breakTorque", joint.breakTorque);
  return joint;
}

// Entity:setReverbZone: a preset by name, then the values given over it
ReverbZone luaToReverbZone(const sol::table &table) {
  ReverbZone zone;
  if (sol::optional<std::string> preset = optionalField<std::string>(table, "preset"))
    if (!zone.applyPreset(*preset))
      throw sol::error("setReverbZone: preset is \"small\", \"room\", \"bathroom\", \"hall\" or \"cave\", not \"" +
                       *preset + "\"");
  auto get = [&table](const char *key, auto &field) {
    using T = std::decay_t<decltype(field)>;
    if (sol::optional<T> value = optionalField<T>(table, key))
      field = *value;
  };
  get("radius", zone.radius);
  get("blendDistance", zone.blendDistance);
  get("priority", zone.priority);
  get("roomSize", zone.roomSize);
  get("damping", zone.damping);
  get("wet", zone.wet);
  get("width", zone.width);
  for (float value : {zone.radius, zone.blendDistance, zone.roomSize, zone.damping, zone.wet, zone.width})
    if (!std::isfinite(value))
      throw sol::error("setReverbZone: values must be finite numbers");
  return zone;
}

NavLink luaToNavLink(const sol::table &table) {
  NavLink link;
  if (const sol::optional<std::string> type = optionalField<std::string>(table, "type")) {
    if (*type == "jump")
      link.type = NavLinkType::Jump;
    else if (*type == "climb")
      link.type = NavLinkType::Climb;
    else if (*type == "walk")
      link.type = NavLinkType::Walk;
    else
      throw sol::error("setNavLink: type is \"jump\", \"climb\" or \"walk\", not \"" + *type + "\"");
  }
  const auto get = [&table](const char *key, auto &field) {
    using T = std::decay_t<decltype(field)>;
    if (const sol::optional<T> value = optionalField<T>(table, key))
      field = *value;
  };
  get("to", link.to);
  get("bidirectional", link.bidirectional);
  get("radius", link.radius);
  get("jumpHeight", link.jumpHeight);
  get("ledge", link.ledge);
  get("duration", link.duration);
  get("manual", link.manual);
  get("enabled", link.enabled);
  for (float value : {link.to.x, link.to.y, link.to.z, link.radius, link.jumpHeight, link.ledge, link.duration})
    if (!std::isfinite(value))
      throw sol::error("setNavLink: values must be finite numbers");
  return link;
}

// Calls `call` with the part of the model a script named, by its name or its number; with `none` when it named none
template <typename Call> auto onPart(const Optional<sol::object> &part, int none, Call &&call) {
  if (!part)
    return call(none);
  if (part->is<std::string>())
    return call(part->as<std::string>());
  int number = 0;
  if (!wholeNumber(*part, number))
    throw sol::error("a part is its name or its number (from 0)");
  return call(number);
}

// Custom shader values (Entity:setShaderParam / shaderParam): a number, a vec3, a table of 2 to 4 numbers (vec2, vec3
// or vec4), or a texture's path
ShaderValue luaToShaderValue(const sol::object &value) {
  switch (value.get_type()) {
  case sol::type::number:
    return value.as<float>();
  case sol::type::string:
    return value.as<std::string>();
  case sol::type::userdata:
    if (value.is<glm::vec3>())
      return value.as<glm::vec3>();
    break;
  case sol::type::table: {
    const sol::table table = value.as<sol::table>();
    const size_t length = table.size();
    float v[4] = {0, 0, 0, 0};
    if (length >= 2 && length <= 4) {
      for (size_t i = 0; i < length; ++i) {
        const sol::object item = table[i + 1];
        if (item.get_type() != sol::type::number)
          throw std::runtime_error("setShaderParam: a vector is a table of numbers");
        v[i] = item.as<float>();
      }
      if (length == 2)
        return glm::vec2(v[0], v[1]);
      if (length == 3)
        return glm::vec3(v[0], v[1], v[2]);
      return glm::vec4(v[0], v[1], v[2], v[3]);
    }
    break;
  }
  default:
    break;
  }
  throw std::runtime_error(
      "setShaderParam: the value is a number, a vec3, a table of 2 to 4 numbers or a texture path");
}

sol::object shaderValueToLua(sol::state_view lua, const std::optional<ShaderValue> &value) {
  if (!value)
    return sol::lua_nil;
  return std::visit(
      [&](const auto &v) -> sol::object {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, glm::vec2>)
          return sol::make_object(lua, lua.create_table_with(1, v.x, 2, v.y));
        else if constexpr (std::is_same_v<T, glm::vec4>)
          return sol::make_object(lua, lua.create_table_with(1, v.x, 2, v.y, 3, v.z, 4, v.w));
        else
          return sol::make_object(lua, v);
      },
      *value);
}
} // namespace

namespace {
// The entity's ParticleEmitter as the handle Lua keeps (see ComponentRef), nil without one
sol::object particlesHandle(sol::state &lua, const GameEntity &entity) {
  if (!entity.particles())
    return sol::object(sol::lua_nil);
  return sol::make_object(
      lua, ComponentRef<ParticleEmitter>{entity, [](const GameEntity &g) { return g.particles(); }, "ParticleEmitter"});
}

// The same for its Trail
sol::object trailHandle(sol::state &lua, const GameEntity &entity) {
  if (!entity.trail())
    return sol::object(sol::lua_nil);
  return sol::make_object(lua, ComponentRef<Trail>{entity, [](const GameEntity &g) { return g.trail(); }, "Trail"});
}
} // namespace

void LuaBindings::bindEntity() {
  // The Lua `Entity` is the C++ GameEntity: its members are bound as they are, so a script and a C++ game do the
  // same things the same way. Only the script's own fields (self.speed = 5) are Lua's: they live here, by entity.
  // clang-format off: a name and what it is on each line
  lua.new_usertype<GameEntity>(
      "Entity", sol::no_constructor,
      sol::meta_function::equal_to, [](const GameEntity &a, const GameEntity &b) { return a == b; },
      sol::meta_function::to_string, &GameEntity::describe,
      // Unknown keys are the entity's own fields: self.speed = 5, other.health. Taken as objects, not stack
      // references: inside a coroutine the stack is the coroutine's, not the state these tables belong to.
      sol::meta_function::index,
      [this](GameEntity &e, sol::object key) -> sol::object { return fieldsOf(e.id())[key]; },
      sol::meta_function::new_index,
      [this](GameEntity &e, sol::object key, sol::object value) { fieldsOf(e.id())[key] = value; },

      "id", sol::readonly_property(&GameEntity::id),
      "valid", sol::readonly_property(&GameEntity::valid),
      "runtime", sol::readonly_property(&GameEntity::isRuntime),
      "name", sol::property(&GameEntity::name, &GameEntity::setName),
      // Save games: the id in its scene file ("" for what the game made) and whether a bonfire rest brings it back
      "saveId", sol::readonly_property(&GameEntity::saveId),
      "respawns", sol::property(&GameEntity::respawns, &GameEntity::setRespawns),
      "setSavedState", [this](GameEntity &e, const std::string &key, sol::object value) {
        nlohmann::json json;
        if (value.get_type() != sol::type::lua_nil && !luaToJson(value, json)) {
          report("Entity.setSavedState", "entity:setSavedState(\"" + key +
                                        "\"): only numbers, strings, booleans and tables of those can be saved");
          return false;
        }
        return e.setSavedState(key, json);
      },
      "savedState", [this](GameEntity &e, const std::string &key, sol::object fallback) {
        const nlohmann::json json = e.savedState(key);
        return json.is_null() ? fallback : jsonToLua(lua, json);
      },
      "transform", sol::readonly_property([this](GameEntity &e) -> sol::object {
        return e.transform() ? sol::make_object(lua, ComponentRef<Transform>{e, [](const GameEntity &g) { return g.transform(); }, "Transform"})
                             : sol::object(sol::lua_nil);
      }),
      "position", sol::property(&GameEntity::position, &GameEntity::setPosition),
      "rotation", sol::property(&GameEntity::rotation, &GameEntity::setRotation),
      "scale", sol::property(&GameEntity::scale, &GameEntity::setScale),
      "forward", sol::readonly_property(&GameEntity::forward),
      "right", sol::readonly_property(&GameEntity::right),
      "light", sol::readonly_property([this](GameEntity &e) -> sol::object {
        return e.light() ? sol::make_object(lua, ComponentRef<Light>{e, [](const GameEntity &g) { return g.light(); }, "Light"})
                         : sol::object(sol::lua_nil);
      }),
      // The ParticleEmitter (nil without one): entity.particles.emitRate = 40; burst emits at once, active or not
      "particles", sol::readonly_property([this](GameEntity &e) { return particlesHandle(lua, e); }),
      "addParticles", [this](GameEntity &e) { return e.addParticles() ? particlesHandle(lua, e) : sol::object(sol::lua_nil); },
      "removeParticles", &GameEntity::removeParticles,
      "burst", &GameEntity::burst,
      "clearParticles", &GameEntity::clearParticles,
      // The Trail (nil without one): entity.trail.active = true
      "trail", sol::readonly_property([this](GameEntity &e) { return trailHandle(lua, e); }),
      "addTrail", [this](GameEntity &e) { return e.addTrail() ? trailHandle(lua, e) : sol::object(sol::lua_nil); },
      "removeTrail", &GameEntity::removeTrail,
      // The entity itself when it has a Script component, else nil
      "script", sol::readonly_property([this](GameEntity &e) -> sol::object {
        return e.hasScript() ? sol::make_object(lua, e) : sol::lua_nil;
      }),

      "destroy", &GameEntity::destroy,
      "has", &GameEntity::has,
      "parent", [this](GameEntity &e) { return entityObject(e.parent()); },
      "setParent", [](GameEntity &e, Optional<GameEntity> parent) {
        return e.setParent(parent.value_or(GameEntity()));
      },
      "children", [](GameEntity &e) { return sol::as_table(e.children()); },
      // Bone sockets: attachTo(model, "hand.r", { offset = vec3, rotation = vec3, scale = vec3, keepWorld = false });
      // attachTo(nil) or detach() lets go, keeping its current place in the world
      "attachTo",
      [](GameEntity &e, const sol::object &target, Optional<std::string> bone, Optional<sol::table> options) {
        if (target == sol::lua_nil) {
          e.detach();
          return true;
        }
        if (!target.is<GameEntity>())
          throw sol::error("attachTo: the target is an entity (or nil to detach)");
        AttachOptions attach;
        if (options) {
          attach.offset = fieldOr(*options, "offset", attach.offset);
          attach.rotation = fieldOr(*options, "rotation", attach.rotation);
          if (const sol::optional<glm::vec3> scale = optionalField<glm::vec3>(*options, "scale"))
            attach.scale = *scale;
          attach.keepWorld = fieldOr(*options, "keepWorld", attach.keepWorld);
        }
        return e.attachTo(target.as<GameEntity>(), bone.value_or(""), attach);
      },
      "detach", &GameEntity::detach,
      "attachedBone", &GameEntity::attachedBone,
      "bones", [](GameEntity &e) { return sol::as_table(e.bones()); },

      // A coroutine that ends with the entity: self:run(function() wait(1) self:setColor(...) end)
      "run", [this](GameEntity &e, sol::protected_function function) {
        return startRoutine(function, e.id(), "self:run");
      },

      // Tags
      "addTag", &GameEntity::addTag,
      "removeTag", &GameEntity::removeTag,
      "hasTag", &GameEntity::hasTag,
      "tags", [](GameEntity &e) { return sol::as_table(e.tags()); },

      // Looks
      // The optional last argument limits the look to one part of the model: a submesh number (from 0) or the
      // name of an OBJ object/group or glTF node; without it every part changes
      "setColor", [](GameEntity &e, const glm::vec3 &color, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setColor(color, p); });
      },
      "color", &GameEntity::color,
      "setEmission", [](GameEntity &e, const glm::vec3 &color, Optional<float> strength,
                        Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setEmission(color, strength.value_or(1.0f), p); });
      },
      "setVisible", [](GameEntity &e, bool visible, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setVisible(visible, p); });
      },
      "isVisible", [](GameEntity &e, Optional<sol::object> part) {
        return part ? onPart(part, -1, [&](const auto &p) { return e.isVisible(p); }) : e.isVisible();
      },
      "visible", sol::readonly_property([](const GameEntity &e) { return e.isVisible(); }),
      "setTexture", [](GameEntity &e, const std::string &slot, const std::string &path, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setTexture(slot, path, p); });
      },
      "setMetallic", [](GameEntity &e, float metallic, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setMetallic(metallic, p); });
      },
      "setRoughness", [](GameEntity &e, float roughness, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setRoughness(roughness, p); });
      },
      "setUnlit", [](GameEntity &e, bool unlit, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setUnlit(unlit, p); });
      },
      "setScreenReflections", [](GameEntity &e, bool enabled, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setScreenReflections(enabled, p); });
      },
      "setHeightScale", [](GameEntity &e, float scale, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setHeightScale(scale, p); });
      },
      "setRefraction", [](GameEntity &e, float refraction, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setRefraction(refraction, p); });
      },

      // Collision boxes: fitCollision(fit, isStatic) sizes its box to its model; isTouching(other) tests it against another's
      "fitCollision", [](GameEntity &e, Optional<float> fit, Optional<bool> isStatic) {
        e.fitCollision(fit.value_or(1.0f), isStatic.value_or(false));
      },
      "isTouching", [](GameEntity &e, Optional<GameEntity> other) { return other && e.isTouching(*other); },

      // Weapon hitboxes: setHitbox({ start, tip, radius, characters, layers, ignore }) configures a swept capsule
      // (fitted to the model when omitted); sweep(active) sweeps it while active and returns each newly hit target once
      // per swing
      "setHitbox", [this](GameEntity &e, Optional<sol::table> options) { e.setHitbox(hitboxOptions(options)); },
      "removeHitbox", &GameEntity::removeHitbox,
      "hasHitbox", &GameEntity::hasHitbox,
      "fitHitbox", &GameEntity::fitHitbox,
      "sweep", [this](GameEntity &e, Optional<bool> active) {
        sol::table hits = lua.create_table();
        for (const SweepHit &hit : e.sweep(active.value_or(true)))
          hits.add(hitTable({hit.entity.id(), hit.distance, hit.point, hit.normal, hit.bone}));
        return hits;
      },
      "resetHitbox", &GameEntity::resetHitbox,

      // Material files; the optional last argument is a part, as for setColor: none means every part
      "setMaterial", [](GameEntity &e, Optional<std::string> path, Optional<sol::object> part) {
        return onPart(part, -1, [&](const auto &p) { return e.setMaterial(path.value_or(""), p); });
      },
      "material", [](GameEntity &e, Optional<sol::object> part) {
        return onPart(part, 0, [&](const auto &p) { return e.material(p); });
      },

      // Custom surface shaders; the optional last argument is a part, as for setColor: none means every part
      "setShader", [](GameEntity &e, Optional<std::string> path, Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setShader(path.value_or(""), p); });
      },
      "shader", [](GameEntity &e, Optional<sol::object> part) {
        return onPart(part, 0, [&](const auto &p) { return e.shader(p); });
      },
      "setShaderParam", [](GameEntity &e, const std::string &name, const sol::object &value,
                           Optional<sol::object> part) {
        onPart(part, -1, [&](const auto &p) { return e.setShaderParam(name, luaToShaderValue(value), p); });
      },
      "shaderParam", [](sol::this_state state, GameEntity &e, const std::string &name, Optional<sol::object> part) {
        return onPart(part, 0, [&](const auto &p) { return shaderValueToLua(sol::state_view(state), e.shaderParam(name, p)); });
      },

      // Physics bodies
      "velocity", sol::property(&GameEntity::velocity, &GameEntity::setVelocity),
      "impulse", &GameEntity::impulse,
      "force", &GameEntity::force,
      "angularVelocity", sol::property(&GameEntity::angularVelocity, &GameEntity::setAngularVelocity),
      "torque", &GameEntity::torque,
      "angularImpulse", &GameEntity::angularImpulse,
      "impulseAt", &GameEntity::impulseAt,
      "forceAt", &GameEntity::forceAt,

      // Joints (see components/joint.h)
      "setJoint", [](GameEntity &e, const sol::table &options) { e.setJoint(luaToJoint(options)); },
      "setReverbZone", [](GameEntity &e, Optional<sol::table> options) {
        e.setReverbZone(options ? luaToReverbZone(*options) : ReverbZone());
      },
      "removeReverbZone", &GameEntity::removeReverbZone,
      "removeJoint", &GameEntity::removeJoint,
      "hasJoint", &GameEntity::hasJoint,
      "isJointBroken", &GameEntity::isJointBroken,
      "jointAngle", &GameEntity::jointAngle,
      "jointPosition", &GameEntity::jointPosition,
      "setJointMotorSpeed", &GameEntity::setJointMotorSpeed,
      "setJointMotorTarget", &GameEntity::setJointMotorTarget,
      "stopJointMotor", &GameEntity::stopJointMotor,

      // Navigation agents (see components/navAgent.h): the entity walks the nav map to the point on its own
      "moveTo", &GameEntity::moveTo,
      "stopMoving", &GameEntity::stopMoving,
      "agentState", &GameEntity::agentState,
      "agentVelocity", &GameEntity::agentVelocity,
      "setAgentSpeed", &GameEntity::setAgentSpeed,
      "setNavLink", [](GameEntity &e, const sol::table &options) { e.setNavLink(luaToNavLink(options)); },
      "removeNavLink", &GameEntity::removeNavLink,
      "navLink", [](const GameEntity &e) {
        const GameEntity link = e.navLink();
        return link.valid() ? std::optional<GameEntity>(link) : std::nullopt;
      },
      "finishNavLink", &GameEntity::finishNavLink,
      "climb", [](GameEntity &e, const GameEntity &ladder, Optional<float> reach) {
        return reach ? e.climb(ladder, *reach) : e.climb(ladder);
      },
      "setClimbSpeed", &GameEntity::setClimbSpeed,
      "climbing", [](const GameEntity &e, sol::this_state lua) -> sol::object {
        const std::optional<LadderPlace> climb = e.climbing();
        if (!climb)
          return sol::nil;
        return sol::state_view(lua).create_table_with("height", climb->height, "length", climb->length, "speed",
                                                      climb->speed, "over", climb->over);
      },
      "canSee",
      [](const GameEntity &e, const GameEntity &target, Optional<sol::table> options) {
        SightOptions sight;
        if (options) {
          sight.range = fieldOr(*options, "range", sight.range);
          sight.angle = fieldOr(*options, "angle", sight.angle);
          sight.eyeHeight = fieldOr(*options, "eyeHeight", sight.eyeHeight);
        }
        return e.canSee(target, sight);
      },
      "distanceTo", &GameEntity::distanceTo,

      // Behavior trees (docs/ai.md): the file, whether it runs, and what the entity remembers
      "setBehavior", &GameEntity::setBehavior,
      "behavior", &GameEntity::behavior,
      "enableBehavior", &GameEntity::enableBehavior,
      "behaviorEnabled", &GameEntity::behaviorEnabled,
      "memory", [this](const GameEntity &e, const std::string &name) {
        return std::visit(
            [this](const auto &value) -> sol::object {
              using Value = std::decay_t<decltype(value)>;
              if constexpr (std::is_same_v<Value, std::monostate>)
                return sol::lua_nil;
              else if constexpr (std::is_same_v<Value, BehaviorEntity>)
                return host.entityObject(engine.entity(value.id));
              else
                return sol::make_object(lua, value);
            },
            e.memory(name));
      },
      "setMemory", [](GameEntity &e, const std::string &name, const sol::object &value) {
        BehaviorValue given;
        if (value.get_type() == sol::type::boolean)
          given = value.as<bool>();
        else if (value.get_type() == sol::type::number)
          given = value.as<float>();
        else if (value.get_type() == sol::type::string)
          given = value.as<std::string>();
        else if (value.is<glm::vec3>())
          given = value.as<glm::vec3>();
        else if (value.is<GameEntity>())
          given = BehaviorEntity{value.as<GameEntity>().id()};
        else if (value.valid() && value != sol::lua_nil)
          throw sol::error("setMemory: the value must be a boolean, a number, a string, a vec3, an entity or nil");
        return e.setMemory(name, given);
      },

      // The collision layer, by name (see physics.addLayer); also settable in engine.create
      "layer", sol::property(&GameEntity::layer, &GameEntity::setLayer),

      // Characters
      "move", &GameEntity::move,
      "jump", &GameEntity::jump,
      "onGround", sol::readonly_property(&GameEntity::onGround),

      // Animation and sound
      // play(clip, fade, loop) or play(clip, { fade = 0.2, loop = true, rootMotion = true }); rootMotion is true or
      // { scale = 1, rotation = false }
      "play", [](GameEntity &e, const std::string &clip, Optional<sol::object> second, Optional<bool> loop) {
        if (second && second->is<sol::table>()) {
          const sol::table options = second->as<sol::table>();
          RootMotion motion;
          const sol::object given = options["rootMotion"];
          if (given.is<bool>()) {
            motion.enabled = given.as<bool>();
          } else if (given.is<sol::table>()) {
            const sol::table spec = given.as<sol::table>();
            motion.enabled = true;
            motion.scale = fieldOr(spec, "scale", 1.0f);
            motion.rotation = fieldOr(spec, "rotation", false);
          } else if (given != sol::lua_nil) {
            throw sol::error("play: rootMotion is true, false or { scale = 1, rotation = false }");
          }
          e.play(clip, fieldOr(options, "fade", GameEntity::kDefaultFade), fieldOr(options, "loop", true), motion);
          return;
        }
        if (second && !second->is<float>())
          throw sol::error("play: after the clip comes the fade, a number, or a table of options");
        e.play(clip, second ? second->as<float>() : GameEntity::kDefaultFade,
               loop.value_or(true));
      },
      "clips", [](GameEntity &e) { return sol::as_table(e.clips()); },
      "addClips",
      [](GameEntity &e, const std::string &file, Optional<sol::table> options) {
        ClipSharing::Options given;
        if (options) {
          given.name = fieldOr(*options, "name", std::string());
          const sol::object bones = (*options)["bones"];
          if (bones.is<sol::table>()) {
            for (const auto &[source, target] : bones.as<sol::table>()) {
              const bool none = target.is<bool>() && !target.as<bool>();
              if (!source.is<std::string>() || !(none || target.is<std::string>()))
                throw sol::error("addClips: bones is { [\"its bone\"] = \"this model's bone\", ... } (false: none)");
              given.bones[source.as<std::string>()] = none ? "" : target.as<std::string>();
            }
          } else if (bones != sol::lua_nil) {
            throw sol::error("addClips: bones is a table");
          }
        }
        return e.addClips(file, given);
      },
      // Animation state machines (see docs/animation.md): the JSON file, parameters (a number or a boolean), triggers and
      // the state it is in
      // Cubemaps: bake to the file, capture again in memory, whether it is out of date
      "bakeCubemap", &GameEntity::bakeCubemap,
      "refreshCubemap", &GameEntity::refreshCubemap,
      "isCubemapStale", &GameEntity::isCubemapStale,
      "setAnimator", &GameEntity::setAnimator,
      "setParam", [](GameEntity &e, const std::string &name, const sol::object &value) {
        if (value.is<bool>())
          e.setParam(name, value.as<bool>());
        else if (value.is<float>())
          e.setParam(name, value.as<float>());
        else
          throw sol::error("setParam: the value must be a number or a boolean");
      },
      "param", &GameEntity::param,
      "trigger", &GameEntity::trigger,
      "animationState", sol::readonly_property(&GameEntity::animationState),
      "animationLayerState", &GameEntity::animationLayerState,
      "inAnimationWindow", &GameEntity::inAnimationWindow,
      "rootMotionActive", &GameEntity::rootMotionActive,
      "rootMotionDelta", &GameEntity::rootMotionDelta,
      // lookAt(target, { weight, maxAngle, speed, bones = { "chest", "head" }, offset }): target is a vec3, an entity, or
      // nil to let go
      "lookAt",
      [](GameEntity &e, const sol::object &target, Optional<sol::table> options) {
        LookAtOptions look;
        if (options) {
          look.weight = fieldOr(*options, "weight", look.weight);
          look.maxAngle = fieldOr(*options, "maxAngle", look.maxAngle);
          look.speed = fieldOr(*options, "speed", look.speed);
          look.offset = fieldOr(*options, "offset", look.offset);
          if (const sol::optional<sol::table> bones = optionalField<sol::table>(*options, "bones"))
            look.bones = stringList(*bones, "bones");
        }
        if (target == sol::lua_nil)
          e.stopLookAt();
        else if (target.is<glm::vec3>())
          e.lookAt(target.as<glm::vec3>(), look);
        else if (target.is<GameEntity>())
          e.lookAt(target.as<GameEntity>(), look);
        else
          throw sol::error("lookAt: the target is a vec3, an entity, or nil to let go");
      },
      "isLookingAt", &GameEntity::isLookingAt,
      // ragdoll(true, { impulse = vec3, at = vec3 }) goes limp; ragdoll(false, { blendBack = 0.5 }) gets up again
      "ragdoll",
      [](GameEntity &e, bool on, Optional<sol::table> options) {
        RagdollOptions ragdoll;
        if (options) {
          ragdoll.impulse = fieldOr(*options, "impulse", ragdoll.impulse);
          if (const sol::optional<float> blendBack = optionalField<float>(*options, "blendBack"))
            ragdoll.blendBack = *blendBack;
          if (const sol::optional<glm::vec3> at = optionalField<glm::vec3>(*options, "at"))
            ragdoll.at = *at;
        }
        return e.ragdoll(on, ragdoll);
      },
      "isRagdoll", &GameEntity::isRagdoll,
      "pair",
      [](GameEntity &e, const GameEntity &target, Optional<sol::table> options) {
        PairOptions pair;
        if (options) {
          pair.state = fieldOr(*options, "state", pair.state);
          pair.clip = fieldOr(*options, "clip", pair.clip);
          pair.targetState = fieldOr(*options, "targetState", pair.targetState);
          pair.targetClip = fieldOr(*options, "targetClip", pair.targetClip);
          if (const sol::optional<glm::vec3> offset = optionalField<glm::vec3>(*options, "offset"))
            pair.offset = *offset;
          pair.bone = fieldOr(*options, "bone", pair.bone);
          pair.turn = fieldOr(*options, "turn", pair.turn);
          pair.bringTarget = fieldOr(*options, "bringTarget", pair.bringTarget);
          pair.blend = fieldOr(*options, "blend", pair.blend);
          pair.fade = fieldOr(*options, "fade", pair.fade);
          pair.hold = fieldOr(*options, "hold", pair.hold);
        }
        return e.pair(target, pair);
      },
      "stopPair", &GameEntity::stopPair,
      "pairedWith", [](const GameEntity &e) {
        const GameEntity other = e.pairedWith();
        return other.valid() ? std::optional<GameEntity>(other) : std::nullopt;
      },
      // teleport(position, { rotation = vec3, wait = false }): moved, and with a streaming world the game holds until
      // the areas there are loaded (onTeleported(self) in its script when it is over)
      "teleport",
      [](GameEntity &e, const glm::vec3 &position, Optional<sol::table> options) {
        TeleportOptions teleport;
        if (options) {
          if (const sol::optional<glm::vec3> rotation = optionalField<glm::vec3>(*options, "rotation"))
            teleport.rotation = *rotation;
          teleport.waitForAreas = fieldOr(*options, "wait", true);
        }
        return e.teleport(position, teleport);
      },
      // setRagdollSettings{ asset, massScale, startLimp, blendBack } adds or updates the character's settings
      "setRagdollSettings",
      [this](GameEntity &e, sol::table settings) {
        e.setRagdollSettings(ragdollSettings(settings));
        // `hurtboxes`, where the switch was before setHurtboxes
        if (const sol::optional<bool> hurt = optionalField<bool>(settings, "hurtboxes")) {
          if (!*hurt)
            e.removeHurtboxes();
          else if (!e.has("Hurtboxes"))
            e.setHurtboxes();
        }
      },
      "removeRagdollSettings", &GameEntity::removeRagdollSettings,
      // setHurtboxes{ scale, bones } (or nothing: as fitted) lets weapons hit its bones
      "setHurtboxes",
      [this](GameEntity &e, Optional<sol::table> settings) {
        e.setHurtboxes(settings ? hurtboxes(*settings) : Hurtboxes());
      },
      "removeHurtboxes", &GameEntity::removeHurtboxes,
      "setHurtboxEnabled", &GameEntity::setHurtboxEnabled,
      "isHurtboxEnabled", &GameEntity::isHurtboxEnabled,
      "hurtboxBones", [](GameEntity &e) { return sol::as_table(e.hurtboxBones()); },
      // setSpringBones{ chains, colliders, weight } adds or updates secondary motion chains on an animated model
      "setSpringBones", [this](GameEntity &e, sol::table settings) { e.setSpringBones(springBones(settings)); },
      "removeSpringBones", &GameEntity::removeSpringBones,
      "resetSpringBones", &GameEntity::resetSpringBones,
      // The entity's AudioSource: audioPlaying is read-only, the others read and write
      "playAudio", &GameEntity::playAudio,
      "stopAudio", &GameEntity::stopAudio,
      "pauseAudio", &GameEntity::pauseAudio,
      "audioPlaying", sol::readonly_property(&GameEntity::isAudioPlaying),
      "audioVolume", sol::property(&GameEntity::audioVolume, &GameEntity::setAudioVolume),
      "audioPitch", sol::property(&GameEntity::audioPitch, &GameEntity::setAudioPitch),
      "audioLoop", sol::property(&GameEntity::audioLoop, &GameEntity::setAudioLoop),
      "audioOcclusion", sol::property(&GameEntity::audioOcclusion, &GameEntity::setAudioOcclusion),
      "sound", [](GameEntity &e, const std::string &path, Optional<float> volume, Optional<float> pitch) {
        return e.sound(path, volume.value_or(1.0f), pitch.value_or(1.0f));
      });
  // clang-format on
}
