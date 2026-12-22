// Lua bindings: the Entity type, the C++ GameEntity as scripts see it.
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "systems/lua/luaBindings.h"
#include "components/trail.h"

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
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/gameEntity.h"
#include "foundation/core/logger.h"
#include "systems/inputSystem.h"
#include "systems/navigationSystem.h"
#include "systems/physicsSystem.h"
#include "systems/playerSettings.h"
#include "systems/renderSystem.h"
#include "systems/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <optional>
#include <tuple>
#include <nlohmann/json.hpp>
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
    if (sol::optional<T> value = table[key])
      field = *value;
  };
  if (sol::optional<std::string> type = table["type"]) {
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
    sol::optional<sol::table> list = table[key];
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
  if (sol::optional<std::string> motor = table["motor"]) {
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
  if (sol::optional<std::string> preset = table["preset"])
    if (!zone.applyPreset(*preset))
      throw sol::error("setReverbZone: preset is \"small\", \"room\", \"bathroom\", \"hall\" or \"cave\", not \"" +
                       *preset + "\"");
  auto get = [&table](const char *key, auto &field) {
    using T = std::decay_t<decltype(field)>;
    if (sol::optional<T> value = table[key])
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
  if (const sol::optional<std::string> type = table["type"]) {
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
    if (const sol::optional<T> value = table[key])
      field = *value;
  };
  get("to", link.to);
  get("bidirectional", link.bidirectional);
  get("radius", link.radius);
  get("jumpHeight", link.jumpHeight);
  get("duration", link.duration);
  get("manual", link.manual);
  get("enabled", link.enabled);
  for (float value : {link.to.x, link.to.y, link.to.z, link.radius, link.jumpHeight, link.duration})
    if (!std::isfinite(value))
      throw sol::error("setNavLink: values must be finite numbers");
  return link;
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
  throw std::runtime_error("setShaderParam: the value is a number, a vec3, a table of 2 to 4 numbers or a texture path");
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
      "setParent", [](GameEntity &e, sol::optional<GameEntity> parent) {
        return e.setParent(parent.value_or(GameEntity()));
      },
      "children", [](GameEntity &e) { return sol::as_table(e.children()); },
      // Bone sockets: attachTo(model, "hand.r", { offset = vec3, rotation = vec3, scale = vec3, keepWorld = false });
      // attachTo(nil) or detach() lets go, keeping its current place in the world
      "attachTo",
      [](GameEntity &e, const sol::object &target, sol::optional<std::string> bone, sol::optional<sol::table> options) {
        if (target == sol::lua_nil) {
          e.detach();
          return true;
        }
        if (!target.is<GameEntity>())
          throw sol::error("attachTo: the target is an entity (or nil to detach)");
        AttachOptions attach;
        if (options) {
          attach.offset = options->get_or("offset", attach.offset);
          attach.rotation = options->get_or("rotation", attach.rotation);
          if (const sol::optional<glm::vec3> scale = (*options)["scale"])
            attach.scale = *scale;
          attach.keepWorld = options->get_or("keepWorld", attach.keepWorld);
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
      "setColor", [](GameEntity &e, const glm::vec3 &color, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setColor(color, part->as<std::string>());
        else
          e.setColor(color, part && part->is<int>() ? part->as<int>() : -1);
      },
      "color", &GameEntity::color,
      "setEmission", [](GameEntity &e, const glm::vec3 &color, sol::optional<float> strength,
                        sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setEmission(color, strength.value_or(1.0f), part->as<std::string>());
        else
          e.setEmission(color, strength.value_or(1.0f), part && part->is<int>() ? part->as<int>() : -1);
      },
      "setVisible", [](GameEntity &e, bool visible, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setVisible(visible, part->as<std::string>());
        else
          e.setVisible(visible, part && part->is<int>() ? part->as<int>() : -1);
      },
      "isVisible", [](GameEntity &e, sol::optional<sol::object> part) {
        if (!part || *part == sol::lua_nil)
          return e.isVisible();
        if (part->is<std::string>())
          return e.isVisible(part->as<std::string>());
        return e.isVisible(part->is<int>() ? part->as<int>() : -1);
      },
      "visible", sol::readonly_property([](const GameEntity &e) { return e.isVisible(); }),
      "setTexture", [](GameEntity &e, const std::string &slot, const std::string &path, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setTexture(slot, path, part->as<std::string>());
        else
          e.setTexture(slot, path, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setMetallic", [](GameEntity &e, float metallic, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setMetallic(metallic, part->as<std::string>());
        else
          e.setMetallic(metallic, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setRoughness", [](GameEntity &e, float roughness, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setRoughness(roughness, part->as<std::string>());
        else
          e.setRoughness(roughness, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setUnlit", [](GameEntity &e, bool unlit, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setUnlit(unlit, part->as<std::string>());
        else
          e.setUnlit(unlit, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setScreenReflections", [](GameEntity &e, bool enabled, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setScreenReflections(enabled, part->as<std::string>());
        else
          e.setScreenReflections(enabled, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setHeightScale", [](GameEntity &e, float scale, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setHeightScale(scale, part->as<std::string>());
        else
          e.setHeightScale(scale, part && part->is<int>() ? part->as<int>() : -1);
      },
      "setRefraction", [](GameEntity &e, float refraction, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setRefraction(refraction, part->as<std::string>());
        else
          e.setRefraction(refraction, part && part->is<int>() ? part->as<int>() : -1);
      },

      // Collision boxes: fitCollision(fit, isStatic) sizes its box to its model; isTouching(other) tests it against another's
      "fitCollision", [](GameEntity &e, sol::optional<float> fit, sol::optional<bool> isStatic) {
        e.fitCollision(fit.value_or(1.0f), isStatic.value_or(false));
      },
      "isTouching", [](GameEntity &e, sol::optional<GameEntity> other) { return other && e.isTouching(*other); },

      // Weapon hitboxes: setHitbox({ start, tip, radius, characters, layers, ignore }) configures a swept capsule
      // (fitted to the model when omitted); sweep(active) sweeps it while active and returns each newly hit target once
      // per swing
      "setHitbox", [this](GameEntity &e, sol::optional<sol::table> options) { e.setHitbox(hitboxOptions(options)); },
      "removeHitbox", &GameEntity::removeHitbox,
      "hasHitbox", &GameEntity::hasHitbox,
      "fitHitbox", &GameEntity::fitHitbox,
      "sweep", [this](GameEntity &e, sol::optional<bool> active) {
        return hitList(engine.sweepHitbox(e.id(), active.value_or(true)));
      },
      "resetHitbox", &GameEntity::resetHitbox,

      // Material files; the optional last argument is a part, as for setColor: none means every part
      "setMaterial", [](GameEntity &e, sol::optional<std::string> path, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          return e.setMaterial(path.value_or(""), part->as<std::string>());
        return e.setMaterial(path.value_or(""), part && part->is<int>() ? part->as<int>() : -1);
      },
      "material", [](GameEntity &e, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          return e.material(part->as<std::string>());
        return e.material(part && part->is<int>() ? part->as<int>() : 0);
      },

      // Custom surface shaders; the optional last argument is a part, as for setColor: none means every part
      "setShader", [](GameEntity &e, sol::optional<std::string> path, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setShader(path.value_or(""), part->as<std::string>());
        else
          e.setShader(path.value_or(""), part && part->is<int>() ? part->as<int>() : -1);
      },
      "shader", [](GameEntity &e, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          return e.shader(part->as<std::string>());
        return e.shader(part && part->is<int>() ? part->as<int>() : 0);
      },
      "setShaderParam", [](GameEntity &e, const std::string &name, const sol::object &value,
                           sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          e.setShaderParam(name, luaToShaderValue(value), part->as<std::string>());
        else
          e.setShaderParam(name, luaToShaderValue(value), part && part->is<int>() ? part->as<int>() : -1);
      },
      "shaderParam", [](sol::this_state state, GameEntity &e, const std::string &name, sol::optional<sol::object> part) {
        if (part && part->is<std::string>())
          return shaderValueToLua(sol::state_view(state), e.shaderParam(name, part->as<std::string>()));
        return shaderValueToLua(sol::state_view(state), e.shaderParam(name, part && part->is<int>() ? part->as<int>() : 0));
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
      "setReverbZone", [](GameEntity &e, sol::optional<sol::table> options) {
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
      "canSee",
      [](const GameEntity &e, const GameEntity &target, sol::optional<sol::table> options) {
        SightOptions sight;
        if (options) {
          sight.range = options->get_or("range", sight.range);
          sight.angle = options->get_or("angle", sight.angle);
          sight.eyeHeight = options->get_or("eyeHeight", sight.eyeHeight);
        }
        return e.canSee(target, sight);
      },
      "distanceTo", &GameEntity::distanceTo,

      // The collision layer, by name (see physics.addLayer); also settable in engine.create
      "layer", sol::property(&GameEntity::layer, &GameEntity::setLayer),

      // Characters
      "move", &GameEntity::move,
      "jump", &GameEntity::jump,
      "onGround", sol::readonly_property(&GameEntity::onGround),

      // Animation and sound
      // play(clip, fade, loop) or play(clip, { fade = 0.2, loop = true, rootMotion = true }); rootMotion is true or
      // { scale = 1, rotation = false }
      "play", [](GameEntity &e, const std::string &clip, sol::optional<sol::object> second, sol::optional<bool> loop) {
        if (second && second->is<sol::table>()) {
          const sol::table options = second->as<sol::table>();
          RootMotion motion;
          const sol::object given = options["rootMotion"];
          if (given.is<bool>()) {
            motion.enabled = given.as<bool>();
          } else if (given.is<sol::table>()) {
            const sol::table spec = given.as<sol::table>();
            motion.enabled = true;
            motion.scale = spec.get_or("scale", 1.0f);
            motion.rotation = spec.get_or("rotation", false);
          } else if (given != sol::lua_nil) {
            throw sol::error("play: rootMotion is true, false or { scale = 1, rotation = false }");
          }
          e.play(clip, options.get_or("fade", GameEntity::kDefaultFade), options.get_or("loop", true), motion);
          return;
        }
        e.play(clip, second && second->is<float>() ? second->as<float>() : GameEntity::kDefaultFade,
               loop.value_or(true));
      },
      "clips", [](GameEntity &e) { return sol::as_table(e.clips()); },
      "addClips",
      [](GameEntity &e, const std::string &file, sol::optional<sol::table> options) {
        ClipSharing::Options given;
        if (options) {
          given.name = options->get_or("name", std::string());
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
      // Animation state machines (see the README): the JSON file, parameters (a number or a boolean), triggers and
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
      [](GameEntity &e, const sol::object &target, sol::optional<sol::table> options) {
        LookAtOptions look;
        if (options) {
          look.weight = options->get_or("weight", look.weight);
          look.maxAngle = options->get_or("maxAngle", look.maxAngle);
          look.speed = options->get_or("speed", look.speed);
          look.offset = options->get_or("offset", look.offset);
          const sol::object bones = (*options)["bones"];
          if (bones.is<sol::table>())
            for (const auto &item : bones.as<sol::table>())
              look.bones.push_back(item.second.as<std::string>());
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
      [](GameEntity &e, bool on, sol::optional<sol::table> options) {
        RagdollOptions ragdoll;
        if (options) {
          ragdoll.impulse = options->get_or("impulse", ragdoll.impulse);
          if (const sol::optional<float> blendBack = (*options)["blendBack"])
            ragdoll.blendBack = *blendBack;
          const sol::object at = (*options)["at"];
          if (at.is<glm::vec3>())
            ragdoll.at = at.as<glm::vec3>();
        }
        return e.ragdoll(on, ragdoll);
      },
      "isRagdoll", &GameEntity::isRagdoll,
      // teleport(position, { rotation = vec3, wait = false }): moved, and with a streaming world the game holds until
      // the areas there are loaded (onTeleported(self) in its script when it is over)
      "teleport",
      [](GameEntity &e, const glm::vec3 &position, sol::optional<sol::table> options) {
        TeleportOptions teleport;
        if (options) {
          const sol::object rotation = (*options)["rotation"];
          if (rotation.is<glm::vec3>())
            teleport.rotation = rotation.as<glm::vec3>();
          teleport.waitForAreas = options->get_or("wait", true);
        }
        return e.teleport(position, teleport);
      },
      // setRagdollSettings{ asset, massScale, startLimp, blendBack } adds or updates the character's settings
      "setRagdollSettings", [this](GameEntity &e, sol::table settings) { e.setRagdollSettings(ragdollSettings(settings)); },
      "removeRagdollSettings", &GameEntity::removeRagdollSettings,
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
      "sound", [](GameEntity &e, const std::string &path, sol::optional<float> volume, sol::optional<float> pitch) {
        return e.sound(path, volume.value_or(1.0f), pitch.value_or(1.0f));
      });
}
