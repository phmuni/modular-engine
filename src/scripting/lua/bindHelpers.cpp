// Lua bindings: the conversions and checks several binding files share (see luaBindings.h).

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

bool LuaBindings::knownSetting(const char *where, const std::string &name) {
  if (engine.settings().has(name))
    return true;
  report(where, std::string(where) + "(\"" + name + "\"): there is no such setting (settings.names() lists them)");
  return false;
}

sol::object LuaBindings::valueToLua(const PlayerSettings::Value &value) {
  if (const bool *flag = std::get_if<bool>(&value))
    return sol::make_object(lua, *flag);
  if (const double *number = std::get_if<double>(&value))
    return sol::make_object(lua, *number);
  return sol::make_object(lua, std::get<std::string>(value));
}

std::optional<PlayerSettings::Value> LuaBindings::luaToValue(const sol::object &value) {
  if (value.is<bool>())
    return PlayerSettings::Value(value.as<bool>());
  if (value.is<double>())
    return PlayerSettings::Value(value.as<double>());
  if (value.is<std::string>())
    return PlayerSettings::Value(value.as<std::string>());
  return std::nullopt;
}

// A Lua function as a C++ callback: its errors are reported like any script's, and the game goes on. It is kept through
// the main Lua thread: handed over inside a coroutine, it would otherwise hold that coroutine's thread, which is gone
// (collected) by the time the callback runs.
std::function<void()> LuaBindings::callback(sol::protected_function handler, std::string where) {
  sol::main_protected_function kept = std::move(handler);
  // Runs as the entity script that made it (-1: the game's), so what it opens belongs to the same owner
  return [this, owner = ownership().current(), handler = std::move(kept), where = std::move(where)]() {
    asOwner(owner, [&] {
      const sol::protected_function_result result = handler();
      if (!result.valid()) {
        const sol::error error = result;
        report(where, error.what());
      }
    });
  };
}

// A vec3 field of a table, or nothing when it is absent or not a vec3
std::optional<glm::vec3> LuaBindings::vectorField(const sol::table &table, const char *key) {
  const sol::optional<glm::vec3> value = optionalField<glm::vec3>(table, key);
  return value ? std::optional<glm::vec3>(*value) : std::nullopt;
}

// entity:setRagdollSettings's and engine.create's `ragdoll` table as the component (components/ragdoll.h)
RagdollSettings LuaBindings::ragdollSettings(const sol::table &table) {
  RagdollSettings settings;
  settings.asset = fieldOr<std::string>(table, "asset", settings.asset);
  settings.massScale = fieldOr(table, "massScale", settings.massScale);
  settings.startLimp = fieldOr(table, "startLimp", settings.startLimp);
  settings.blendBack = fieldOr(table, "blendBack", settings.blendBack);
  return settings;
}

// entity:setHurtboxes's and engine.create's `hurtboxes` table as the component (components/hurtboxes.h):
// { scale = 1, bones = { head = false, ["upperarm.l"] = { enabled, start, tip, radius } } }
Hurtboxes LuaBindings::hurtboxes(const sol::table &table) {
  Hurtboxes result;
  result.scale = fieldOr(table, "scale", result.scale);
  const sol::optional<sol::table> bones = table["bones"];
  if (!bones)
    return result;
  for (const auto &[key, value] : *bones) {
    if (key.get_type() != sol::type::string)
      throw sol::error("hurtboxes: bones is a table by bone name");
    HurtboxBone &bone = result.edit(key.as<std::string>());
    if (value.get_type() == sol::type::boolean) {
      bone.enabled = value.as<bool>();
      continue;
    }
    if (value.get_type() != sol::type::table)
      throw sol::error("hurtboxes: " + bone.bone + " must be a boolean or a table");
    const sol::table own = value.as<sol::table>();
    bone.enabled = fieldOr(own, "enabled", true);
    const std::optional<glm::vec3> start = vectorField(own, "start"), tip = vectorField(own, "tip");
    if (start.has_value() != tip.has_value() || (!start && own["radius"].valid()))
      throw sol::error("hurtboxes: " + bone.bone + " needs both start and tip");
    if (start) {
      bone.custom = true;
      bone.start = *start;
      bone.tip = *tip;
      bone.radius = fieldOr(own, "radius", bone.radius);
    }
  }
  return result;
}

// entity:setSpringBones's and engine.create's `springBones` table as the component (components/springBones.h)
SpringBones LuaBindings::springBones(const sol::table &table) {
  SpringBones result;
  auto requireNumber = [](const sol::table &t, const char *key, const char *where, float fallback) -> float {
    const sol::object obj = t[key];
    if (!obj.valid() || obj.get_type() == sol::type::lua_nil)
      return fallback;
    if (obj.get_type() != sol::type::number)
      throw sol::error(std::string(where) + ": " + key + " must be a number");
    return obj.as<float>();
  };
  auto requireString = [](const sol::table &t, const char *key, const char *where,
                          const std::string &fallback) -> std::string {
    const sol::object obj = t[key];
    if (!obj.valid() || obj.get_type() == sol::type::lua_nil)
      return fallback;
    if (obj.get_type() != sol::type::string)
      throw sol::error(std::string(where) + ": " + key + " must be a string");
    return obj.as<std::string>();
  };
  auto requireBool = [](const sol::table &t, const char *key, const char *where, bool fallback) -> bool {
    const sol::object obj = t[key];
    if (!obj.valid() || obj.get_type() == sol::type::lua_nil)
      return fallback;
    if (obj.get_type() != sol::type::boolean)
      throw sol::error(std::string(where) + ": " + key + " must be a boolean");
    return obj.as<bool>();
  };
  auto requireVec3 = [](const sol::table &t, const char *key, const char *where,
                        const glm::vec3 &fallback) -> glm::vec3 {
    const sol::object obj = t[key];
    if (!obj.valid() || obj.get_type() == sol::type::lua_nil)
      return fallback;
    if (!obj.is<glm::vec3>())
      throw sol::error(std::string(where) + ": " + key + " must be a vec3");
    return obj.as<glm::vec3>();
  };

  auto requireSequence = [](const sol::table &t, const char *where, const char *field) -> size_t {
    size_t count = 0;
    for (const auto &entry : t) {
      ++count;
      if (entry.first.get_type() != sol::type::number)
        throw sol::error(std::string(where) + ": " + field + " must be a sequence table");
      const double key = entry.first.as<double>();
      if (key < 1.0 || key != std::floor(key))
        throw sol::error(std::string(where) + ": " + field + " must be a sequence table");
    }
    for (size_t i = 1; i <= count; ++i) {
      const sol::object v = t[i];
      if (!v.valid() || v.get_type() == sol::type::lua_nil)
        throw sol::error(std::string(where) + ": " + field + " must be a sequence table");
    }
    return count;
  };

  result.weight = requireNumber(table, "weight", "setSpringBones", result.weight);

  const sol::object chainsObj = table["chains"];
  if (chainsObj.valid() && chainsObj.get_type() != sol::type::lua_nil) {
    if (chainsObj.get_type() != sol::type::table)
      throw sol::error("setSpringBones: chains must be a table");
    const sol::table chainsTable = chainsObj.as<sol::table>();
    const size_t count = requireSequence(chainsTable, "setSpringBones", "chains");
    for (size_t i = 1; i <= count; ++i) {
      const sol::object entry = chainsTable[i];
      if (entry.get_type() != sol::type::table)
        throw sol::error("setSpringBones: chains entry must be a table");
      const sol::table ct = entry.as<sol::table>();
      SpringChain chain;
      chain.root = requireString(ct, "root", "setSpringBones.chains", chain.root);
      chain.stiffness = requireNumber(ct, "stiffness", "setSpringBones.chains", chain.stiffness);
      chain.drag = requireNumber(ct, "drag", "setSpringBones.chains", chain.drag);
      chain.gravity = requireVec3(ct, "gravity", "setSpringBones.chains", chain.gravity);
      chain.radius = requireNumber(ct, "radius", "setSpringBones.chains", chain.radius);
      chain.enabled = requireBool(ct, "enabled", "setSpringBones.chains", chain.enabled);
      result.chains.push_back(std::move(chain));
    }
  }

  const sol::object collidersObj = table["colliders"];
  if (collidersObj.valid() && collidersObj.get_type() != sol::type::lua_nil) {
    if (collidersObj.get_type() != sol::type::table)
      throw sol::error("setSpringBones: colliders must be a table");
    const sol::table collidersTable = collidersObj.as<sol::table>();
    const size_t count = requireSequence(collidersTable, "setSpringBones", "colliders");
    for (size_t i = 1; i <= count; ++i) {
      const sol::object entry = collidersTable[i];
      if (entry.get_type() != sol::type::table)
        throw sol::error("setSpringBones: colliders entry must be a table");
      const sol::table ct = entry.as<sol::table>();
      SpringCollider collider;
      collider.bone = requireString(ct, "bone", "setSpringBones.colliders", collider.bone);
      collider.offset = requireVec3(ct, "offset", "setSpringBones.colliders", collider.offset);
      collider.tail = requireVec3(ct, "tail", "setSpringBones.colliders", collider.tail);
      collider.radius = requireNumber(ct, "radius", "setSpringBones.colliders", collider.radius);
      result.colliders.push_back(std::move(collider));
    }
  }
  return result;
}

// engine.create's table as the description the C++ side takes (see EntityDesc for the fields)
HitboxOptions LuaBindings::hitboxOptions(const sol::optional<sol::table> &table) {
  HitboxOptions options;
  if (!table)
    return options;
  const sol::table &o = *table;
  options.start = vectorField(o, "start");
  options.tip = vectorField(o, "tip");
  if (const sol::optional<float> radius = optionalField<float>(o, "radius"))
    options.radius = *radius;
  options.characters = fieldOr(o, "characters", options.characters);
  if (const sol::optional<sol::table> layers = optionalField<sol::table>(o, "layers"))
    for (const std::string &name : stringList(*layers, "layers")) {
      requireLayer("setHitbox", name);
      options.layers.push_back(name);
    }
  const sol::object ignore = o["ignore"];
  if (ignore.is<GameEntity>())
    options.ignore = ignore.as<GameEntity>().id();
  else if (ignore.valid() && ignore.get_type() != sol::type::lua_nil)
    throw std::runtime_error("setHitbox: ignore is an entity");
  return options;
}

EntityDesc LuaBindings::entityDesc(const sol::optional<sol::table> &options) {
  EntityDesc desc;
  if (!options)
    return desc;
  const sol::table &o = *options;
  auto vectorOr = [&](const char *key, const glm::vec3 &fallback) {
    const sol::optional<glm::vec3> value = optionalField<glm::vec3>(o, key);
    return value ? *value : fallback;
  };
  desc.model = fieldOr<std::string>(o, "model", "");
  desc.position = vectorOr("position", desc.position);
  desc.rotation = vectorOr("rotation", desc.rotation);
  desc.scale = vectorOr("scale", desc.scale);
  desc.color = vectorField(o, "color");
  desc.emission = vectorField(o, "emission");
  desc.glow = fieldOr(o, "glow", desc.glow);
  if (const sol::optional<std::string> body = optionalField<std::string>(o, "body"))
    desc.body = *body == "static" ? BodyType::Static : *body == "kinematic" ? BodyType::Kinematic : BodyType::Dynamic;
  const std::string shape = fieldOr<std::string>(o, "shape", "box");
  desc.shape = shape == "sphere"       ? BodyShape::Sphere
               : shape == "capsule"    ? BodyShape::Capsule
               : shape == "convexHull" ? BodyShape::ConvexHull
               : shape == "mesh"       ? BodyShape::Mesh
                                       : BodyShape::Box;
  desc.mass = fieldOr(o, "mass", desc.mass);
  desc.collision = fieldOr(o, "collision", false);
  // socket = { target = entity, bone = "hand.r", offset = vec3, rotation = vec3, scale = vec3 }: the offset, rotation
  // and scale are the entity's place relative to the bone (the same as position, rotation and scale)
  if (const sol::optional<sol::table> socket = optionalField<sol::table>(o, "socket")) {
    const sol::object target = (*socket)["target"];
    if (!target.is<GameEntity>())
      throw std::runtime_error("create: socket.target is an entity");
    const sol::optional<std::string> bone = optionalField<std::string>(*socket, "bone");
    if (!bone || bone->empty())
      throw std::runtime_error("create: socket.bone is the name of a bone");
    desc.socket = SocketDesc{target.as<GameEntity>().id(), *bone};
    if (const sol::optional<glm::vec3> offset = optionalField<glm::vec3>(*socket, "offset"))
      desc.position = *offset;
    if (const sol::optional<glm::vec3> rotation = optionalField<glm::vec3>(*socket, "rotation"))
      desc.rotation = *rotation;
    if (const sol::optional<glm::vec3> scale = optionalField<glm::vec3>(*socket, "scale"))
      desc.scale = *scale;
  }
  if (const sol::optional<sol::table> hb = o["hitbox"])
    desc.hitbox = hitboxOptions(hb);
  else if (fieldOr(o, "hitbox", false))
    desc.hitbox = HitboxOptions();
  if (const sol::optional<sol::table> rd = o["ragdoll"]) {
    desc.ragdoll = ragdollSettings(*rd);
    if (fieldOr(*rd, "hurtboxes", false)) // where it was before it had a component of its own
      desc.hurtboxes = Hurtboxes();
  } else if (fieldOr(o, "ragdoll", false))
    desc.ragdoll = RagdollSettings();
  if (const sol::optional<sol::table> hurt = o["hurtboxes"])
    desc.hurtboxes = hurtboxes(*hurt);
  else if (fieldOr(o, "hurtboxes", false))
    desc.hurtboxes = Hurtboxes();
  const sol::object sb = o["springBones"];
  if (sb.valid() && sb.get_type() != sol::type::lua_nil) {
    if (sb.get_type() != sol::type::table)
      throw sol::error("create: springBones must be a table");
    desc.springBones = springBones(sb.as<sol::table>());
  }
  desc.script = fieldOr<std::string>(o, "script", "");
  desc.behavior = fieldOr<std::string>(o, "behavior", "");
  desc.layer = fieldOr<std::string>(o, "layer", "");
  // character = true for the defaults, or { radius, height, maxSlope, stepHeight } (every field optional)
  if (const sol::optional<sol::table> character = o["character"]) {
    desc.character = CharacterController();
    desc.character->radius = fieldOr(*character, "radius", desc.character->radius);
    desc.character->height = fieldOr(*character, "height", desc.character->height);
    desc.character->maxSlope = fieldOr(*character, "maxSlope", desc.character->maxSlope);
    desc.character->stepHeight = fieldOr(*character, "stepHeight", desc.character->stepHeight);
  } else if (fieldOr(o, "character", false)) {
    desc.character = CharacterController();
  }
  // agent = true for the defaults, or { radius, height, maxSpeed, maxAcceleration, stoppingDistance, avoidance,
  // separation, faceMovement, turnSpeed, useLinks } (every field optional)
  if (const sol::optional<sol::table> agent = o["agent"]) {
    NavAgent settings;
    settings.radius = fieldOr(*agent, "radius", settings.radius);
    settings.height = fieldOr(*agent, "height", settings.height);
    settings.maxSpeed = fieldOr(*agent, "maxSpeed", settings.maxSpeed);
    settings.maxAcceleration = fieldOr(*agent, "maxAcceleration", settings.maxAcceleration);
    settings.stoppingDistance = fieldOr(*agent, "stoppingDistance", settings.stoppingDistance);
    settings.separation = fieldOr(*agent, "separation", settings.separation);
    settings.faceMovement = fieldOr(*agent, "faceMovement", settings.faceMovement);
    settings.turnSpeed = fieldOr(*agent, "turnSpeed", settings.turnSpeed);
    settings.useLinks = fieldOr(*agent, "useLinks", settings.useLinks);
    if (const sol::optional<std::string> avoidance = optionalField<std::string>(*agent, "avoidance")) {
      if (*avoidance == "off")
        settings.avoidance = AgentAvoidance::Off;
      else if (*avoidance == "low")
        settings.avoidance = AgentAvoidance::Low;
      else if (*avoidance == "medium")
        settings.avoidance = AgentAvoidance::Medium;
      else if (*avoidance == "high")
        settings.avoidance = AgentAvoidance::High;
      else
        throw sol::error("create: agent.avoidance is \"off\", \"low\", \"medium\" or \"high\", not \"" + *avoidance +
                         "\"");
    }
    desc.agent = settings;
  } else if (fieldOr(o, "agent", false)) {
    desc.agent = NavAgent();
  }
  if (const sol::optional<sol::table> components = optionalField<sol::table>(o, "components"))
    desc.components = stringList(*components, "components");
  if (const sol::optional<sol::table> tags = optionalField<sol::table>(o, "tags"))
    desc.tags = stringList(*tags, "tags");
  return desc;
}

// Layer names in a Lua list as the mask raycasts take; a name that is no layer is an error, not a silent miss
uint32_t LuaBindings::layerMaskOf(const sol::table &names) {
  const std::vector<std::string> layers = stringList(names, "layers");
  std::vector<std::string> unknown;
  const uint32_t mask = engine.physics().layers().maskOf(layers, &unknown);
  if (!unknown.empty())
    throw std::runtime_error("physics.raycast: \"" + unknown.front() + "\" is not a collision layer");
  return mask;
}

// The options of a raycast or an overlap query: { layers = {"enemy"}, ignore = entity or {entities}, characters = true
// }
QueryOptions LuaBindings::queryOptions(const sol::optional<sol::table> &table) {
  QueryOptions options;
  if (!table)
    return options;
  if (const sol::optional<sol::table> layers = optionalField<sol::table>(*table, "layers"))
    options.layerMask = layerMaskOf(*layers);
  options.characters = fieldOr(*table, "characters", options.characters);
  const sol::object ignore = (*table)["ignore"];
  if (ignore.is<GameEntity>()) {
    options.ignore.push_back(ignore.as<GameEntity>().id());
  } else if (ignore.is<sol::table>()) {
    for (const auto &entry : ignore.as<sol::table>()) {
      if (!entry.second.is<GameEntity>())
        throw std::runtime_error("physics queries: ignore is an entity or a list of entities");
      options.ignore.push_back(entry.second.as<GameEntity>().id());
    }
  } else if (ignore.valid() && ignore.get_type() != sol::type::lua_nil) {
    throw std::runtime_error("physics queries: ignore is an entity or a list of entities");
  }
  return options;
}

// A ray hit as Lua sees it: { entity, point, normal, distance }
sol::table LuaBindings::hitTable(const RayHit &hit) {
  sol::table result = lua.create_table();
  result["entity"] = entityObject(engine.entity(hit.entity));
  result["point"] = hit.point;
  result["normal"] = hit.normal;
  result["distance"] = hit.distance;
  if (!hit.part.empty())
    result["bone"] = hit.part; // a hurtbox's (components/hurtboxes.h)
  return result;
}

sol::table LuaBindings::hitList(const std::vector<RayHit> &hits) {
  sol::table result = lua.create_table();
  for (const RayHit &hit : hits)
    result.add(hitTable(hit));
  return result;
}

// A Lua list of entity handles
sol::table LuaBindings::entityList(const std::vector<Entity> &entities) {
  sol::table result = lua.create_table();
  for (Entity entity : entities)
    result.add(entityObject(engine.entity(entity)));
  return result;
}

void LuaBindings::requireLayer(const char *function, const std::string &name) {
  if (engine.physics().layers().indexOf(name) < 0)
    throw std::runtime_error(std::string(function) + ": \"" + name +
                             "\" is not a collision layer (physics.addLayer defines one)");
}

// "easeOutQuad" and friends, as tween.to takes them; a name nothing answers to is an error, not a silent linear
Ease LuaBindings::easeNamed(const std::string &name) {
  static const std::pair<const char *, Ease> names[] = {{"linear", Ease::Linear},
                                                        {"easeInQuad", Ease::EaseInQuad},
                                                        {"easeOutQuad", Ease::EaseOutQuad},
                                                        {"easeInOutQuad", Ease::EaseInOutQuad},
                                                        {"easeInCubic", Ease::EaseInCubic},
                                                        {"easeOutCubic", Ease::EaseOutCubic},
                                                        {"easeInOutCubic", Ease::EaseInOutCubic},
                                                        {"easeInSine", Ease::EaseInSine},
                                                        {"easeOutSine", Ease::EaseOutSine},
                                                        {"easeInOutSine", Ease::EaseInOutSine},
                                                        {"easeInBack", Ease::EaseInBack},
                                                        {"easeOutBack", Ease::EaseOutBack},
                                                        {"easeInOutBack", Ease::EaseInOutBack},
                                                        {"easeInElastic", Ease::EaseInElastic},
                                                        {"easeOutElastic", Ease::EaseOutElastic},
                                                        {"easeInOutElastic", Ease::EaseInOutElastic},
                                                        {"easeInBounce", Ease::EaseInBounce},
                                                        {"easeOutBounce", Ease::EaseOutBounce},
                                                        {"easeInOutBounce", Ease::EaseInOutBounce}};
  for (const auto &entry : names)
    if (name == entry.first)
      return entry.second;
  throw std::runtime_error("unknown easing \"" + name +
                           "\" (linear, then easeIn, easeOut and easeInOut plus Quad, Cubic, Sine, Back, Elastic or "
                           "Bounce: easeOutBack...)");
}

TweenProperty LuaBindings::tweenProperty(const std::string &name) {
  if (name == "position")
    return TweenProperty::Position;
  if (name == "rotation")
    return TweenProperty::Rotation;
  if (name == "scale")
    return TweenProperty::Scale;
  if (name == "color")
    return TweenProperty::Color;
  if (name == "emission")
    return TweenProperty::Emission;
  if (name == "intensity")
    return TweenProperty::Intensity;
  throw std::runtime_error("tween.to: unknown property \"" + name +
                           "\" (position, rotation, scale, color, emission, intensity)");
}

// camera.follow's options table as the CameraRig the C++ side takes (see components/cameraRig.h for the fields)
CameraRig LuaBindings::cameraRigOptions(const sol::optional<sol::table> &options) {
  CameraRig rig;
  if (!options)
    return rig;
  const sol::table &o = *options;
  rig.offset = vectorField(o, "offset").value_or(rig.offset);
  rig.lookAhead = fieldOr(o, "lookAhead", rig.lookAhead);
  const float smoothing = fieldOr(o, "smoothing", 0.0f); // both at once; the specific ones win
  rig.positionSmoothing = fieldOr(o, "positionSmoothing", smoothing);
  rig.rotationSmoothing = fieldOr(o, "rotationSmoothing", smoothing);
  rig.followRotation = fieldOr(o, "followRotation", rig.followRotation);
  rig.avoidWalls = fieldOr(o, "avoidWalls", rig.avoidWalls);
  rig.orbit = fieldOr(o, "orbit", rig.orbit);
  rig.orbitSensitivity = fieldOr(o, "orbitSensitivity", rig.orbitSensitivity);
  rig.orbitSpeed = fieldOr(o, "orbitSpeed", rig.orbitSpeed);
  rig.lockTag = fieldOr(o, "lockTag", rig.lockTag);
  rig.lockRange = fieldOr(o, "lockRange", rig.lockRange);
  rig.lockBreakRange = fieldOr(o, "lockBreakRange", rig.lockBreakRange);
  rig.lockHeight = fieldOr(o, "lockHeight", rig.lockHeight);
  rig.lockLostSight = fieldOr(o, "lockLostSight", rig.lockLostSight);
  return rig;
}

// Saved data holds JSON: numbers, strings, booleans and tables of those (a table of 1..n is an array, any other an
// object with string keys). Returns false for anything else (functions, userdata, mixed keys, tables nested too deep).
bool luaToJson(const sol::object &value, nlohmann::json &out, int depth) {
  switch (value.get_type()) {
  case sol::type::boolean:
    out = value.as<bool>();
    return true;
  case sol::type::string:
    out = value.as<std::string>();
    return true;
  case sol::type::number: {
    // Whole numbers stay integers, so a score of 12 comes back as 12 and not 12.0
    const double number = value.as<double>();
    if (std::isfinite(number) && number == std::floor(number) && std::abs(number) < 9007199254740992.0)
      out = static_cast<int64_t>(number);
    else if (std::isfinite(number))
      out = number;
    else
      return false;
    return true;
  }
  case sol::type::table: {
    if (depth > 16)
      return false;
    const sol::table table = value.as<sol::table>();
    const size_t length = table.size();
    size_t count = 0;
    for (const auto &entry : table) {
      (void)entry;
      ++count;
    }
    if (count == length) { // keys 1..n: an array
      out = nlohmann::json::array();
      for (size_t i = 1; i <= length; ++i) {
        nlohmann::json item;
        if (!luaToJson(table[i], item, depth + 1))
          return false;
        out.push_back(std::move(item));
      }
      return true;
    }
    out = nlohmann::json::object();
    for (const auto &[key, item] : table) {
      if (key.get_type() != sol::type::string)
        return false;
      nlohmann::json converted;
      if (!luaToJson(item, converted, depth + 1))
        return false;
      out[key.as<std::string>()] = std::move(converted);
    }
    return true;
  }
  default:
    return false;
  }
}

sol::object jsonToLua(sol::state_view lua, const nlohmann::json &value) {
  switch (value.type()) {
  case nlohmann::json::value_t::boolean:
    return sol::make_object(lua, value.get<bool>());
  case nlohmann::json::value_t::number_integer:
  case nlohmann::json::value_t::number_unsigned:
    return sol::make_object(lua, value.get<int64_t>());
  case nlohmann::json::value_t::number_float:
    return sol::make_object(lua, value.get<double>());
  case nlohmann::json::value_t::string:
    return sol::make_object(lua, value.get<std::string>());
  case nlohmann::json::value_t::array: {
    sol::table table = lua.create_table();
    for (const nlohmann::json &item : value)
      table.add(jsonToLua(lua, item));
    return table;
  }
  case nlohmann::json::value_t::object: {
    sol::table table = lua.create_table();
    for (const auto &[key, item] : value.items())
      table[key] = jsonToLua(lua, item);
    return table;
  }
  default:
    return sol::lua_nil;
  }
}
