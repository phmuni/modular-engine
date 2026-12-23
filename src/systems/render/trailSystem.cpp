// Trails: points left along an edge's way, and the ribbon through them.

#include "systems/render/trailSystem.h"
#include "components/hidden.h"
#include "components/transform.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace {
constexpr float kLeastMove = 0.005f;      // units: an edge that moved less since its last point adds none
constexpr float kFastest = 300.0f;        // units per second: more is a jump from place to place, not a movement
constexpr float kLongestLifetime = 60.0f; // seconds
constexpr size_t kMostPoints = 2048;      // of one trail
constexpr int kSmooth = 4;                // pieces the ribbon has between two points, along the curve through them

glm::vec3 curve(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c, const glm::vec3 &d, float t) {
  return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t +
                 (3.0f * b - a - 3.0f * c + d) * t * t * t);
}

bool finite(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

void addRibbon(const Trail &trail, std::vector<shaders::TrailVertex> &out) {
  const std::vector<TrailPoint> &points = trail.points;
  const float lifetime = std::max(trail.lifetime, 1e-3f);
  // Two at each point: one at the edge's start, one at its tip
  auto vertices = [&](const glm::vec3 &start, const glm::vec3 &tip, float age, shaders::TrailVertex(&pair)[2]) {
    const glm::vec4 color = glm::mix(trail.startColor, trail.endColor, glm::clamp(age / lifetime, 0.0f, 1.0f));
    pair[0] = {start, color, 0.0f};
    pair[1] = {tip, color, 1.0f};
  };
  for (size_t i = 1; i < points.size(); ++i) {
    if (points[i].first)
      continue;
    const TrailPoint &from = points[i - 1], &to = points[i];
    const TrailPoint &before = i >= 2 && !from.first ? points[i - 2] : from;
    const TrailPoint &after = i + 1 < points.size() && !points[i + 1].first ? points[i + 1] : to;
    shaders::TrailVertex last[2], next[2];
    vertices(from.start, from.tip, from.age, last);
    for (int piece = 1; piece <= kSmooth; ++piece) {
      const float t = static_cast<float>(piece) / kSmooth;
      vertices(curve(before.start, from.start, to.start, after.start, t),
               curve(before.tip, from.tip, to.tip, after.tip, t), glm::mix(from.age, to.age, t), next);
      out.insert(out.end(), {last[0], last[1], next[1], last[0], next[1], next[0]});
      std::copy(std::begin(next), std::end(next), std::begin(last));
    }
  }
}
} // namespace

void TrailSystem::update(float deltaTime) {
  if (!(deltaTime > 0.0f))
    return;
  m_componentManager.forEachComponent<Trail>([&](Entity entity, Trail &trail) {
    const float lifetime = std::isfinite(trail.lifetime) ? glm::clamp(trail.lifetime, 0.0f, kLongestLifetime) : 0.0f;
    for (TrailPoint &point : trail.points)
      point.age += deltaTime;
    // The oldest go once the piece after them is over too
    size_t over = 0;
    while (over < trail.points.size() && trail.points[over].age >= lifetime)
      ++over;
    const bool all = over == trail.points.size();
    trail.points.erase(trail.points.begin(), trail.points.begin() + static_cast<std::ptrdiff_t>(all        ? over
                                                                                                : over > 0 ? over - 1
                                                                                                           : 0));

    const Transform *transform = m_componentManager.tryGet<Transform>(entity);
    if (!trail.active || !transform) {
      trail.open = false;
      return;
    }
    const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
    TrailPoint point{glm::vec3(world * glm::vec4(trail.start, 1.0f)), glm::vec3(world * glm::vec4(trail.tip, 1.0f))};
    if (!finite(point.start) || !finite(point.tip)) {
      trail.open = false;
      return;
    }
    if (trail.open && !trail.points.empty()) {
      TrailPoint &last = trail.points.back();
      const float moved = std::max(glm::distance(point.start, last.start), glm::distance(point.tip, last.tip));
      if (moved < kLeastMove) {
        if (last.first) // nothing behind it yet: the ribbon begins when it moves
          last.age = 0.0f;
        return;
      }
      point.first = moved > std::max(kFastest * deltaTime, 1.0f);
    } else {
      point.first = true;
    }
    if (trail.points.size() >= kMostPoints)
      trail.points.erase(trail.points.begin(), trail.points.begin() + kMostPoints / 4);
    trail.points.push_back(point);
    trail.open = true;
  });
}

void TrailSystem::clear(Entity entity) {
  if (Trail *trail = m_componentManager.tryGet<Trail>(entity)) {
    trail->points.clear();
    trail->open = false;
  }
}

bool TrailSystem::anyVisible() {
  bool any = false;
  m_componentManager.forEachComponent<Trail>([&](Entity entity, Trail &trail) {
    any = any || (trail.points.size() > 1 && !m_componentManager.has<Hidden>(entity));
  });
  return any;
}

void TrailSystem::draw(Renderer &renderer, uint64_t pass) {
  if (!m_shader)
    m_shader.emplace("trail.vert", "trail.frag");
  if (!m_shader->isValid())
    return;
  gpu::setCulling(false);
  for (const bool additive : {true, false}) {
    m_vertices.clear();
    m_componentManager.forEachComponent<Trail>([&](Entity entity, Trail &trail) {
      if (trail.additive == additive && !m_componentManager.has<Hidden>(entity))
        addRibbon(trail, m_vertices);
    });
    if (m_vertices.empty())
      continue;
    m_shader->use(additive ? gpu::Blend::Add : gpu::Blend::Alpha);
    gpu::push(shaders::TrailPush{pass, gpu::allocate(m_vertices.data(), m_vertices.size()).address});
    gpu::draw(static_cast<uint32_t>(m_vertices.size()));
    renderer.countDraw(0, static_cast<int>(m_vertices.size() / 3));
  }
  gpu::setCulling(true);
}
