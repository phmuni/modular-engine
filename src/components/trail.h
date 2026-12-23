#pragma once
// A ribbon left behind by an edge that moves: a sword's swing, a projectile, a dash. The edge goes from `start` to
// `tip` in the entity's space (scaled by its Transform); while `active` it leaves a point every frame, and each fades
// over `lifetime`. See TrailSystem.

#include <glm/glm.hpp>
#include <vector>

// Where the edge was, in world space, and for how long that has been
struct TrailPoint {
  glm::vec3 start{0.0f};
  glm::vec3 tip{0.0f};
  float age = 0.0f;
  bool first = false; // a ribbon begins here: nothing joins it to the point before
};

struct Trail {
  glm::vec3 start{0.0f, -0.1f, 0.0f};
  glm::vec3 tip{0.0f, 0.1f, 0.0f};
  float lifetime = 0.2f;                        // seconds
  glm::vec4 startColor{1.0f, 1.0f, 1.0f, 0.6f}; // at the edge
  glm::vec4 endColor{1.0f, 1.0f, 1.0f, 0.0f};   // where it ends
  bool additive = true;                         // glows; false: covers what is behind
  bool active = true;                           // false: leaves no more, and what there is fades

  // Runtime state, not saved: oldest first
  std::vector<TrailPoint> points;
  bool open = false; // the next point goes on with the last ribbon
};
