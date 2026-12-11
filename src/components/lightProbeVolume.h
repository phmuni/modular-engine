#pragma once
// Light probe volume: a box with a grid of points that remember the light reaching them, baked in the editor (Lighting >
// Bake Lighting) from the static models (Model::staticMode) and the mixed and baked lights (Light::mode). Everything inside the
// box but the lightmapped models (Lightmap) takes its ambient light from the points around it: the light that bounced off
// the walls, the sky seen through a window, and all of the baked lights' when the scene has a lightmap. Without a baked
// file it does nothing.
//
// Put it on an entity with a Transform: the box is centered there, in world units, aligned to the world axes (the
// entity's rotation and scale do not turn or stretch it). Reflections are the Cubemap component's.

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <string>

struct LightProbeVolume {
  glm::vec3 size{10.0f, 4.0f, 10.0f};
  float spacing = 2.0f;       // distance between the points, about: they are spread evenly from face to face
  float blendDistance = 1.0f; // how far inside the box's faces it fades from nothing to full strength
  float intensity = 1.0f;
  std::string bakedPath; // relative to assets/ like other assets; empty: not baked

  static constexpr int kMaxPerAxis = 64;
  static constexpr int kMaxPoints = 4096;
  // Points along each axis, at least 2; a spacing too fine for kMaxPoints is widened
  static glm::ivec3 pointCounts(const glm::vec3 &size, float spacing) {
    float step = std::isfinite(spacing) ? std::max(spacing, 0.1f) : 2.0f;
    for (;;) {
      glm::ivec3 counts;
      for (int axis = 0; axis < 3; ++axis) {
        const float length = std::isfinite(size[axis]) ? std::clamp(size[axis], 0.0f, 10000.0f) : 0.0f;
        counts[axis] = std::clamp(static_cast<int>(std::ceil(length / step - 1e-3f)) + 1, 2, kMaxPerAxis);
      }
      if (counts.x * counts.y * counts.z <= kMaxPoints)
        return counts;
      step *= 1.1f;
    }
  }
  glm::ivec3 pointCounts() const { return pointCounts(size, spacing); }
};
