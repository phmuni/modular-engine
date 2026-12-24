// Clustered forward lighting: light ranges, and the clusters each light touches.

#include "rendering/clusteredLights.h"
#include "gpu/gpu.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace {
// Not in the function that uses them: MSVC does not take a local constant as an array's size in a generic lambda
constexpr uint32_t kTiles = EngineConfig::CLUSTER_GRID_X * EngineConfig::CLUSTER_GRID_Y, kNone = ~0u;
constexpr int kClusterCount =
    EngineConfig::CLUSTER_GRID_X * EngineConfig::CLUSTER_GRID_Y * EngineConfig::CLUSTER_GRID_Z;
static_assert(EngineConfig::MAX_CLUSTERED_LIGHTS <= shaders::kLampHasShadow); // the bits below are a lamp's number
} // namespace

float lightRange(float constant, float linear, float quadratic, float brightness) {
  // brightness / (c + l d + q d^2) = threshold  ->  q d^2 + l d - k = 0 with k = brightness / threshold - c
  const float k = std::max(brightness, 0.0f) / EngineConfig::LIGHT_RANGE_THRESHOLD - constant;
  if (k <= 0.0f)
    return 0.0f;
  linear = std::max(linear, 0.0f);
  quadratic = std::max(quadratic, 0.0f);
  const float denominator = linear + std::sqrt(linear * linear + 4.0f * quadratic * k);
  if (denominator < 1e-9f)
    return EngineConfig::LIGHT_MAX_RANGE;
  return std::min(2.0f * k / denominator, EngineConfig::LIGHT_MAX_RANGE); // the root, in its stable form
}

float lightWindow(float distance, float range) {
  if (range <= 0.0f || distance >= range)
    return 0.0f;
  const float ratio = distance / range;
  const float falloff = 1.0f - ratio * ratio * ratio * ratio;
  return falloff * falloff;
}

float lightAttenuation(float distance, float range) {
  if (range <= 0.0f)
    return 0.0f;
  const float ratio = distance / (range * EngineConfig::LIGHT_CORE_FRACTION);
  return lightWindow(distance, range) / (1.0f + ratio * ratio);
}

int ClusteredLights::sliceOf(float depth) const {
  const int slice = static_cast<int>(std::floor(std::log2(std::max(depth, 1e-6f)) * m_zScale + m_zBias));
  return std::clamp(slice, 0, EngineConfig::CLUSTER_GRID_Z - 1);
}

void ClusteredLights::updateClusterBounds(const glm::mat4 &projection) {
  const float p22 = projection[2][2], p32 = projection[3][2];
  const glm::vec4 key(projection[0][0], projection[1][1], p32 / p22, p32 / (p22 + 1.0f));
  m_p00 = key.x;
  m_p11 = key.y;
  m_near = std::max(key.z, 1e-4f);
  m_far = std::max(key.w, m_near * 1.001f);
  m_zScale = static_cast<float>(EngineConfig::CLUSTER_GRID_Z) / std::log2(m_far / m_near);
  m_zBias = -std::log2(m_near) * m_zScale;
  if (key == m_boundsKey && !m_slices.empty())
    return;
  m_boundsKey = key;
  constexpr int gx = EngineConfig::CLUSTER_GRID_X, gy = EngineConfig::CLUSTER_GRID_Y, gz = EngineConfig::CLUSTER_GRID_Z;
  m_slices.resize(gz);
  m_columns.resize(gz * gx);
  m_rows.resize(gz * gy);
  for (int z = 0; z < gz; ++z) {
    const float d0 = m_near * std::pow(m_far / m_near, static_cast<float>(z) / gz);
    const float d1 = m_near * std::pow(m_far / m_near, static_cast<float>(z + 1) / gz);
    m_slices[z] = {-d1, -d0};
    // A point at depth d and screen position n is at n * d / P in view space: the extremes are at the corners
    const auto across = [&](int tile, int tiles, float scale) {
      const float n0 = -1.0f + 2.0f * tile / tiles, n1 = -1.0f + 2.0f * (tile + 1) / tiles;
      const auto [low, high] = std::minmax({n0 * d0, n0 * d1, n1 * d0, n1 * d1});
      return Span{low / scale, high / scale};
    };
    for (int x = 0; x < gx; ++x)
      m_columns[z * gx + x] = across(x, gx, m_p00);
    for (int y = 0; y < gy; ++y)
      m_rows[z * gy + y] = across(y, gy, m_p11);
  }
}

namespace {
// The tiles along one screen axis a sphere can touch: its center's offset and depth in view space, radius, the
// projection's scale for the axis and the tile count. Seen from the camera the sphere is a cone between two tangent
// directions; false when it is entirely off one side.
bool tileRange(float offset, float depth, float radius, float scale, int tiles, int &first, int &last) {
  const float distance = std::sqrt(offset * offset + depth * depth);
  if (depth <= radius || distance <= radius) { // the camera is inside the sphere or it reaches behind: all tiles
    first = 0;
    last = tiles - 1;
    return true;
  }
  const float center = std::atan2(offset, depth);
  const float half = std::asin(radius / distance);
  const float low = std::tan(center - half) * scale;
  const float high = std::tan(center + half) * scale;
  if (high < -1.0f || low > 1.0f)
    return false;
  first = std::clamp(static_cast<int>(std::floor((low * 0.5f + 0.5f) * tiles)), 0, tiles - 1);
  last = std::clamp(static_cast<int>(std::floor((high * 0.5f + 0.5f) * tiles)), 0, tiles - 1);
  return true;
}
} // namespace

namespace {
// What the clusters' lists have of a light: its number, and what there is to read of it
uint32_t entryOf(const std::vector<shaders::LightData> &lights, uint32_t number) {
  const shaders::LightData &light = lights[number];
  return number | (light.coneScale != 0.0f ? shaders::kLampHasCone : 0) |
         (light.shadowSlot >= 0 || light.bakedShadow >= 0 ? shaders::kLampHasShadow : 0);
}
} // namespace

void ClusteredLights::build(const glm::mat4 &view, const glm::mat4 &projection, glm::ivec2 size,
                            const std::vector<shaders::LightData> &directional,
                            const std::vector<shaders::LightData> &lights, shaders::FrameData &frame) {
  const auto start = std::chrono::steady_clock::now();
  updateClusterBounds(projection);
  constexpr int gx = EngineConfig::CLUSTER_GRID_X, gy = EngineConfig::CLUSTER_GRID_Y;

  m_runs.clear();
  m_grid.assign(kClusterCount, glm::uvec2(0));
  for (size_t i = 0; i < lights.size(); ++i) {
    const float radius = 1.0f / lights[i].inverseRange;
    const glm::vec3 center = glm::vec3(view * glm::vec4(lights[i].position, 1.0f));
    const float depth = -center.z;
    if (depth + radius < m_near || depth - radius > m_far)
      continue;
    int x0, x1, y0, y1;
    if (!tileRange(center.x, depth, radius, m_p00, gx, x0, x1) ||
        !tileRange(center.y, depth, radius, m_p11, gy, y0, y1))
      continue;
    const int z0 = sliceOf(std::max(depth - radius, m_near));
    const int z1 = sliceOf(std::min(depth + radius, m_far));
    const float radiusSquared = radius * radius;
    // The square of the distance to a cluster's box is a sum of one term for each axis, and a term is the same for a
    // whole slice, row or column. Along a row it falls and then rises: the clusters in reach are next to each other.
    for (int z = z0; z <= z1; ++z) {
      const float alongZ = m_slices[z].squareTo(center.z);
      float alongX[gx];
      for (int x = x0; x <= x1; ++x)
        alongX[x] = m_columns[z * gx + x].squareTo(center.x);
      for (int y = y0; y <= y1; ++y) {
        const float alongY = m_rows[z * gy + y].squareTo(center.y);
        const auto tooFar = [&](int x) { return alongX[x] + alongY + alongZ > radiusSquared; };
        int first = x0, last = x1;
        while (first <= last && tooFar(first))
          ++first;
        while (last > first && tooFar(last))
          --last;
        if (first > last)
          continue;
        const int row = (z * gy + y) * gx;
        m_runs.push_back(
            {static_cast<uint32_t>(row + first), static_cast<uint32_t>(last - first + 1), static_cast<uint32_t>(i)});
        for (int x = first; x <= last; ++x)
          ++m_grid[row + x].y;
      }
    }
  }

  // Each cluster's list starts where the previous one ends
  uint32_t used = 0;
  for (glm::uvec2 &cluster : m_grid) {
    cluster.x = used;
    used += cluster.y;
    cluster.y = 0; // counted again as it fills
  }
  const gpu::Slice list = gpu::allocate(std::max<size_t>(used, 1) * sizeof(uint32_t));
  auto *entries = static_cast<uint32_t *>(list.data);
  for (const Run &run : m_runs) {
    const uint32_t entry = entryOf(lights, run.light);
    for (uint32_t cluster = run.cluster; cluster < run.cluster + run.count; ++cluster)
      entries[m_grid[cluster].x + m_grid[cluster].y++] = entry;
  }

  frame.directionalLights = gpu::allocate(directional.data(), directional.size()).address;
  frame.directionalCount = static_cast<int>(directional.size());
  const gpu::Slice lamps = gpu::allocate(std::max<size_t>(lights.size(), 1) * sizeof(shaders::LampData));
  for (size_t i = 0; i < lights.size(); ++i)
    static_cast<shaders::LampData *>(lamps.data)[i] = {glm::vec4(lights[i].position, lights[i].inverseRange),
                                                       glm::vec4(lights[i].radiance, 0.0f)};
  frame.lamps = lamps.address;
  frame.lampDetails = gpu::allocate(lights.data(), lights.size()).address;
  frame.clusters = gpu::allocate(m_grid.data(), m_grid.size()).address;
  frame.clusterLamps = list.address;
  frame.clusterTiles = glm::vec2(gx, gy) / glm::vec2(glm::max(size, 1));
  frame.clusterSlices = glm::vec2(m_zScale, m_zBias);

  m_stats.lights = static_cast<int>(lights.size());
  m_stats.directional = frame.directionalCount;
  m_stats.pairs = static_cast<int>(used);
  m_stats.buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

ClusteredLights::Tiles ClusteredLights::tiles(const std::vector<shaders::LightData> &lights) {
  glm::uvec2 grid[kTiles] = {};
  // The runs come a light at a time, so one that is in a tile already was the last to be put there
  const auto forEach = [&](auto &&visit) {
    uint32_t latest[kTiles];
    std::fill(std::begin(latest), std::end(latest), kNone);
    for (const Run &run : m_runs)
      for (uint32_t cluster = run.cluster; cluster < run.cluster + run.count; ++cluster)
        if (const uint32_t tile = cluster % kTiles; std::exchange(latest[tile], run.light) != run.light)
          visit(tile, run.light);
  };
  forEach([&](uint32_t tile, uint32_t) { ++grid[tile].y; });
  uint32_t used = 0;
  for (glm::uvec2 &tile : grid) {
    tile.x = used;
    used += std::exchange(tile.y, 0);
  }
  const gpu::Slice list = gpu::allocate(std::max<size_t>(used, 1) * sizeof(uint32_t));
  forEach([&](uint32_t tile, uint32_t light) {
    static_cast<uint32_t *>(list.data)[grid[tile].x + grid[tile].y++] = entryOf(lights, light);
  });
  return {gpu::allocate(grid, kTiles).address, list.address};
}
