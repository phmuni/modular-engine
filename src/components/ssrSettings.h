#pragma once
// Settings for screen-space reflections (SSR), apart from what draws them (rendering/ssr.h) so that components and
// serialization can use them alone

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

enum class SsrQuality { Low, Medium, High }; // 16, 32, 64 ray steps (plus 5 refinement steps)

inline int ssrStepCount(SsrQuality quality) {
  switch (quality) {
  case SsrQuality::Low:
    return 16;
  case SsrQuality::High:
    return 64;
  default:
    return 32;
  }
}

inline const char *ssrQualityName(SsrQuality quality) {
  switch (quality) {
  case SsrQuality::Low:
    return "low";
  case SsrQuality::High:
    return "high";
  default:
    return "medium";
  }
}

// "low", "medium" or "high" (any case); nothing for another word
inline std::optional<SsrQuality> ssrQualityFromName(std::string_view name) {
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  if (lower == "low")
    return SsrQuality::Low;
  if (lower == "medium")
    return SsrQuality::Medium;
  if (lower == "high")
    return SsrQuality::High;
  return std::nullopt;
}

// What belongs to the scene: its Skybox keeps them (Skybox::ssr)
struct SsrSceneSettings {
  float maxDistance = 30.0f; // world units a reflection ray travels
  float thickness = 0.3f;    // how thick the depth buffer's surfaces are taken to be, in world units
  float maxRoughness = 0.5f; // rougher surfaces get no SSR (fully from 0.6 of this down, faded to 0 at it)
  float intensity = 1.0f;    // 0..1: how much SSR replaces the probes where it found something

  static constexpr float kMinMaxDistance = 1.0f;
  static constexpr float kMaxMaxDistance = 200.0f;
  static constexpr float kMinThickness = 0.01f;
  static constexpr float kMaxThickness = 5.0f;
  static constexpr float kMinMaxRoughness = 0.0f;
  static constexpr float kMaxMaxRoughness = 1.0f;
  static constexpr float kMaxIntensity = 1.0f;

  // The same settings within their limits; NaN or infinite values return to the defaults.
  SsrSceneSettings clamped() const {
    const auto within = [](float value, float low, float high, float fallback) {
      return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    };
    SsrSceneSettings result;
    result.maxDistance = within(maxDistance, kMinMaxDistance, kMaxMaxDistance, 30.0f);
    result.thickness = within(thickness, kMinThickness, kMaxThickness, 0.3f);
    result.maxRoughness = within(maxRoughness, kMinMaxRoughness, kMaxMaxRoughness, 0.5f);
    result.intensity = within(intensity, 0.0f, kMaxIntensity, 1.0f);
    return result;
  }

  friend bool operator==(const SsrSceneSettings &a, const SsrSceneSettings &b) {
    return a.maxDistance == b.maxDistance && a.thickness == b.thickness && a.maxRoughness == b.maxRoughness &&
           a.intensity == b.intensity;
  }
  friend bool operator!=(const SsrSceneSettings &a, const SsrSceneSettings &b) { return !(a == b); }
};

// All of them: the scene's, and what is the player's, as it depends on the machine and not on the level
struct SsrSettings : SsrSceneSettings {
  SsrQuality quality = SsrQuality::Medium;
  bool halfResolution = true; // traced at half the render size, then brought up to it with a depth-aware upsample

  // The part a scene keeps
  const SsrSceneSettings &scene() const { return *this; }
  // The same with the scene's part replaced
  SsrSettings withScene(const SsrSceneSettings &scene) const {
    SsrSettings result = *this;
    static_cast<SsrSceneSettings &>(result) = scene;
    return result;
  }

  SsrSettings clamped() const {
    SsrSettings result = withScene(SsrSceneSettings::clamped());
    if (result.quality != SsrQuality::Low && result.quality != SsrQuality::Medium && result.quality != SsrQuality::High)
      result.quality = SsrQuality::Medium;
    return result;
  }
};
