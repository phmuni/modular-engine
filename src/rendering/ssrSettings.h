#pragma once
// Settings for screen-space reflections (SSR), kept separate from OpenGL headers so components and serialization can
// use them without pulling in GLAD.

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

struct SsrSettings {
  SsrQuality quality = SsrQuality::Medium;
  float maxDistance = 30.0f;  // world units a reflection ray travels
  float thickness = 0.3f;     // how thick the depth buffer's surfaces are taken to be, in world units
  float maxRoughness = 0.5f;  // rougher surfaces get no SSR (fully from 0.6 of this down, faded to 0 at it)
  float intensity = 1.0f;     // 0..1: how much SSR replaces the probes where it found something
  bool halfResolution = true; // traced at half the render size, then brought up to it with a depth-aware upsample

  static constexpr float kMinMaxDistance = 1.0f;
  static constexpr float kMaxMaxDistance = 200.0f;
  static constexpr float kMinThickness = 0.01f;
  static constexpr float kMaxThickness = 5.0f;
  static constexpr float kMinMaxRoughness = 0.0f;
  static constexpr float kMaxMaxRoughness = 1.0f;
  static constexpr float kMaxIntensity = 1.0f;

  // The same settings within their limits; NaN or infinite values return to the defaults.
  SsrSettings clamped() const {
    const auto within = [](float value, float low, float high, float fallback) {
      return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    };
    SsrSettings result = *this;
    if (result.quality != SsrQuality::Low && result.quality != SsrQuality::Medium && result.quality != SsrQuality::High)
      result.quality = SsrQuality::Medium;
    result.maxDistance = within(maxDistance, kMinMaxDistance, kMaxMaxDistance, 30.0f);
    result.thickness = within(thickness, kMinThickness, kMaxThickness, 0.3f);
    result.maxRoughness = within(maxRoughness, kMinMaxRoughness, kMaxMaxRoughness, 0.5f);
    result.intensity = within(intensity, 0.0f, kMaxIntensity, 1.0f);
    return result;
  }
};
