#pragma once
// Clustered forward lighting. Point and spot lights are not looped over by every pixel: the view frustum is cut into
// CLUSTER_GRID_X x CLUSTER_GRID_Y screen tiles and CLUSTER_GRID_Z depth slices (exponential, so the slices stay about
// as deep as they are wide), the CPU finds the clusters each light's sphere of influence touches, and the lit shader
// loops over the lights of its pixel's cluster only.
//
// The lights, the grid and the lists are in the frame's memory, where the lit shader reads them by the addresses that
// build() puts into a shaders::FrameData.
// A point or spot light has a `range` (Light::range) and its attenuation is windowed to reach exactly 0 there.

#include "foundation/config.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <glm/glm.hpp>
#include <vector>

// LEGACY (scene format 1): the distance a light with the old attenuation 1 / (constant + linear d + quadratic d^2)
// reached: where its brightness (the larger of its color's channels times intensity + ambient) times that falls to
// EngineConfig::LIGHT_RANGE_THRESHOLD, at most LIGHT_MAX_RANGE. 0 for a light that is below the threshold even at its
// center. Only the migration of old scene files uses it, to turn the three constants into a `range`.
float lightRange(float constant, float linear, float quadratic, float brightness);
// The smooth window that takes the attenuation to exactly 0 at the range: (1 - (d/r)^4)^2, 0 from r on (the lit
// shader does the same). Close to the light it is 1 to within 0.02% (d < r / 10).
float lightWindow(float distance, float range);
// The attenuation of a point or spot light at `distance`: inverse-square-like, softened near the light so it is 1 at
// the light, and windowed to exactly 0 at `range`:  lightWindow(d, range) / (1 + (d / (range *
// LIGHT_CORE_FRACTION))^2). The lit shader does the same.
float lightAttenuation(float distance, float range);

class ClusteredLights {
public:
  struct Stats {
    int lights = 0; // point and spot lights
    int directional = 0;
    int pairs = 0;        // (light, cluster) pairs: the entries of the clusters' lists
    double buildMs = 0.0; // the CPU time of the last build
  };

  // Finds the clusters each of `lights` touches in a view of the given render size, and gives `frame` the lights
  void build(const glm::mat4 &view, const glm::mat4 &projection, glm::ivec2 size,
             const std::vector<shaders::LightData> &directional, const std::vector<shaders::LightData> &lights,
             shaders::FrameData &frame);
  const Stats &stats() const { return m_stats; }

  // For what looks along a whole ray instead of at a place: the lights of each screen tile's clusters together, in the
  // frame's memory. After build(), with the same lights.
  struct Tiles {
    uint64_t tiles = 0; // a glm::uvec2 for each: where its lights begin, and how many
    uint64_t list = 0;  // as FrameData::clusterLamps
  };
  Tiles tiles(const std::vector<shaders::LightData> &lights);

private:
  void updateClusterBounds(const glm::mat4 &projection);
  int sliceOf(float depth) const;

  // The view-space box of every cluster, an axis at a time: a slice's along z, and in it each column's along x and each
  // row's along y. Made again when the projection changes.
  struct Span {
    float low, high;
    float squareTo(float at) const { // of the distance
      const float away = std::clamp(at, low, high) - at;
      return away * away;
    }
  };
  std::vector<Span> m_slices, m_columns, m_rows;
  glm::vec4 m_boundsKey{0.0f}; // P[0][0], P[1][1], near, far the bounds were made for
  float m_near = 0.1f, m_far = 100.0f, m_p00 = 1.0f, m_p11 = 1.0f;
  float m_zScale = 1.0f, m_zBias = 0.0f;

  // Scratch, kept between builds
  struct Run { // of clusters next to each other that a light touches
    uint32_t cluster, count, light;
  };
  std::vector<Run> m_runs;
  std::vector<glm::uvec2> m_grid; // a cluster's first entry and how many
  Stats m_stats;
};
