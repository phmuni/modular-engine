#pragma once
// How bright a light is at a moment: its flicker (Light::flicker) and dimmer. The same for the light itself, in real
// time, and for what it bounced when the lighting was baked, so the two go together.

#include "components/light.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

// A light as a bake knew it, to find it again in the scene
struct BakedLightId {
  LightType type = LightType::Point;
  glm::vec3 position{0.0f}, direction{0.0f}; // in the world; the direction has length 1
  bool matches(LightType otherType, const glm::vec3 &otherPosition, const glm::vec3 &otherDirection) const {
    if (type != otherType)
      return false;
    if (type != LightType::Point && glm::length(glm::normalize(otherDirection) - direction) > 2e-3f)
      return false;
    return type == LightType::Directional || glm::length(otherPosition - position) <= 5e-3f;
  }
};

// From 0 to 1, repeatable, and nothing like its neighbors
inline float flickerRandom(uint32_t seed, int32_t step) {
  uint32_t h = seed * 2654435761u ^ (static_cast<uint32_t>(step) + 0x9e3779b9u) * 3266489917u;
  h = (h ^ (h >> 15)) * 2246822519u;
  h = (h ^ (h >> 13)) * 3266489917u;
  return static_cast<float>((h ^ (h >> 16)) >> 8) * (1.0f / 16777216.0f);
}

// What the light's intensity is multiplied by. `seed` sets lights of the same settings apart (the entity); `time` in
// seconds.
inline float lightBrightness(const Light &light, uint32_t seed, float time) {
  const float dimmer = std::isfinite(light.dimmer) ? std::clamp(light.dimmer, 0.0f, 100.0f) : 1.0f;
  const float amount = std::isfinite(light.flickerAmount) ? std::clamp(light.flickerAmount, 0.0f, 1.0f) : 0.0f;
  const float speed = std::isfinite(light.flickerSpeed) ? std::clamp(light.flickerSpeed, 0.0f, 100.0f) : 1.0f;
  // Lights start at different moments; the remainder keeps the float's precision over hours
  const double t = static_cast<double>(time) * speed + flickerRandom(seed, -1) * 64.0;
  auto noise = [&](double at, uint32_t which) { // smooth, from 0 to 1
    const double floor = std::floor(at);
    const int32_t step = static_cast<int32_t>(static_cast<int64_t>(floor) & 0x7fffffff);
    const float x = static_cast<float>(at - floor), smooth = x * x * (3.0f - 2.0f * x);
    return flickerRandom(seed + which, step) * (1.0f - smooth) + flickerRandom(seed + which, step + 1) * smooth;
  };
  switch (light.flicker) {
  case LightFlicker::Torch:
    return dimmer * (1.0f - amount * (0.65f * noise(t * 7.0, 101u) + 0.35f * noise(t * 17.0, 211u)));
  case LightFlicker::Pulse:
    return dimmer * (1.0f - amount * (0.5f - 0.5f * static_cast<float>(std::cos(t * 6.283185307179586))));
  case LightFlicker::Faulty: { // on, with fits: a stretch of time now and then, in which it goes off and on
    const bool fit =
        flickerRandom(seed + 307u, static_cast<int32_t>(static_cast<int64_t>(t * 0.8) & 0x7fffffff)) > 0.6f;
    const bool off =
        flickerRandom(seed + 401u, static_cast<int32_t>(static_cast<int64_t>(t * 14.0) & 0x7fffffff)) > 0.5f;
    return dimmer * (fit && off ? 1.0f - amount : 1.0f);
  }
  case LightFlicker::None:
  case LightFlicker::Script:
    break;
  }
  return dimmer;
}
