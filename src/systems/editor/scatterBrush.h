#pragma once
// The math of the editor's scatter brush (Scatter window), apart from the editor: how many instances a dab of the
// brush wants, where they go in the brush's circle without crowding each other or those already there, and how each
// one is turned and sized. Pure functions of vectors and a random generator, so they are tested without a window.

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <random>
#include <vector>

namespace scatterBrush {

struct Settings {
  float radius = 4.0f;       // of the brush, in meters
  float density = 4.0f;      // instances per 100 square meters
  float spacing = 1.0f;      // the least distance between two instances, across the ground (x, z)
  float scaleMin = 0.8f;     // uniform scale picked between the two
  float scaleMax = 1.2f;
  bool randomYaw = true;     // a random turn about the vertical
  float alignToNormal = 0.0f; // 0 upright, 1 leaning with the surface (a rock on a slope)
  float maxSlope = 45.0f;    // degrees: steeper ground gets nothing
  float sink = 0.0f;         // how far into the ground each instance goes (roots under a slope)
};

// How many instances a circle of the brush holds at the density (rounded, at least 1 for any density above 0)
int targetCount(float radius, float density);

// Up to `count` points in the circle (x, z) at least `spacing` from each other and from `existing`; tries a few
// times per point and gives fewer when the circle is full
std::vector<glm::vec2> samplePoints(const glm::vec2 &center, float radius, int count, float spacing,
                                    const std::vector<glm::vec2> &existing, std::mt19937 &rng);

// Whether ground facing `normal` is gentle enough for the settings
bool slopeAllowed(const glm::vec3 &normal, float maxSlopeDegrees);

// The rotation of an instance: `yawDegrees` about its own up, its up between the world's and the surface `normal`
// by `align` (0 to 1)
glm::quat instanceRotation(const glm::vec3 &normal, float align, float yawDegrees);

// A uniform scale between the two (either order)
float randomScale(float low, float high, std::mt19937 &rng);

} // namespace scatterBrush
