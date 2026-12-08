#include "systems/editor/scatterBrush.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace scatterBrush {

int targetCount(float radius, float density) {
  if (!(radius > 0.0f) || !(density > 0.0f)) // NaN too
    return 0;
  // In double and capped: a typed-in radius or density (Ctrl+click) must not overflow the int
  const double wanted = glm::pi<double>() * radius * radius * density / 100.0;
  return std::max(1, static_cast<int>(std::min(std::round(wanted), 1e6)));
}

std::vector<glm::vec2> samplePoints(const glm::vec2 &center, float radius, int count, float spacing,
                                    const std::vector<glm::vec2> &existing, std::mt19937 &rng) {
  std::vector<glm::vec2> points;
  if (count <= 0 || !(radius > 0.0f))
    return points;
  std::uniform_real_distribution<float> unit(0.0f, 1.0f);
  const float spacingSquared = spacing * spacing;
  const auto crowded = [&](const glm::vec2 &point) {
    if (spacing <= 0.0f)
      return false;
    const auto near = [&](const glm::vec2 &other) {
      const glm::vec2 d = other - point;
      return glm::dot(d, d) < spacingSquared;
    };
    return std::any_of(existing.begin(), existing.end(), near) || std::any_of(points.begin(), points.end(), near);
  };
  const int tries = count * 12;
  for (int attempt = 0; attempt < tries && static_cast<int>(points.size()) < count; ++attempt) {
    // Uniform over the disc: the square root keeps the edge from being thinner than the middle
    const float distance = radius * std::sqrt(unit(rng));
    const float angle = unit(rng) * glm::two_pi<float>();
    const glm::vec2 point = center + distance * glm::vec2(std::cos(angle), std::sin(angle));
    if (!crowded(point))
      points.push_back(point);
  }
  return points;
}

bool slopeAllowed(const glm::vec3 &normal, float maxSlopeDegrees) {
  const float length = glm::length(normal);
  if (length < 1e-6f)
    return false;
  return normal.y / length >= std::cos(glm::radians(std::clamp(maxSlopeDegrees, 0.0f, 90.0f))) - 1e-5f;
}

glm::quat instanceRotation(const glm::vec3 &normal, float align, float yawDegrees) {
  const glm::quat yaw = glm::angleAxis(glm::radians(yawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
  const float length = glm::length(normal);
  if (length < 1e-6f || align <= 0.0f)
    return yaw;
  const glm::vec3 up(0.0f, 1.0f, 0.0f);
  const glm::vec3 target = normal / length;
  // The shortest turn from up to the normal, a part of it, then the yaw about the instance's own up
  const float cosine = std::clamp(glm::dot(up, target), -1.0f, 1.0f);
  const glm::vec3 axis = glm::cross(up, target);
  glm::quat lean(1.0f, 0.0f, 0.0f, 0.0f);
  if (glm::length(axis) > 1e-6f)
    lean = glm::angleAxis(std::acos(cosine) * std::min(align, 1.0f), glm::normalize(axis));
  else if (cosine < 0.0f) // upside down: any axis across
    lean = glm::angleAxis(glm::pi<float>() * std::min(align, 1.0f), glm::vec3(1.0f, 0.0f, 0.0f));
  return lean * yaw;
}

float randomScale(float low, float high, std::mt19937 &rng) {
  if (low > high)
    std::swap(low, high);
  if (high - low < 1e-6f)
    return low;
  return std::uniform_real_distribution<float>(low, high)(rng);
}

} // namespace scatterBrush
