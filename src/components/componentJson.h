#pragma once
// JSON conversions for GLM types and the engine's plain-data components, used by scene files.
//
// Reading fills missing fields with the component's defaults, so older scene files keep loading as components grow.
// Runtime state (live particles, sound voices, derived camera vectors) is not saved.

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/behavior.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/gravityLens.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/particleEmitter.h"
#include "components/ragdoll.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/springBones.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "foundation/logger.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

// Vectors as arrays: [x, y, z]
namespace nlohmann {
template <glm::length_t L, typename T, glm::qualifier Q> struct adl_serializer<glm::vec<L, T, Q>> {
  static void to_json(json &j, const glm::vec<L, T, Q> &v) {
    j = json::array();
    for (glm::length_t i = 0; i < L; ++i)
      j.push_back(v[i]);
  }
  static void from_json(const json &j, glm::vec<L, T, Q> &v) {
    for (glm::length_t i = 0; i < L && i < static_cast<glm::length_t>(j.size()); ++i)
      v[i] = j.at(static_cast<size_t>(i)).get<T>();
  }
};
} // namespace nlohmann

NLOHMANN_JSON_SERIALIZE_ENUM(LightType, {{LightType::Directional, "directional"},
                                         {LightType::Point, "point"},
                                         {LightType::Spot, "spot"}})

NLOHMANN_JSON_SERIALIZE_ENUM(LightMode, {{LightMode::Realtime, "realtime"},
                                         {LightMode::Mixed, "mixed"},
                                         {LightMode::Baked, "baked"}})
NLOHMANN_JSON_SERIALIZE_ENUM(LightFlicker, {{LightFlicker::None, "none"},
                                            {LightFlicker::Torch, "torch"},
                                            {LightFlicker::Pulse, "pulse"},
                                            {LightFlicker::Faulty, "faulty"},
                                            {LightFlicker::Script, "script"}})

NLOHMANN_JSON_SERIALIZE_ENUM(EmissionShape, {{EmissionShape::Cone, "cone"},
                                             {EmissionShape::Sphere, "sphere"},
                                             {EmissionShape::Box, "box"},
                                             {EmissionShape::Ring, "ring"}})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Transform, position, rotation, scale)

#define KEEP_LIGHT_FIELDS                                                                                              \
  type, position, direction, color, intensity, range, cutOff, outerCutOff, castShadows, shadowRange, mode, flicker,    \
      flickerSpeed, flickerAmount, dimmer
inline void to_json(nlohmann::json &nlohmann_json_j, const Light &nlohmann_json_t) {
  NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_TO, KEEP_LIGHT_FIELDS))
}
// As the WITH_DEFAULT macro, and a directional light without "castShadows" casts the sun shadow, as one made in code
// does
inline void from_json(const nlohmann::json &nlohmann_json_j, Light &nlohmann_json_t) {
  const Light nlohmann_json_default_obj{};
  NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_FROM_WITH_DEFAULT, KEEP_LIGHT_FIELDS))
  if (nlohmann_json_t.type == LightType::Directional && !nlohmann_json_j.contains("castShadows"))
    nlohmann_json_t.castShadows = true;
}
#undef KEEP_LIGHT_FIELDS

// front/up follow from yaw and pitch; aspectRatio from the window
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Camera, position, yaw, pitch, fov, viewDistance, shadowDistance,
                                                moveSpeed, mouseSensitivity, smoothFactor, isRelative)

// What it follows is the target's Name; the smoothed state and the orbit angles start over
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CameraRig, target, offset, lookAhead, positionSmoothing,
                                                rotationSmoothing, followRotation, orbit, orbitSensitivity, orbitSpeed,
                                                lockTag, lockRange, lockBreakRange, lockHeight, lockLostSight,
                                                avoidWalls)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Collision, min, max, isStatic, layer)
// Runtime sweep state (active, previousWorldStart/Tip, struck, ignore) is per swing and not saved
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Hitbox, start, tip, radius, characters, layers)
// The runtime `started` flag is not saved
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RagdollSettings, asset, massScale, startLimp, blendBack)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HurtboxBone, bone, enabled, custom, start, tip, radius)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Hurtboxes, scale, bones)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SpringCollider, bone, offset, tail, radius)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SpringChain, root, stiffness, drag, gravity, radius, enabled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SpringBones, chains, colliders, weight)

NLOHMANN_JSON_SERIALIZE_ENUM(FogMode, {{FogMode::Linear, "linear"}, {FogMode::Exponential, "exponential"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Fog, enabled, mode, matchSky, color, start, finish, density)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VolumetricFog, enabled, color, density, height, falloff, anisotropy,
                                                distance, ambient)
inline void to_json(nlohmann::json &j, const Skybox &sky) {
  const SsrSceneSettings ssr = sky.ssr.clamped();
  j = nlohmann::json{
      {"path", sky.path},
      {"intensity", sky.intensity},
      {"rotation", sky.rotation},
      {"color", sky.color},
      {"fog", sky.fog},
      {"volumetricFog", sky.volumetricFog},
      {"ambientColor", sky.ambientColor},
      {"ambientIntensity", sky.ambientIntensity},
      {"environmentIntensity", sky.environmentIntensity},
      {"ssaoRadius", sky.ssaoRadius},
      {"ssaoIntensity", sky.ssaoIntensity},
      {"ssr",
       {{"enabled", sky.ssrEnabled},
        {"maxDistance", ssr.maxDistance},
        {"thickness", ssr.thickness},
        {"maxRoughness", ssr.maxRoughness},
        {"intensity", ssr.intensity}}},
  };
}
inline void from_json(const nlohmann::json &j, Skybox &sky) {
  const Skybox defaults;
  sky = defaults;
  if (!j.is_object())
    return;
  sky.path = j.value("path", defaults.path);
  sky.intensity = j.value("intensity", defaults.intensity);
  sky.rotation = j.value("rotation", defaults.rotation);
  sky.color = j.value("color", defaults.color);
  sky.fog = j.value("fog", defaults.fog);
  sky.volumetricFog = j.value("volumetricFog", defaults.volumetricFog);
  sky.ambientColor = j.value("ambientColor", defaults.ambientColor);
  sky.ambientIntensity = j.value("ambientIntensity", defaults.ambientIntensity);
  sky.environmentIntensity = j.value("environmentIntensity", defaults.environmentIntensity);
  sky.ssaoRadius = j.value("ssaoRadius", defaults.ssaoRadius);
  sky.ssaoIntensity = j.value("ssaoIntensity", defaults.ssaoIntensity);
  if (const auto it = j.find("ssr"); it != j.end()) {
    if (!it->is_object()) {
      LOG_W("[Scene] Skybox.ssr must be an object; ignoring");
      return;
    }
    const auto &s = *it;
    if (const auto v = s.find("enabled"); v != s.end()) {
      if (v->is_boolean())
        sky.ssrEnabled = v->get<bool>();
      else
        LOG_W("[Scene] Skybox.ssr.enabled must be a boolean; ignoring");
    }
    auto readFloat = [&](const char *field, float &target) {
      if (const auto v = s.find(field); v != s.end()) {
        if (v->is_number())
          target = v->get<float>();
        else
          LOG_W("[Scene] Skybox.ssr.%s must be a number; ignoring", field);
      }
    };
    readFloat("maxDistance", sky.ssr.maxDistance);
    readFloat("thickness", sky.ssr.thickness);
    readFloat("maxRoughness", sky.ssr.maxRoughness);
    readFloat("intensity", sky.ssr.intensity);
    sky.ssr = sky.ssr.clamped();
  }
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Cubemap, size, blendDistance, intensity, boxProjection, resolution,
                                                bakedPath)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FarModel, area, distance, detail, textureSize, bakedPath, bakedHash)
NLOHMANN_JSON_SERIALIZE_ENUM(DecalBlend, {{DecalBlend::Lit, "lit"}, {DecalBlend::Multiply, "multiply"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Decal, texture, normalMap, color, opacity, size, depth, maxAngle, blend,
                                                roughness, metallic)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TerrainLayer, texture, normalMap, color, tile, roughness)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Terrain, path, size, height, layers)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Lightmap, texelsPerUnit, samples, bounces, intensity, bakedPath)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LightProbeVolume, size, spacing, blendDistance, intensity, bakedPath)

NLOHMANN_JSON_SERIALIZE_ENUM(BodyType, {{BodyType::Static, "static"},
                                        {BodyType::Dynamic, "dynamic"},
                                        {BodyType::Kinematic, "kinematic"}})
NLOHMANN_JSON_SERIALIZE_ENUM(BodyShape, {{BodyShape::Box, "box"},
                                         {BodyShape::Sphere, "sphere"},
                                         {BodyShape::Capsule, "capsule"},
                                         {BodyShape::ConvexHull, "convexHull"},
                                         {BodyShape::Mesh, "mesh"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RigidBody, type, shape, size, mass, friction, restitution,
                                                linearDamping, angularDamping, gravityScale, lockRotation, sensor,
                                                layer)
NLOHMANN_JSON_SERIALIZE_ENUM(JointType, {{JointType::Hinge, "hinge"},
                                         {JointType::Fixed, "fixed"},
                                         {JointType::Distance, "distance"},
                                         {JointType::Slider, "slider"},
                                         {JointType::Configurable, "configurable"}})
NLOHMANN_JSON_SERIALIZE_ENUM(JointAxis, {{JointAxis::Locked, "locked"},
                                         {JointAxis::Limited, "limited"},
                                         {JointAxis::Free, "free"}})
NLOHMANN_JSON_SERIALIZE_ENUM(JointMotor, {{JointMotor::Off, "off"},
                                          {JointMotor::Velocity, "velocity"},
                                          {JointMotor::Position, "position"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Joint, type, target, anchor, targetAnchor, axis, limits, min, max,
                                                minDistance, maxDistance, motor, motorSpeed, motorTarget, maxMotorForce,
                                                springFrequency, springDamping, collideConnected, secondaryAxis,
                                                linearX, linearY, linearZ, angularX, angularY, angularZ, linearMin,
                                                linearMax, angularMin, angularMax, breakForce, breakTorque)
// Values by name, as plain JSON ones under `key`, which is left out when there are none. A vec3 is an array, so a color
// reads [1, 0.8, 0.2].
inline void scriptValuesToJson(nlohmann::json &j, const char *key, const std::map<std::string, ScriptValue> &values) {
  if (values.empty())
    return;
  nlohmann::json written = nlohmann::json::object();
  for (const auto &entry : values) { // not a structured binding: lambdas capture those only from C++20
    const std::string &name = entry.first;
    std::visit([&](const auto &v) { written[name] = v; }, entry.second);
  }
  j[key] = written;
}
inline void scriptValuesFromJson(const nlohmann::json &j, const char *key, std::map<std::string, ScriptValue> &values) {
  values.clear();
  auto written = j.find(key);
  if (written == j.end() || !written->is_object())
    return;
  for (const auto &[name, value] : written->items()) {
    if (value.is_boolean())
      values[name] = value.get<bool>();
    else if (value.is_number())
      values[name] = value.get<float>();
    else if (value.is_string())
      values[name] = value.get<std::string>();
    else if (value.is_array() && value.size() == 3)
      values[name] = value.get<glm::vec3>();
  }
}
// {"path": "scripts/player.lua", "properties": {"speed": 8}}
inline void to_json(nlohmann::json &j, const Script &script) {
  j = nlohmann::json{{"path", script.path}};
  scriptValuesToJson(j, "properties", script.properties);
}
inline void from_json(const nlohmann::json &j, Script &script) {
  script.path = j.value("path", std::string());
  scriptValuesFromJson(j, "properties", script.properties);
}
// {"path": "ai/guard.behavior.json", "enabled": true, "values": {"patrol": "PostA, PostB"}}
inline void to_json(nlohmann::json &j, const Behavior &behavior) {
  j = nlohmann::json{{"path", behavior.path}, {"enabled", behavior.enabled}};
  scriptValuesToJson(j, "values", behavior.values);
}
inline void from_json(const nlohmann::json &j, Behavior &behavior) {
  behavior.path = j.value("path", std::string());
  behavior.enabled = j.value("enabled", true);
  scriptValuesFromJson(j, "values", behavior.values);
}

// Just the list: "Tags": ["enemy", "flying"]
inline void to_json(nlohmann::json &j, const Tags &tags) { j = tags.tags; }
inline void from_json(const nlohmann::json &j, Tags &tags) {
  tags.tags.clear();
  if (!j.is_array())
    return;
  for (const auto &tag : j)
    if (tag.is_string() && !tag.get<std::string>().empty() &&
        std::find(tags.tags.begin(), tags.tags.end(), tag.get<std::string>()) == tags.tags.end())
      tags.tags.push_back(tag.get<std::string>());
}

// The clip and how it plays; a crossfade in progress is not saved
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Animator, clip, time, speed, loop, playing)
// The definition file and the parameters ("grounded": true reads as well as 1); where the machine is is not saved
inline void to_json(nlohmann::json &j, const AnimationStateMachine &machine) {
  j = nlohmann::json{{"path", machine.path}, {"params", machine.params}};
}
inline void from_json(const nlohmann::json &j, AnimationStateMachine &machine) {
  machine = AnimationStateMachine();
  machine.path = j.value("path", std::string());
  if (!j.contains("params") || !j["params"].is_object())
    return;
  for (const auto &[name, value] : j["params"].items()) {
    if (value.is_boolean())
      machine.params[name] = value.get<bool>() ? 1.0f : 0.0f;
    else if (value.is_number())
      machine.params[name] = value.get<float>();
  }
}

// move, jump, onGround and velocity are per frame, not part of the scene
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CharacterController, radius, height, maxSlope, stepHeight, gravityScale,
                                                layer)

// Only the settings: where the agent goes is the navigation system's and not part of the scene
NLOHMANN_JSON_SERIALIZE_ENUM(AgentAvoidance, {{AgentAvoidance::Off, "off"},
                                              {AgentAvoidance::Low, "low"},
                                              {AgentAvoidance::Medium, "medium"},
                                              {AgentAvoidance::High, "high"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NavAgent, radius, height, maxSpeed, maxAcceleration, stoppingDistance,
                                                avoidance, separation, faceMovement, turnSpeed, useLinks)
NLOHMANN_JSON_SERIALIZE_ENUM(NavLinkType,
                             {{NavLinkType::Jump, "jump"}, {NavLinkType::Climb, "climb"}, {NavLinkType::Walk, "walk"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NavLink, type, to, bidirectional, radius, jumpHeight, ledge, duration,
                                                manual, enabled)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GravityLens, schwarzschildRadius, maxMagnification)

// Components hold floats; written as doubles they would read 1.2000000476837158. Keeps float precision instead.
inline void roundFloats(nlohmann::json &value) {
  if (value.is_number_float()) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.7g", value.get<double>());
    value = std::strtod(text, nullptr);
  } else if (value.is_structured()) {
    for (auto &child : value)
      roundFloats(child);
  }
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AudioSource, path, volume, pitch, loop, spatial, playing, occlusion,
                                                minDistance, maxDistance, rolloff)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReverbZone, radius, blendDistance, priority, roomSize, damping, wet,
                                                width)

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ParticleEmitter, emitRate, emissionShape, emitTangentially,
                                                tangentVariance, particleLifetime, speed, speedVariance, size,
                                                sizeDecay, gravity, startColor, endColor, emitDirection, offset, spread,
                                                sphereRadius, sphereSurfaceOnly, ringInnerRadius, ringOuterRadius,
                                                ringThickness, boxHalfExtents, maxParticles, active, additiveBlending,
                                                attractMode, attractPointRelative, attractPoint, attractStrength,
                                                tangentStrength, resetRadius, enableRecycling, distBasedColor,
                                                colorRadius, friction)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Trail, start, tip, lifetime, startColor, endColor, additive, active)
