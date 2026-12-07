// The math of the editor's scatter brush (systems/editor/scatterBrush.h): how many instances a circle holds, where
// they go without crowding, which slopes take them, and how they turn and size.

#include "systems/editor/scatterBrush.h"
#include "testing.h"
#include <glm/gtc/quaternion.hpp>

using namespace scatterBrush;

TEST_CASE(scatter_brush_target_count_follows_area_and_density) {
  // 4 per 100 m2 over a circle of radius 10 (314 m2): 13 (rounded)
  CHECK_EQ(targetCount(10.0f, 4.0f), 13);
  CHECK_EQ(targetCount(1.0f, 1.0f), 1); // any density above 0 asks for one at least
  CHECK_EQ(targetCount(5.0f, 0.0f), 0);
  CHECK_EQ(targetCount(0.0f, 10.0f), 0);
}

TEST_CASE(scatter_brush_points_stay_in_the_circle_and_apart) {
  std::mt19937 rng(7);
  const glm::vec2 center(3.0f, -2.0f);
  const std::vector<glm::vec2> existing{center, center + glm::vec2(1.5f, 0.0f)};
  const std::vector<glm::vec2> points = samplePoints(center, 4.0f, 10, 1.0f, existing, rng);
  CHECK(points.size() >= 8); // a circle of radius 4 has room for 10 a meter apart
  for (size_t i = 0; i < points.size(); ++i) {
    CHECK(glm::distance(points[i], center) <= 4.0f + 1e-4f);
    for (const glm::vec2 &other : existing)
      CHECK(glm::distance(points[i], other) >= 1.0f - 1e-4f);
    for (size_t j = i + 1; j < points.size(); ++j)
      CHECK(glm::distance(points[i], points[j]) >= 1.0f - 1e-4f);
  }
}

TEST_CASE(scatter_brush_full_circle_gives_fewer_points) {
  // A radius of 1 holds only a few points 1.5 apart: asking for 50 gives what fits, not 50
  std::mt19937 rng(3);
  const std::vector<glm::vec2> points = samplePoints(glm::vec2(0.0f), 1.0f, 50, 1.5f, {}, rng);
  CHECK(!points.empty());
  CHECK(points.size() <= 4);
  CHECK(samplePoints(glm::vec2(0.0f), 1.0f, 0, 1.0f, {}, rng).empty());
}

TEST_CASE(scatter_brush_same_seed_same_points) {
  std::mt19937 a(11), b(11);
  const auto first = samplePoints(glm::vec2(0.0f), 5.0f, 6, 1.0f, {}, a);
  const auto second = samplePoints(glm::vec2(0.0f), 5.0f, 6, 1.0f, {}, b);
  CHECK_EQ(first.size(), second.size());
  for (size_t i = 0; i < first.size() && i < second.size(); ++i)
    CHECK_NEAR(first[i], second[i], 1e-6f);
}

TEST_CASE(scatter_brush_slope_limit) {
  CHECK(slopeAllowed(glm::vec3(0, 1, 0), 45.0f));
  CHECK(slopeAllowed(glm::vec3(0, 2, 0), 0.0f)); // not normalized: still flat
  const glm::vec3 thirty(std::sin(glm::radians(30.0f)), std::cos(glm::radians(30.0f)), 0.0f);
  CHECK(slopeAllowed(thirty, 45.0f));
  CHECK(!slopeAllowed(thirty, 20.0f));
  CHECK(!slopeAllowed(glm::vec3(1, 0, 0), 89.0f)); // a wall
  CHECK(slopeAllowed(glm::vec3(1, 0, 0), 90.0f));
  CHECK(!slopeAllowed(glm::vec3(0, -1, 0), 90.0f)); // a ceiling
  CHECK(!slopeAllowed(glm::vec3(0.0f), 90.0f));
}

TEST_CASE(scatter_brush_rotation_leans_with_the_ground) {
  const glm::vec3 up(0, 1, 0);
  const glm::vec3 slope = glm::normalize(glm::vec3(1, 1, 0)); // 45 degrees
  // Upright: the instance's up stays the world's whatever the ground, and the yaw turns it about it
  CHECK_NEAR(instanceRotation(slope, 0.0f, 90.0f) * up, up, 1e-5f);
  CHECK_NEAR(instanceRotation(slope, 0.0f, 90.0f) * glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), 1e-5f);
  // Fully aligned: its up is the normal, whatever the yaw
  CHECK_NEAR(instanceRotation(slope, 1.0f, 0.0f) * up, slope, 1e-5f);
  CHECK_NEAR(instanceRotation(slope, 1.0f, 137.0f) * up, slope, 1e-5f);
  // Half way: 22.5 degrees from up, toward the slope
  const glm::vec3 half = instanceRotation(slope, 0.5f, 0.0f) * up;
  CHECK_NEAR(glm::degrees(std::acos(glm::dot(half, up))), 22.5f, 1e-3f);
  CHECK(half.x > 0.0f);
  // Flat ground: only the yaw
  CHECK_NEAR(instanceRotation(up, 1.0f, 0.0f) * glm::vec3(1, 0, 0), glm::vec3(1, 0, 0), 1e-5f);
}

TEST_CASE(scatter_brush_random_scale_in_range) {
  std::mt19937 rng(5);
  for (int i = 0; i < 100; ++i) {
    const float scale = randomScale(1.2f, 0.8f, rng); // either order
    CHECK(scale >= 0.8f && scale <= 1.2f);
  }
  CHECK_NEAR(randomScale(1.5f, 1.5f, rng), 1.5f, 1e-6f);
}
