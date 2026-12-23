#pragma once
// Light component supporting directional, point, and spot lights.

#include <glm/glm.hpp>

enum class LightType { Directional, Point, Spot };

// What a bake (Engine::bakeLighting) does with the light. Realtime: nothing, it only shines as the game runs. Mixed:
// its direct light and shadows stay real time, and the light it bounces off the static models is baked into the light
// probe volumes and lightmaps. Baked: all of it is baked, direct light and shadows too, and it costs nothing as the
// game runs; nothing that moves casts a shadow from it, and it needs the scene to have a Lightmap
// (components/lightmap.h). Until it is baked, a light of either kind looks like a real-time one.
enum class LightMode { Realtime, Mixed, Baked };

// How the light's brightness changes by itself. Torch: a flame's trembling. Pulse: up and down, once a second. Faulty:
// on, with fits of going off and on. Script: not by itself; the game changes it, through `dimmer`. A bake keeps the
// light of a mixed or baked light with any of these but None apart, so that what it bounces (and all of it, when baked)
// follows; a light with None keeps its bounce whatever its dimmer says.
enum class LightFlicker { None, Torch, Pulse, Faulty, Script };

// Like Unity's, Godot's and Unreal's lights, it is placed and aimed by its entity: `position` and `direction` are
// LOCAL, relative to the entity's Transform, so turning the entity (or a parent it follows) turns the light. World
// direction = R * direction and world position = Transform.position + R * position, with R the Transform's rotation
// (see LightSystem::worldDirection and worldPosition). A spot light on a child entity is a headlight or a torch.
// Light colors are authored in sRGB; there is no per-light ambient (the fill comes from the sky, see Skybox, and the
// scene's ambient: Engine::setAmbient).
struct Light {
  LightType type = LightType::Point;
  glm::vec3 position{0.0f, 0.0f, 0.0f};   // local offset from the entity
  glm::vec3 direction{0.0f, -1.0f, 0.0f}; // local; directional and spot lights shine along it (default: down)
  glm::vec3 color{1.0f, 1.0f, 1.0f};
  float intensity = 1.0f;
  // Point and spot lights: how far the light reaches, in world units. Its brightness falls off like the inverse square
  // of the distance (softened near the light: a core 1/25 of the range wide) and is windowed to exactly 0 at `range`
  // (see lightAttenuation in clusteredLights.h). Directional lights ignore it.
  float range = 25.0f;
  float cutOff = glm::cos(glm::radians(12.5f));
  float outerCutOff = glm::cos(glm::radians(17.5f));

  // Point and spot lights: render a cube shadow map (up to EngineConfig::MAX_POINT_SHADOWS lights at once).
  // Directional lights: one casts the sun shadow, the first with this on (LightSystem::shadowSun); none, no sun shadow.
  // Off by default, but on for a directional light made by Light::directional or read from a file without the key.
  bool castShadows = false;
  LightMode mode = LightMode::Realtime;
  LightFlicker flicker = LightFlicker::None;
  float flickerSpeed = 1.0f;
  float flickerAmount = 0.4f; // how much of the light it takes away at most, from 0 to 1
  float dimmer = 1.0f;        // times the intensity; 0 is off. For the game to change (the intensity is what is baked)
  float shadowRange = 25.0f;  // world units; nothing beyond it casts or receives this light's shadow

  Light() = default;

  // Named constructors, so a light reads as what it is. `direction` is local to the entity (see above). Spot angles are
  // in degrees (the half-angles where the light starts to fade and where it ends); chain withShadows() on point and
  // spot lights for a cube shadow map and withRange() to set how far a point or spot light reaches.
  static Light directional(glm::vec3 direction, glm::vec3 color = glm::vec3(1.0f), float intensity = 1.0f) {
    Light light;
    light.type = LightType::Directional;
    light.direction = direction;
    light.color = color;
    light.intensity = intensity;
    light.castShadows = true;
    return light;
  }
  static Light point(glm::vec3 color = glm::vec3(1.0f), float intensity = 1.0f) {
    Light light;
    light.type = LightType::Point;
    light.color = color;
    light.intensity = intensity;
    return light;
  }
  static Light spot(glm::vec3 direction, glm::vec3 color, float intensity, float innerDegrees, float outerDegrees) {
    Light light;
    light.type = LightType::Spot;
    light.direction = direction;
    light.color = color;
    light.intensity = intensity;
    light.cutOff = glm::cos(glm::radians(innerDegrees));
    light.outerCutOff = glm::cos(glm::radians(outerDegrees));
    return light;
  }
  Light withRange(float worldUnits) const {
    Light light = *this;
    light.range = worldUnits;
    return light;
  }
  Light withShadows(float worldUnits = 25.0f) const {
    Light light = *this;
    light.castShadows = true;
    light.shadowRange = worldUnits;
    return light;
  }
  Light(LightType type, glm::vec3 position, glm::vec3 direction, glm::vec3 color, float intensity = 1.0f,
        float cutOff = glm::cos(glm::radians(12.5f)), float outerCutOff = glm::cos(glm::radians(17.5f)))
      : type(type), position(position), direction(direction), color(color), intensity(intensity), cutOff(cutOff),
        outerCutOff(outerCutOff) {}
};
