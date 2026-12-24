#include "rendering/occlusionBuffer.h"
#include <algorithm>
#include <cmath>

namespace {
// How much nearer than a box's nearest point an occluder must be to hide it: the occluders are drawn from the mesh's
// level-0 triangles while the model may be drawn at a coarser level of detail (under a pixel of difference), and the
// nearness is interpolated in floats
constexpr float kNearnessMargin = 0.002f;
// How far past an edge a pixel center still counts as inside it, in pixels: two triangles that share an edge compute it
// with the vertices in the other order, and must not leave a crack of rounding between them
constexpr double kEdgeTolerance = 1e-6;
// A box whose rectangle spans more texels than this at a level is tested at the next, coarser one
constexpr int kMaxTexelsAcross = 4;
} // namespace

bool OcclusionBuffer::begin(const glm::mat4 &view, const glm::mat4 &projection, float nearPlane) {
  m_view = view;
  m_projection = projection;
  m_near = nearPlane;
  // A perspective projection (right handed, as glm::perspective makes it): w is the distance along the view
  m_active = nearPlane > 0.0f && projection[2][3] == -1.0f && projection[3][3] == 0.0f && projection[0][0] > 0.0f &&
             projection[1][1] > 0.0f;
  if (!m_active)
    return false;

  const float aspect = projection[1][1] / projection[0][0];
  if (aspect >= 1.0f) {
    m_width = kLongSide;
    m_height = std::max(static_cast<int>(std::lround(kLongSide / aspect)), 8);
  } else {
    m_height = kLongSide;
    m_width = std::max(static_cast<int>(std::lround(kLongSide * aspect)), 8);
  }
  // The buffers are kept from frame to frame (same size unless the view's shape changes): no allocation per frame
  if (m_levels.empty())
    m_levels.emplace_back();
  Level &full = m_levels[0];
  full.width = m_width;
  full.height = m_height;
  full.nearness.assign(static_cast<size_t>(m_width) * m_height, kEmpty);
  m_levelCount = 1;
  m_coverage = 0.0f;
  return true;
}

int OcclusionBuffer::addTriangles(const glm::mat4 &model, const std::vector<glm::vec3> &positions,
                                  const std::vector<uint32_t> &indices) {
  if (!m_active || glm::determinant(glm::mat3(model)) <= 0.0f)
    return 0;

  const double halfWidth = 0.5 * m_width, halfHeight = 0.5 * m_height;
  // View space to buffer pixels and nearness (1 / distance)
  auto project = [&](const glm::vec3 &v) {
    const glm::vec4 clip = m_projection * glm::vec4(v, 1.0f);
    const double w = clip.w;
    return glm::dvec3((clip.x / w + 1.0) * halfWidth, (clip.y / w + 1.0) * halfHeight, 1.0 / w);
  };

  // Every vertex once: about six triangles share each
  const glm::mat4 viewModel = m_view * model;
  const float limit = -m_near;
  m_viewVertices.resize(positions.size());
  m_projected.resize(positions.size());
  for (size_t i = 0; i < positions.size(); ++i) {
    m_viewVertices[i] = glm::vec3(viewModel * glm::vec4(positions[i], 1.0f));
    if (m_viewVertices[i].z <= limit)
      m_projected[i] = project(m_viewVertices[i]);
  }

  int drawn = 0;
  for (size_t i = 0; i + 2 < indices.size(); i += 3) {
    const glm::vec3 &a = m_viewVertices[indices[i]];
    const glm::vec3 &b = m_viewVertices[indices[i + 1]];
    const glm::vec3 &c = m_viewVertices[indices[i + 2]];
    // Front faces only, the ones the lit pass draws: the camera is at the origin of view space
    if (glm::dot(glm::cross(b - a, c - a), a) >= 0.0f)
      continue;

    if (a.z <= limit && b.z <= limit && c.z <= limit) {
      ++drawn;
      drawTriangle(m_projected[indices[i]], m_projected[indices[i + 1]], m_projected[indices[i + 2]]);
      continue;
    }

    // The part in front of the near plane (distance is -z): a corner behind it has no screen position
    glm::vec3 polygon[4];
    int count = 0;
    const glm::vec3 corners[3] = {a, b, c};
    for (int k = 0; k < 3; ++k) {
      const glm::vec3 &from = corners[k];
      const glm::vec3 &to = corners[(k + 1) % 3];
      const bool fromIn = from.z <= limit, toIn = to.z <= limit;
      if (fromIn)
        polygon[count++] = from;
      if (fromIn != toIn) {
        const float t = (limit - from.z) / (to.z - from.z);
        polygon[count++] = from + (to - from) * t;
      }
    }
    if (count < 3)
      continue;
    ++drawn;
    const glm::dvec3 first = project(polygon[0]);
    glm::dvec3 previous = project(polygon[1]);
    for (int k = 2; k < count; ++k) {
      const glm::dvec3 next = project(polygon[k]);
      drawTriangle(first, previous, next);
      previous = next;
    }
  }
  return drawn;
}

void OcclusionBuffer::drawTriangle(const glm::dvec3 &a, const glm::dvec3 &b0, const glm::dvec3 &c0) {
  glm::dvec3 b = b0, c = c0;
  double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  if (area < 0.0) {
    std::swap(b, c);
    area = -area;
  }
  if (area < 1e-9)
    return;

  const double minX = std::min({a.x, b.x, c.x}), maxX = std::max({a.x, b.x, c.x});
  const double minY = std::min({a.y, b.y, c.y}), maxY = std::max({a.y, b.y, c.y});
  if (maxX < 0.0 || minX > m_width || maxY < 0.0 || minY > m_height)
    return;
  const int firstRow = std::max(static_cast<int>(std::ceil(std::max(minY, -1.0) - 0.5)), 0);
  const int lastRow = std::min(static_cast<int>(std::floor(std::min(maxY, m_height + 1.0) - 0.5)), m_height - 1);

  // The edge functions e(x, y) = A x + B y + C, positive inside: edge i is the one opposite vertex i, so e_i / area is
  // that vertex's weight at the point
  const glm::dvec3 vertex[3] = {a, b, c};
  double edgeA[3], edgeB[3], edgeC[3], edgeTolerance[3];
  for (int i = 0; i < 3; ++i) {
    const glm::dvec3 &from = vertex[(i + 1) % 3];
    const glm::dvec3 &to = vertex[(i + 2) % 3];
    edgeA[i] = -(to.y - from.y);
    edgeB[i] = to.x - from.x;
    edgeC[i] = -(to.x - from.x) * from.y + (to.y - from.y) * from.x;
    edgeTolerance[i] = kEdgeTolerance * (std::abs(edgeA[i]) + std::abs(edgeB[i]));
  }
  // Nearness is linear on the screen: its slopes, and half of how much it changes across a pixel, which is how much
  // farther than the center the pixel's farthest point can be
  const double nearnessX = (a.z * edgeA[0] + b.z * edgeA[1] + c.z * edgeA[2]) / area;
  const double nearnessY = (a.z * edgeB[0] + b.z * edgeB[1] + c.z * edgeB[2]) / area;
  const double margin = 0.5 * (std::abs(nearnessX) + std::abs(nearnessY));
  const double nearnessC = (a.z * edgeC[0] + b.z * edgeC[1] + c.z * edgeC[2]) / area;

  std::vector<float> &pixels = m_levels[0].nearness;
  for (int y = firstRow; y <= lastRow; ++y) {
    const double centerY = y + 0.5;
    double low = -1.0, high = static_cast<double>(m_width + 1);
    bool empty = false;
    for (int i = 0; i < 3 && !empty; ++i) {
      const double rest = edgeB[i] * centerY + edgeC[i] + edgeTolerance[i]; // A x + rest >= 0
      if (edgeA[i] > 0.0)
        low = std::max(low, -rest / edgeA[i]);
      else if (edgeA[i] < 0.0)
        high = std::min(high, -rest / edgeA[i]);
      else if (rest < 0.0)
        empty = true;
    }
    if (empty || low > high)
      continue;
    const int first = std::max(static_cast<int>(std::ceil(low - 0.5)), 0);
    const int last = std::min(static_cast<int>(std::floor(high - 0.5)), m_width - 1);
    if (first > last)
      continue;

    float *row = &pixels[static_cast<size_t>(y) * m_width];
    double nearness = nearnessX * (first + 0.5) + nearnessY * centerY + nearnessC - margin;
    for (int x = first; x <= last; ++x, nearness += nearnessX) {
      const float value = static_cast<float>(nearness);
      if (value > row[x])
        row[x] = value;
    }
  }
}

void OcclusionBuffer::finish() {
  if (!m_active)
    return;
  // How much of the full buffer the occluders cover, for the stats (counted once here, not by every caller)
  const std::vector<float> &full = m_levels[0].nearness;
  const size_t covered =
      static_cast<size_t>(std::count_if(full.begin(), full.end(), [](float v) { return v > kEmpty; }));
  m_coverage = full.empty() ? 0.0f : static_cast<float>(covered) / static_cast<float>(full.size());

  // Each coarser level: per texel, the smallest nearness of the (up to) four below it, read once each
  m_levelCount = 1;
  while (m_levels[m_levelCount - 1].width > 1 || m_levels[m_levelCount - 1].height > 1) {
    if (static_cast<int>(m_levels.size()) == m_levelCount)
      m_levels.emplace_back();
    const Level &below = m_levels[m_levelCount - 1];
    Level &level = m_levels[m_levelCount];
    level.width = (below.width + 1) / 2;
    level.height = (below.height + 1) / 2;
    level.nearness.resize(static_cast<size_t>(level.width) * level.height);
    for (int y = 0; y < level.height; ++y) {
      const float *row0 = &below.nearness[static_cast<size_t>(2 * y) * below.width];
      const float *row1 = 2 * y + 1 < below.height ? row0 + below.width : row0;
      float *out = &level.nearness[static_cast<size_t>(y) * level.width];
      for (int x = 0; x < level.width; ++x) {
        const int x0 = 2 * x, x1 = std::min(2 * x + 1, below.width - 1);
        out[x] = std::min(std::min(row0[x0], row0[x1]), std::min(row1[x0], row1[x1]));
      }
    }
    ++m_levelCount;
  }
}

bool OcclusionBuffer::isBoxOccluded(const glm::vec3 corners[8]) const {
  if (!m_active || m_levelCount < 2)
    return false;

  float nearestDistance = 3.0e38f;
  double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
  for (int i = 0; i < 8; ++i) {
    const glm::vec4 clip = m_projection * (m_view * glm::vec4(corners[i], 1.0f));
    // A corner in front of the near plane (or behind the camera): the box reaches the camera, so nothing is claimed
    if (clip.w < m_near)
      return false;
    nearestDistance = std::min(nearestDistance, clip.w);
    const double x = (clip.x / clip.w + 1.0) * 0.5 * m_width, y = (clip.y / clip.w + 1.0) * 0.5 * m_height;
    minX = std::min(minX, x);
    maxX = std::max(maxX, x);
    minY = std::min(minY, y);
    maxY = std::max(maxY, y);
  }
  if (maxX < 0.0 || minX > m_width || maxY < 0.0 || minY > m_height)
    return false; // off the screen: the frustum test's business
  // The pixels the box touches, and a ring around them: a pixel only partly covered by an occluder's edge counts as
  // covered by its center, so what shows in the rest of it must not be taken for hidden
  int x0 = std::max(static_cast<int>(std::floor(std::max(minX, -2.0))) - 1, 0);
  int x1 = std::min(static_cast<int>(std::floor(std::min(maxX, m_width + 2.0))) + 1, m_width - 1);
  int y0 = std::max(static_cast<int>(std::floor(std::max(minY, -2.0))) - 1, 0);
  int y1 = std::min(static_cast<int>(std::floor(std::min(maxY, m_height + 2.0))) + 1, m_height - 1);
  if (x0 > x1 || y0 > y1)
    return false;

  int level = 0;
  while (level + 1 < m_levelCount &&
         ((x1 >> level) - (x0 >> level) >= kMaxTexelsAcross || (y1 >> level) - (y0 >> level) >= kMaxTexelsAcross))
    ++level;

  const float needed = (1.0f / nearestDistance) * (1.0f + kNearnessMargin);
  const Level &texels = m_levels[level];
  for (int y = y0 >> level; y <= y1 >> level; ++y)
    for (int x = x0 >> level; x <= x1 >> level; ++x)
      if (texels.nearness[static_cast<size_t>(y) * texels.width + x] < needed)
        return false;
  return true;
}

float OcclusionBuffer::coverage() const {
  return m_active ? m_coverage : 0.0f; // counted in finish
}

void OcclusionBuffer::debugImage(std::vector<uint8_t> &rgba) const {
  rgba.assign(static_cast<size_t>(m_width) * m_height * 4, 255);
  if (!m_active || m_levels.empty())
    return;
  const std::vector<float> &pixels = m_levels[0].nearness;
  for (int y = 0; y < m_height; ++y)
    for (int x = 0; x < m_width; ++x) {
      const float nearness = pixels[static_cast<size_t>(y) * m_width + x];
      uint8_t *out = &rgba[(static_cast<size_t>(m_height - 1 - y) * m_width + x) * 4]; // row 0 is the bottom
      if (nearness <= kEmpty) {
        out[0] = 20;
        out[1] = 20;
        out[2] = 56;
      } else {
        const float shade = std::clamp(1.0f - (1.0f / std::max(nearness, 1e-4f)) / 40.0f, 0.12f, 1.0f);
        out[0] = out[1] = out[2] = static_cast<uint8_t>(shade * 255.0f);
      }
    }
}
