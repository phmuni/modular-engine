// The path tracer of lightBaker.h. Optimized in Debug builds as well (CMakeLists.txt).

#include "rendering/lightBaker.h"
#include "rendering/clusteredLights.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kFar = 1e30f;
constexpr int kLeafTriangles = 4;
constexpr int kRowsPerJob = 4;        // of a lightmap
constexpr int kPointsPerJob = 16;     // of a grid
constexpr int kShadowSamples = 16;    // of a light's shadow, on a texel
constexpr float kLightRadius = 0.06f; // lights have a size, for the bake: their shadows' edges are soft
constexpr float kSunSpread = 0.01f;   // the same for the sun, as the tangent of an angle
constexpr float kBrightest = 64.0f;   // a path bringing more is cut to this: it would leave a speck
// A texel or a probe that sees the back of this share of what it sees is inside something
constexpr float kInsideShare = 0.3f;

float luminance(const glm::vec3 &c) { return glm::dot(c, glm::vec3(0.2126f, 0.7152f, 0.0722f)); }

// A small random number generator, seeded by what is being worked out: the same bake gives the same result
struct Random {
  uint64_t state;
  explicit Random(uint64_t seed) : state(seed * 0x9e3779b97f4a7c15ull + 0x632be59bd9b4e019ull) {
    next();
    next();
  }
  uint32_t next() { // PCG
    const uint64_t old = state;
    state = old * 6364136223846793005ull + 1442695040888963407ull;
    const uint32_t shifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
    const uint32_t turn = static_cast<uint32_t>(old >> 59u);
    return (shifted >> turn) | (shifted << ((32u - turn) & 31u));
  }
  float unit() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }
};

void basisOf(const glm::vec3 &n, glm::vec3 &x, glm::vec3 &y) {
  x = glm::normalize(glm::cross(n, std::abs(n.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
  y = glm::cross(n, x);
}
glm::vec3 cosineDirection(const glm::vec3 &n, float u, float v) {
  glm::vec3 x, y;
  basisOf(n, x, y);
  const float r = std::sqrt(u), angle = 2.0f * kPi * v;
  return glm::normalize(x * (r * std::cos(angle)) + y * (r * std::sin(angle)) +
                        n * std::sqrt(std::max(1.0f - u, 0.0f)));
}
glm::vec3 sphereDirection(float u, float v) {
  const float z = 1.0f - 2.0f * u, r = std::sqrt(std::max(1.0f - z * z, 0.0f)), angle = 2.0f * kPi * v;
  return glm::vec3(r * std::cos(angle), z, r * std::sin(angle));
}

struct Box {
  glm::vec3 lo{kFar}, hi{-kFar};
  void add(const glm::vec3 &p) {
    lo = glm::min(lo, p);
    hi = glm::max(hi, p);
  }
  void add(const Box &b) {
    lo = glm::min(lo, b.lo);
    hi = glm::max(hi, b.hi);
  }
  float area() const {
    const glm::vec3 d = glm::max(hi - lo, glm::vec3(0.0f));
    return d.x * d.y + d.y * d.z + d.z * d.x;
  }
};

struct Node {
  glm::vec3 lo;
  uint32_t first; // the left child (the right one follows it), or a leaf's first triangle
  glm::vec3 hi;
  uint32_t count; // of a leaf's triangles; 0: not a leaf
};

struct Hit {
  float t = kFar;
  uint32_t triangle = 0;
  float u = 0.0f, v = 0.0f;
};
} // namespace

struct LightBaker::Impl {
  LightBakeScene scene;
  LightBakeSettings settings;
  std::vector<LightBakeSurface> surfaces;
  std::vector<LightBakeGrid> grids;

  struct Edges {
    glm::vec3 origin, e1, e2;
  };
  std::vector<Edges> edges;         // in the tree's order
  std::vector<uint32_t> triangleOf; // the scene's triangle of each
  std::vector<uint8_t> glows;       // it is something that shines: it does not block lights (a lamp's bulb)
  std::vector<Node> nodes;

  // Which part of the work a job is
  struct Job {
    bool grid;
    uint32_t index, first, last;
  };
  std::vector<Job> jobs;
  // What a texel of a surface is on
  struct Place {
    glm::vec3 position{0.0f}, normal{0.0f};
    float size = 0.0f; // of a texel there
    float miss = kFar; // how far the texel's center is from the triangle, in texels; kFar: nothing is there
  };
  std::vector<std::vector<Place>> places;
  std::vector<std::vector<uint8_t>> valid;
  std::vector<std::vector<LightBakeTexel>> direct; // the baked lights' own, kept apart until the rest is smoothed
  std::vector<std::vector<LightBakeFlickers>> directFlickers; // the same, of those that flicker
  std::vector<std::vector<uint8_t>> pointValid;
  int flickerCount = 0; // lights that flicker
  // A grid's points: each with all its light, then with that of each light that flickers
  std::vector<std::vector<LightProbeData::Point>> gridLight;

  void buildTree();
  void findPlaces(size_t surface);
  Hit trace(const glm::vec3 &origin, const glm::vec3 &direction, float far) const;
  bool blocked(const glm::vec3 &origin, const glm::vec3 &direction, float far, int ignoredOwner) const;
  glm::vec3 sky(glm::vec3 direction) const;
  // How much of a light arrives at a point, with no shadow, and where from
  glm::vec3 arriving(const LightBakeScene::Light &light, const glm::vec3 &position, glm::vec3 &toLight,
                     float &distance) const;
  bool inShadow(const LightBakeScene::Light &light, const glm::vec3 &position, const glm::vec3 &normal,
                Random &random) const;
  // The light along a ray; `inside` when the first thing it meets is the back of something. `parts` gets how much of it
  // is of each light that flickers (flickerCount of them).
  glm::vec3 radiance(glm::vec3 origin, glm::vec3 direction, Random &random, bool &inside, glm::vec3 *parts) const;
  void bakeTexel(size_t surface, size_t texel, LightBakeTexel &out, LightBakeTexel &directOut,
                 LightBakeFlickers *flickers, LightBakeFlickers *directFlickersOut);
  void finishSurface(size_t surface, std::vector<LightBakeTexel> &texels, std::vector<LightBakeFlickers> &flickers);
  void bakePoint(size_t grid, size_t point, LightProbeData::Point *out);
  void fillGrid(size_t grid);
  void finishGrid(size_t grid, std::vector<LightProbeData::Point> &points, std::vector<LightBakeGridFlicker> &flickers);
};

void LightBaker::Impl::buildTree() {
  const size_t count = scene.triangles.size();
  std::vector<Box> boxes(count);
  std::vector<glm::vec3> centers(count);
  std::vector<uint32_t> order(count);
  for (size_t i = 0; i < count; ++i) {
    for (const glm::vec3 &p : scene.triangles[i].position)
      boxes[i].add(p);
    centers[i] = (boxes[i].lo + boxes[i].hi) * 0.5f;
    order[i] = static_cast<uint32_t>(i);
  }
  nodes.clear();
  if (count == 0)
    return;
  nodes.reserve(count * 2);
  nodes.push_back({});
  struct Task {
    uint32_t node, first, last;
    int depth;
  };
  std::vector<Task> tasks{{0, 0, static_cast<uint32_t>(count), 0}};
  while (!tasks.empty()) {
    const Task task = tasks.back();
    tasks.pop_back();
    Box box, centerBox;
    for (uint32_t i = task.first; i < task.last; ++i) {
      box.add(boxes[order[i]]);
      centerBox.add(centers[order[i]]);
    }
    const uint32_t size = task.last - task.first;
    uint32_t middle = task.first;
    // Deep enough that the traversal's stack could run out: the rest is one leaf
    if (size > kLeafTriangles && task.depth < 60) {
      const glm::vec3 extent = centerBox.hi - centerBox.lo;
      const int axis = extent.x > extent.y ? (extent.x > extent.z ? 0 : 2) : (extent.y > extent.z ? 1 : 2);
      if (extent[axis] > 0.0f) {
        // Where to cut: the cheapest of 15 places by the surface area heuristic
        constexpr int kBins = 16;
        Box bins[kBins];
        uint32_t counts[kBins] = {};
        auto binOf = [&](uint32_t triangle) {
          const float share = (centers[triangle][axis] - centerBox.lo[axis]) / extent[axis];
          return std::clamp(static_cast<int>(share * kBins), 0, kBins - 1);
        };
        for (uint32_t i = task.first; i < task.last; ++i) {
          const int bin = binOf(order[i]);
          bins[bin].add(boxes[order[i]]);
          ++counts[bin];
        }
        float rightArea[kBins];
        uint32_t rightCount[kBins];
        Box right;
        uint32_t total = 0;
        for (int i = kBins - 1; i > 0; --i) {
          right.add(bins[i]);
          total += counts[i];
          rightArea[i] = right.area();
          rightCount[i] = total;
        }
        Box left;
        total = 0;
        int cut = -1;
        float best = kFar;
        for (int i = 1; i < kBins; ++i) {
          left.add(bins[i - 1]);
          total += counts[i - 1];
          if (total == 0 || rightCount[i] == 0)
            continue;
          const float cost = left.area() * total + rightArea[i] * rightCount[i];
          if (cost < best) {
            best = cost;
            cut = i;
          }
        }
        if (cut > 0)
          middle = static_cast<uint32_t>(std::partition(order.begin() + task.first, order.begin() + task.last,
                                                        [&](uint32_t t) { return binOf(t) < cut; }) -
                                         order.begin());
      }
      if (middle == task.first || middle == task.last)
        middle = task.first + size / 2; // all in one place: any cut will do
    }
    Node &node = nodes[task.node];
    node.lo = box.lo;
    node.hi = box.hi;
    if (middle == task.first) {
      node.first = task.first;
      node.count = size;
      continue;
    }
    const uint32_t child = static_cast<uint32_t>(nodes.size());
    node.first = child;
    node.count = 0;
    nodes.push_back({}); // (`node` is gone now)
    nodes.push_back({});
    tasks.push_back({child, task.first, middle, task.depth + 1});
    tasks.push_back({child + 1, middle, task.last, task.depth + 1});
  }
  triangleOf = order;
  edges.resize(count);
  glows.resize(count);
  for (size_t i = 0; i < count; ++i) {
    const LightBakeScene::Triangle &triangle = scene.triangles[order[i]];
    edges[i] = {triangle.position[0], triangle.position[1] - triangle.position[0],
                triangle.position[2] - triangle.position[0]};
    glows[i] = luminance(scene.materials[triangle.material].emission) > 0.0f ? 1 : 0;
  }
}

namespace {
// Where the ray enters a box, or kFar when it misses it
inline float enter(const Node &node, const glm::vec3 &origin, const glm::vec3 &inverse, float far) {
  const glm::vec3 a = (node.lo - origin) * inverse, b = (node.hi - origin) * inverse;
  const glm::vec3 lo = glm::min(a, b), hi = glm::max(a, b);
  const float t0 = std::max(std::max(lo.x, lo.y), std::max(lo.z, 0.0f));
  const float t1 = std::min(std::min(hi.x, hi.y), std::min(hi.z, far));
  return t0 <= t1 * 1.00001f ? t0 : kFar;
}
inline glm::vec3 inverseOf(const glm::vec3 &d) {
  auto one = [](float v) { return 1.0f / (std::abs(v) > 1e-12f ? v : (v < 0.0f ? -1e-12f : 1e-12f)); };
  return glm::vec3(one(d.x), one(d.y), one(d.z));
}
template <typename Edges>
inline bool meets(const Edges &e, const glm::vec3 &origin, const glm::vec3 &direction, float far, float &t, float &u,
                  float &v) {
  const glm::vec3 p = glm::cross(direction, e.e2);
  const float determinant = glm::dot(e.e1, p);
  if (std::abs(determinant) < 1e-14f)
    return false;
  const float inverse = 1.0f / determinant;
  const glm::vec3 s = origin - e.origin;
  u = glm::dot(s, p) * inverse;
  if (u < 0.0f || u > 1.0f)
    return false;
  const glm::vec3 q = glm::cross(s, e.e1);
  v = glm::dot(direction, q) * inverse;
  if (v < 0.0f || u + v > 1.0f)
    return false;
  t = glm::dot(e.e2, q) * inverse;
  return t > 0.0f && t < far;
}
} // namespace

Hit LightBaker::Impl::trace(const glm::vec3 &origin, const glm::vec3 &direction, float far) const {
  Hit hit;
  hit.t = far;
  if (nodes.empty())
    return hit;
  const glm::vec3 inverse = inverseOf(direction);
  uint32_t stack[64];
  int depth = 0;
  uint32_t at = 0;
  if (enter(nodes[0], origin, inverse, hit.t) == kFar)
    return hit;
  for (;;) {
    const Node &node = nodes[at];
    if (node.count > 0) {
      for (uint32_t i = node.first; i < node.first + node.count; ++i) {
        float t, u, v;
        if (meets(edges[i], origin, direction, hit.t, t, u, v))
          hit = {t, triangleOf[i], u, v};
      }
    } else {
      uint32_t near = node.first, other = node.first + 1;
      float tNear = enter(nodes[near], origin, inverse, hit.t), tOther = enter(nodes[other], origin, inverse, hit.t);
      if (tOther < tNear) {
        std::swap(near, other);
        std::swap(tNear, tOther);
      }
      if (tNear != kFar) {
        if (tOther != kFar)
          stack[depth++] = other;
        at = near;
        continue;
      }
    }
    do {
      if (depth == 0)
        return hit;
      at = stack[--depth];
    } while (enter(nodes[at], origin, inverse, hit.t) == kFar);
  }
}

bool LightBaker::Impl::blocked(const glm::vec3 &origin, const glm::vec3 &direction, float far, int ignoredOwner) const {
  if (nodes.empty())
    return false;
  const glm::vec3 inverse = inverseOf(direction);
  uint32_t stack[64];
  int depth = 0;
  stack[depth++] = 0;
  while (depth > 0) {
    const Node &node = nodes[stack[--depth]];
    if (enter(node, origin, inverse, far) == kFar)
      continue;
    if (node.count == 0) {
      stack[depth++] = node.first;
      stack[depth++] = node.first + 1;
      continue;
    }
    for (uint32_t i = node.first; i < node.first + node.count; ++i) {
      float t, u, v;
      if (!glows[i] && meets(edges[i], origin, direction, far, t, u, v) &&
          (ignoredOwner < 0 || scene.triangles[triangleOf[i]].owner != ignoredOwner))
        return true;
    }
  }
  return false;
}

glm::vec3 LightBaker::Impl::sky(glm::vec3 d) const {
  if (scene.skySize == 0)
    return scene.skyColor;
  const float c = std::cos(scene.skyRotation), s = std::sin(scene.skyRotation);
  d = glm::vec3(c * d.x + s * d.z, d.y, -s * d.x + c * d.z);
  const glm::vec3 a = glm::abs(d);
  int face;
  float u, v, m;
  if (a.x >= a.y && a.x >= a.z) {
    face = d.x > 0.0f ? 0 : 1;
    m = a.x;
    u = d.x > 0.0f ? -d.z : d.z;
    v = -d.y;
  } else if (a.y >= a.z) {
    face = d.y > 0.0f ? 2 : 3;
    m = a.y;
    u = d.x;
    v = d.y > 0.0f ? d.z : -d.z;
  } else {
    face = d.z > 0.0f ? 4 : 5;
    m = a.z;
    u = d.z > 0.0f ? d.x : -d.x;
    v = -d.y;
  }
  const int x = std::clamp(static_cast<int>((u / m * 0.5f + 0.5f) * scene.skySize), 0, scene.skySize - 1);
  const int y = std::clamp(static_cast<int>((v / m * 0.5f + 0.5f) * scene.skySize), 0, scene.skySize - 1);
  return scene.skyFaces[face][static_cast<size_t>(y) * scene.skySize + x] * scene.skyColor;
}

glm::vec3 LightBaker::Impl::arriving(const LightBakeScene::Light &light, const glm::vec3 &position, glm::vec3 &toLight,
                                     float &distance) const {
  if (light.type == 0) {
    toLight = -light.direction;
    distance = kFar;
    return light.color;
  }
  const glm::vec3 to = light.position - position;
  distance = glm::length(to);
  if (distance >= light.range)
    return glm::vec3(0.0f);
  toLight = to / std::max(distance, 1e-6f);
  float strength = lightAttenuation(distance, light.range);
  if (light.type == 2) {
    const float theta = glm::dot(toLight, -light.direction);
    strength *= glm::clamp((theta - light.outerCutOff) / std::max(light.cutOff - light.outerCutOff, 1e-5f), 0.0f, 1.0f);
  }
  return light.color * strength;
}

namespace {
// Off the surface, so a ray does not meet the triangle it starts on
glm::vec3 lifted(const glm::vec3 &position, const glm::vec3 &normal) {
  const glm::vec3 a = glm::abs(position);
  return position + normal * (1e-3f + 2e-5f * std::max(a.x, std::max(a.y, a.z)));
}
} // namespace

bool LightBaker::Impl::inShadow(const LightBakeScene::Light &light, const glm::vec3 &position, const glm::vec3 &normal,
                                Random &random) const {
  const glm::vec3 from = lifted(position, normal);
  const glm::vec3 jitter = sphereDirection(random.unit(), random.unit());
  if (light.type == 0)
    return blocked(from, glm::normalize(-light.direction + jitter * kSunSpread), kFar, light.owner);
  const glm::vec3 to = light.position + jitter * kLightRadius - from;
  const float distance = glm::length(to);
  return distance > 1e-4f && blocked(from, to / distance, distance * 0.999f, light.owner);
}

glm::vec3 LightBaker::Impl::radiance(glm::vec3 origin, glm::vec3 direction, Random &random, bool &inside,
                                     glm::vec3 *parts) const {
  inside = false;
  std::fill(parts, parts + flickerCount, glm::vec3(0.0f));
  glm::vec3 light(0.0f), kept(1.0f);
  for (int bounce = 0; bounce < settings.bounces; ++bounce) {
    const Hit hit = trace(origin, direction, kFar);
    if (hit.t >= kFar) {
      light += kept * sky(direction);
      break;
    }
    const LightBakeScene::Triangle &triangle = scene.triangles[hit.triangle];
    const LightBakeScene::Material &material = scene.materials[triangle.material];
    glm::vec3 flat =
        glm::cross(triangle.position[1] - triangle.position[0], triangle.position[2] - triangle.position[0]);
    const float area = glm::length(flat);
    if (area < 1e-20f)
      break;
    flat /= area;
    glm::vec3 normal =
        triangle.normal[0] * (1.0f - hit.u - hit.v) + triangle.normal[1] * hit.u + triangle.normal[2] * hit.v;
    const float length = glm::length(normal);
    normal = length > 1e-6f ? normal / length : flat;
    if (glm::dot(flat, normal) < 0.0f)
      flat = -flat; // the vertices' normals say which side is the front
    if (glm::dot(flat, direction) > 0.0f) {
      if (!material.doubleSided) {
        inside = bounce == 0;
        break;
      }
      flat = -flat;
      normal = -normal;
    }
    if (glm::dot(normal, direction) > 0.0f)
      normal = flat;
    light += kept * material.emission;
    kept *= material.albedo;
    if (luminance(kept) < 1e-3f)
      break;
    const glm::vec3 position = origin + direction * hit.t;
    for (const LightBakeScene::Light &each : scene.lights) {
      glm::vec3 toLight;
      float distance;
      const glm::vec3 arrives = arriving(each, position, toLight, distance);
      const float facing = std::min(glm::dot(normal, toLight), glm::dot(flat, toLight) > 0.0f ? 1.0f : 0.0f);
      if (facing <= 0.0f || luminance(arrives) < 1e-5f || inShadow(each, position, flat, random))
        continue;
      light += kept * arrives * facing;
      if (each.flicker >= 0)
        parts[each.flicker] += kept * arrives * facing;
    }
    origin = lifted(position, flat);
    direction = cosineDirection(normal, random.unit(), random.unit());
    if (glm::dot(direction, flat) <= 0.0f)
      break;
  }
  const float bright = std::max(light.x, std::max(light.y, light.z));
  if (bright <= kBrightest)
    return light;
  for (int i = 0; i < flickerCount; ++i)
    parts[i] *= kBrightest / bright;
  return light * (kBrightest / bright);
}

void LightBaker::Impl::findPlaces(size_t index) {
  const LightBakeSurface &surface = surfaces[index];
  std::vector<Place> &found = places[index];
  found.assign(static_cast<size_t>(surface.width) * surface.height, Place());
  for (size_t t = 0; t < surface.triangleCount; ++t) {
    const LightBakeScene::Triangle &triangle = scene.triangles[surface.firstTriangle + t];
    const glm::vec2 a = surface.uvs[t * 3], b = surface.uvs[t * 3 + 1], c = surface.uvs[t * 3 + 2];
    const float uvArea = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (std::abs(uvArea) < 1e-9f)
      continue;
    const float worldArea = glm::length(
        glm::cross(triangle.position[1] - triangle.position[0], triangle.position[2] - triangle.position[0]));
    const float texel = std::sqrt(worldArea / std::abs(uvArea));
    const glm::vec2 lo = glm::min(a, glm::min(b, c)) - 1.0f, hi = glm::max(a, glm::max(b, c)) + 1.0f;
    const int x0 = std::max(static_cast<int>(std::floor(lo.x)), 0),
              y0 = std::max(static_cast<int>(std::floor(lo.y)), 0);
    const int x1 = std::min(static_cast<int>(std::ceil(hi.x)), surface.width - 1);
    const int y1 = std::min(static_cast<int>(std::ceil(hi.y)), surface.height - 1);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        const glm::vec2 p(x + 0.5f, y + 0.5f);
        float wb = ((p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y)) / uvArea;
        float wc = ((b.x - a.x) * (p.y - a.y) - (p.x - a.x) * (b.y - a.y)) / uvArea;
        float wa = 1.0f - wb - wc;
        float miss = 0.0f;
        if (wa < 0.0f || wb < 0.0f || wc < 0.0f) {
          // The nearest point of the triangle's edges: a texel just outside takes its light from there
          float nearest = kFar;
          const glm::vec2 corners[3] = {a, b, c};
          float weights[3] = {1.0f, 0.0f, 0.0f};
          for (int e = 0; e < 3; ++e) {
            const glm::vec2 from = corners[e], along = corners[(e + 1) % 3] - from;
            const float share =
                glm::clamp(glm::dot(p - from, along) / std::max(glm::dot(along, along), 1e-12f), 0.0f, 1.0f);
            const float distance = glm::length(p - from - along * share);
            if (distance < nearest) {
              nearest = distance;
              weights[e] = 1.0f - share;
              weights[(e + 1) % 3] = share;
              weights[(e + 2) % 3] = 0.0f;
            }
          }
          wa = weights[0];
          wb = weights[1];
          wc = weights[2];
          miss = nearest;
          if (miss > 0.75f)
            continue;
        }
        Place &place = found[static_cast<size_t>(y) * surface.width + x];
        if (miss >= place.miss)
          continue;
        glm::vec3 normal = triangle.normal[0] * wa + triangle.normal[1] * wb + triangle.normal[2] * wc;
        const float length = glm::length(normal);
        if (length < 1e-6f)
          continue;
        place.position = triangle.position[0] * wa + triangle.position[1] * wb + triangle.position[2] * wc;
        place.normal = normal / length;
        place.size = texel;
        place.miss = miss;
      }
  }
}

void LightBaker::Impl::bakeTexel(size_t index, size_t texel, LightBakeTexel &out, LightBakeTexel &directOut,
                                 LightBakeFlickers *flickers, LightBakeFlickers *directFlickersOut) {
  const Place &place = places[index][texel];
  if (place.miss == kFar)
    return;
  Random random((static_cast<uint64_t>(index) << 32) ^ texel);
  const glm::vec3 from = lifted(place.position, place.normal);
  glm::vec3 total(0.0f), toward(0.0f);
  glm::vec3 path[LightBakeScene::kMaxFlickers], bounced[LightBakeScene::kMaxFlickers] = {},
                                                straight[LightBakeScene::kMaxFlickers] = {};
  float weight = 0.0f;
  int backs = 0, taken = 0;
  const int rows = std::max(static_cast<int>(std::sqrt(static_cast<float>(settings.samples))), 1);
  // Spread evenly over the hemisphere, in an order that tells early whether the texel is inside something
  for (int i = 0; i < rows * rows; ++i) {
    const int cell = static_cast<int>((static_cast<int64_t>(i) * 7919) % (rows * rows));
    const float u = (cell % rows + random.unit()) / rows, v = (cell / rows + random.unit()) / rows;
    const glm::vec3 direction = cosineDirection(place.normal, u, v);
    bool inside;
    const glm::vec3 light = radiance(from, direction, random, inside, path);
    ++taken;
    backs += inside ? 1 : 0;
    if (taken == 32 && backs > 16)
      break;
    total += light;
    for (int f = 0; f < flickerCount; ++f)
      bounced[f] += path[f];
    toward += direction * luminance(light);
    weight += luminance(light);
  }
  if (backs > taken * kInsideShare)
    return;
  valid[index][texel] = 1;
  out.light = total / static_cast<float>(taken);
  out.direction = weight > 0.0f ? toward / weight : glm::vec3(0.0f);

  // The lights' own: those baked whole, and the shadows of those with a mask
  glm::vec3 tangent, bitangent;
  basisOf(place.normal, tangent, bitangent);
  glm::vec3 directTotal(0.0f), directToward(0.0f);
  for (const LightBakeScene::Light &light : scene.lights) {
    if (!light.baked && light.channel < 0)
      continue;
    glm::vec3 toLight;
    float distance;
    const glm::vec3 arrives = arriving(light, place.position, toLight, distance);
    const float facing = glm::dot(place.normal, toLight);
    if (luminance(arrives) <= 0.0f || (facing <= 0.0f && light.channel < 0))
      continue;
    int lit = 0;
    for (int i = 0; i < kShadowSamples; ++i) {
      // Somewhere on the texel, unless something stands between there and its middle
      const glm::vec3 offset = (tangent * (random.unit() - 0.5f) + bitangent * (random.unit() - 0.5f)) * place.size;
      const float length = glm::length(offset);
      const bool clear = length < 1e-6f || !blocked(from, offset / length, length, -1);
      lit += inShadow(light, clear ? place.position + offset : place.position, place.normal, random) ? 0 : 1;
    }
    const float share = static_cast<float>(lit) / kShadowSamples;
    if (light.channel >= 0)
      out.mask[light.channel] = share;
    if (light.baked && facing > 0.0f) {
      const glm::vec3 gives = arrives * (facing * share);
      directTotal += gives;
      if (light.flicker >= 0)
        straight[light.flicker] += gives;
      directToward += toLight * luminance(gives);
    }
  }
  directOut.light = directTotal;
  directOut.direction = directToward; // not divided yet: it is mixed with the bounced light's by luminance

  // The lights that flicker: in each slot the strongest of its lights here, less the next one (so where one takes over
  // from the other they are both nothing); what is left of them goes with the steady light
  if (!flickers)
    return;
  float most[4] = {}, next[4] = {}, nearest[4] = {kFar, kFar, kFar, kFar};
  int chosen[4] = {-1, -1, -1, -1};
  for (const LightBakeScene::Light &light : scene.lights) {
    if (light.flicker < 0)
      continue;
    const int slot = light.flickerSlot;
    const float amount =
        luminance(bounced[light.flicker]) / static_cast<float>(taken) + luminance(straight[light.flicker]);
    // Where none gives any, the nearest: what is blended there from the next texel is most likely its
    const float distance =
        light.type == 0 ? 0.0f : glm::length(light.position - place.position) / std::max(light.range, 1e-3f);
    if (amount > most[slot] || (most[slot] <= 0.0f && amount <= 0.0f && distance < nearest[slot])) {
      next[slot] = most[slot];
      most[slot] = amount;
      nearest[slot] = distance;
      chosen[slot] = light.flicker;
    } else {
      next[slot] = std::max(next[slot], amount);
    }
  }
  for (int slot = 0; slot < 4; ++slot) {
    if (chosen[slot] < 0)
      continue;
    const float share = most[slot] > 0.0f ? 1.0f - next[slot] / most[slot] : 0.0f;
    flickers->which[slot] = directFlickersOut->which[slot] = static_cast<uint8_t>(chosen[slot] + 1);
    flickers->light[slot] = bounced[chosen[slot]] * (share / static_cast<float>(taken));
    directFlickersOut->light[slot] = straight[chosen[slot]] * share;
    out.light = glm::max(out.light - flickers->light[slot], glm::vec3(0.0f));
    directOut.light = glm::max(directOut.light - directFlickersOut->light[slot], glm::vec3(0.0f));
  }
}

void LightBaker::Impl::finishSurface(size_t index, std::vector<LightBakeTexel> &texels,
                                     std::vector<LightBakeFlickers> &flickers) {
  const LightBakeSurface &surface = surfaces[index];
  const std::vector<Place> &place = places[index];
  std::vector<uint8_t> &ok = valid[index];
  const int width = surface.width, height = surface.height;
  auto at = [&](int x, int y) { return static_cast<size_t>(y) * width + x; };
  // The bounced light is smooth but noisy: each texel takes some of its neighbors' on the same stretch of surface
  std::vector<LightBakeTexel> smooth = texels;
  std::vector<LightBakeFlickers> smoothFlickers = flickers;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      const size_t i = at(x, y);
      if (!ok[i])
        continue;
      glm::vec3 light(0.0f), direction(0.0f), flicker[4] = {};
      float total = 0.0f;
      for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
          if (x + dx < 0 || y + dy < 0 || x + dx >= width || y + dy >= height)
            continue;
          const size_t j = at(x + dx, y + dy);
          if (!ok[j] || glm::dot(place[i].normal, place[j].normal) < 0.9f ||
              glm::length(place[i].position - place[j].position) > place[i].size * 4.0f)
            continue;
          const float w = std::exp(-0.25f * static_cast<float>(dx * dx + dy * dy));
          light += texels[j].light * w;
          direction += texels[j].direction * w;
          for (int slot = 0; slot < 4 && !flickers.empty(); ++slot)
            if (flickers[j].which[slot] == flickers[i].which[slot])
              flicker[slot] += flickers[j].light[slot] * w;
          total += w;
        }
      smooth[i].light = light / total;
      smooth[i].direction = direction / total;
      for (int slot = 0; slot < 4 && !flickers.empty(); ++slot)
        smoothFlickers[i].light[slot] = flicker[slot] / total;
    }
  for (size_t i = 0; i < texels.size(); ++i) {
    if (!ok[i])
      continue;
    texels[i] = smooth[i];
    const LightBakeTexel &own = direct[index][i];
    float bounced = luminance(texels[i].light), straight = luminance(own.light);
    for (int slot = 0; slot < 4 && !flickers.empty(); ++slot) {
      const glm::vec3 &ownFlicker = directFlickers[index][i].light[slot];
      bounced += luminance(smoothFlickers[i].light[slot]);
      straight += luminance(ownFlicker);
      flickers[i].light[slot] = smoothFlickers[i].light[slot] + ownFlicker;
    }
    texels[i].light += own.light;
    if (bounced + straight > 1e-6f)
      texels[i].direction = (texels[i].direction * bounced + own.direction) / (bounced + straight);
  }
  // Texels with nothing under them (the gaps between pieces, what is inside a wall) take their neighbors' light, so the
  // filtering at the edges does not bring darkness in
  glm::vec3 mean(0.0f);
  size_t count = 0;
  for (size_t i = 0; i < texels.size(); ++i)
    if (ok[i]) {
      mean += texels[i].light;
      ++count;
    }
  if (count > 0)
    mean /= static_cast<float>(count);
  for (int pass = 0; pass < 8; ++pass) {
    std::vector<uint8_t> next = ok;
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < width; ++x) {
        const size_t i = at(x, y);
        if (ok[i])
          continue;
        LightBakeTexel sum;
        sum.mask = glm::vec4(0.0f);
        LightBakeFlickers flicker;
        int found = 0;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            if (x + dx < 0 || y + dy < 0 || x + dx >= width || y + dy >= height || !ok[at(x + dx, y + dy)])
              continue;
            const LightBakeTexel &other = texels[at(x + dx, y + dy)];
            sum.light += other.light;
            sum.direction += other.direction;
            sum.mask += other.mask;
            for (int slot = 0; slot < 4 && !flickers.empty(); ++slot) { // the first one's, and what others have of it
              const LightBakeFlickers &near = flickers[at(x + dx, y + dy)];
              if (found == 0)
                flicker.which[slot] = near.which[slot];
              if (near.which[slot] == flicker.which[slot])
                flicker.light[slot] += near.light[slot];
            }
            ++found;
          }
        if (found == 0)
          continue;
        const float share = 1.0f / static_cast<float>(found);
        texels[i] = {sum.light * share, sum.direction * share, sum.mask * share};
        if (!flickers.empty()) {
          for (glm::vec3 &light : flicker.light)
            light *= share;
          flickers[i] = flicker;
        }
        next[i] = 1;
      }
    ok = std::move(next);
  }
  for (size_t i = 0; i < texels.size(); ++i)
    if (!ok[i])
      texels[i].light = mean;
}

void LightBaker::Impl::bakePoint(size_t index, size_t point, LightProbeData::Point *all) {
  LightProbeData::Point &out = all[0];
  glm::vec3 path[LightBakeScene::kMaxFlickers];
  const LightBakeGrid &grid = grids[index];
  const int i = static_cast<int>(point);
  const glm::ivec3 at(i % grid.counts.x, (i / grid.counts.x) % grid.counts.y, i / (grid.counts.x * grid.counts.y));
  const glm::vec3 position = grid.lo + (grid.hi - grid.lo) * glm::vec3(at) / glm::vec3(grid.counts - 1);
  Random random((static_cast<uint64_t>(index + 1) << 48) ^ point);
  out = {};
  const int rows = std::max(static_cast<int>(std::sqrt(static_cast<float>(settings.samples * 2))), 1);
  int backs = 0;
  // Order-1 spherical harmonics of the diffuse light, with their constants folded in (sphericalHarmonics.h)
  for (int k = 0; k < rows * rows; ++k) {
    const float u = (k % rows + random.unit()) / rows, v = (k / rows + random.unit()) / rows;
    const glm::vec3 direction = sphereDirection(u, v);
    bool inside;
    const glm::vec3 light = radiance(position, direction, random, inside, path);
    backs += inside ? 1 : 0;
    auto add = [&](LightProbeData::Point &to, const glm::vec3 &what) {
      to[0] += what;
      to[1] += what * (2.0f * direction.y);
      to[2] += what * (2.0f * direction.z);
      to[3] += what * (2.0f * direction.x);
    };
    add(out, light);
    for (int f = 0; f < flickerCount; ++f)
      add(all[1 + f], path[f]);
  }
  for (int f = 0; f <= flickerCount; ++f)
    for (glm::vec3 &coefficient : all[f])
      coefficient /= static_cast<float>(rows * rows);
  pointValid[index][point] = backs <= rows * rows * kInsideShare ? 1 : 0;

  for (const LightBakeScene::Light &light : scene.lights) {
    if (!light.baked)
      continue;
    glm::vec3 toLight;
    float distance;
    glm::vec3 arrives = arriving(light, position, toLight, distance);
    if (luminance(arrives) <= 0.0f)
      continue;
    int lit = 0;
    for (int k = 0; k < kShadowSamples; ++k)
      lit += inShadow(light, position, glm::vec3(0.0f), random) ? 0 : 1;
    arrives *= static_cast<float>(lit) / kShadowSamples;
    auto add = [&](LightProbeData::Point &to) {
      to[0] += arrives * 0.25f; // a clamped cosine, in the same harmonics
      to[1] += arrives * (0.5f * toLight.y);
      to[2] += arrives * (0.5f * toLight.z);
      to[3] += arrives * (0.5f * toLight.x);
    };
    add(out);
    if (light.flicker >= 0)
      add(all[1 + light.flicker]);
  }
}

// Points inside something take the light of those around them
void LightBaker::Impl::fillGrid(size_t index) {
  std::vector<LightProbeData::Point> &points = gridLight[index];
  const size_t each = static_cast<size_t>(flickerCount) + 1; // Points of a point
  const glm::ivec3 counts = grids[index].counts;
  std::vector<uint8_t> &ok = pointValid[index];
  auto at = [&](int x, int y, int z) {
    return static_cast<size_t>(z) * counts.x * counts.y + static_cast<size_t>(y) * counts.x + x;
  };
  for (int pass = 0; pass < LightProbeVolume::kMaxPerAxis; ++pass) {
    std::vector<uint8_t> next = ok;
    bool changed = false;
    for (int z = 0; z < counts.z; ++z)
      for (int y = 0; y < counts.y; ++y)
        for (int x = 0; x < counts.x; ++x) {
          if (ok[at(x, y, z)])
            continue;
          std::vector<LightProbeData::Point> sum(each, LightProbeData::Point{});
          int found = 0;
          for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
              for (int dx = -1; dx <= 1; ++dx) {
                const int ox = x + dx, oy = y + dy, oz = z + dz;
                if (ox < 0 || oy < 0 || oz < 0 || ox >= counts.x || oy >= counts.y || oz >= counts.z ||
                    !ok[at(ox, oy, oz)])
                  continue;
                for (size_t f = 0; f < each; ++f)
                  for (size_t k = 0; k < sum[f].size(); ++k)
                    sum[f][k] += points[at(ox, oy, oz) * each + f][k];
                ++found;
              }
          if (found == 0)
            continue;
          for (size_t f = 0; f < each; ++f) {
            for (glm::vec3 &coefficient : sum[f])
              coefficient /= static_cast<float>(found);
            points[at(x, y, z) * each + f] = sum[f];
          }
          next[at(x, y, z)] = 1;
          changed = true;
        }
    ok = std::move(next);
    if (!changed)
      return;
  }
}

// The points with their steady light, and apart the light of the flickering lights that give the grid most
void LightBaker::Impl::finishGrid(size_t index, std::vector<LightProbeData::Point> &points,
                                  std::vector<LightBakeGridFlicker> &flickers) {
  fillGrid(index);
  const std::vector<LightProbeData::Point> &all = gridLight[index];
  const size_t each = static_cast<size_t>(flickerCount) + 1;
  for (size_t i = 0; i < points.size(); ++i)
    points[i] = all[i * each];
  std::vector<glm::vec3> gives(static_cast<size_t>(flickerCount), glm::vec3(0.0f));
  for (size_t i = 0; i < points.size(); ++i)
    for (size_t f = 0; f < gives.size(); ++f)
      gives[f] += all[i * each + 1 + f][0];
  std::vector<size_t> order(gives.size());
  std::iota(order.begin(), order.end(), size_t(0));
  std::stable_sort(order.begin(), order.end(),
                   [&](size_t a, size_t b) { return luminance(gives[a]) > luminance(gives[b]); });
  for (size_t f : order) {
    if (flickers.size() == LightProbeData::kMaxFlickers || luminance(gives[f]) <= 1e-6f)
      break;
    LightBakeGridFlicker flicker;
    while (flicker.light + 1 < scene.lights.size() && scene.lights[flicker.light].flicker != static_cast<int>(f))
      ++flicker.light;
    flicker.color = gives[f] / luminance(gives[f]);
    flicker.values.resize(points.size());
    for (size_t i = 0; i < points.size(); ++i)
      for (int k = 0; k < 4; ++k) {
        flicker.values[i][k] = luminance(all[i * each + 1 + f][static_cast<size_t>(k)]);
        points[i][static_cast<size_t>(k)] -= flicker.color * flicker.values[i][k];
      }
    flickers.push_back(std::move(flicker));
  }
}

LightBaker::LightBaker(LightBakeScene scene, LightBakeSettings settings, std::vector<LightBakeSurface> surfaces,
                       std::vector<LightBakeGrid> grids)
    : m_impl(std::make_unique<Impl>()) {
  Impl &impl = *m_impl;
  impl.scene = std::move(scene);
  impl.settings = settings;
  impl.settings.samples = std::clamp(settings.samples, 1, 16384);
  impl.settings.bounces = std::clamp(settings.bounces, 1, 16);
  impl.surfaces = std::move(surfaces);
  impl.grids = std::move(grids);
  for (LightBakeScene::Light &light : impl.scene.lights) {
    light.flicker = std::min(light.flicker, LightBakeScene::kMaxFlickers - 1);
    light.flickerSlot = std::clamp(light.flickerSlot, 0, 3);
    impl.flickerCount = std::max(impl.flickerCount, light.flicker + 1);
  }
  impl.buildTree();
  impl.directFlickers.resize(impl.surfaces.size());
  m_flickers.resize(impl.surfaces.size());
  impl.places.resize(impl.surfaces.size());
  impl.valid.resize(impl.surfaces.size());
  impl.direct.resize(impl.surfaces.size());
  m_texels.resize(impl.surfaces.size());
  for (size_t i = 0; i < impl.surfaces.size(); ++i) {
    const LightBakeSurface &surface = impl.surfaces[i];
    const size_t count = static_cast<size_t>(surface.width) * surface.height;
    impl.findPlaces(i);
    impl.valid[i].assign(count, 0);
    impl.direct[i].resize(count);
    m_texels[i].resize(count);
    if (impl.flickerCount > 0) {
      impl.directFlickers[i].resize(count);
      m_flickers[i].resize(count);
    }
    for (int row = 0; row < surface.height; row += kRowsPerJob)
      impl.jobs.push_back({false, static_cast<uint32_t>(i), static_cast<uint32_t>(row),
                           static_cast<uint32_t>(std::min(row + kRowsPerJob, surface.height))});
  }
  impl.pointValid.resize(impl.grids.size());
  m_points.resize(impl.grids.size());
  m_gridFlickers.resize(impl.grids.size());
  impl.gridLight.resize(impl.grids.size());
  for (size_t i = 0; i < impl.grids.size(); ++i) {
    const glm::ivec3 counts = impl.grids[i].counts;
    const uint32_t count = static_cast<uint32_t>(counts.x * counts.y * counts.z);
    impl.pointValid[i].assign(count, 0);
    m_points[i].resize(count);
    impl.gridLight[i].assign(static_cast<size_t>(count) * (impl.flickerCount + 1), LightProbeData::Point{});
    for (uint32_t first = 0; first < count; first += kPointsPerJob)
      impl.jobs.push_back({true, static_cast<uint32_t>(i), first, std::min(first + kPointsPerJob, count)});
  }
  m_jobs = impl.jobs.size();
  // One core is left for the editor
  const int threads = std::max(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1);
  m_running = threads;
  for (int i = 0; i < threads; ++i)
    m_threads.emplace_back([this] { work(); });
}

void LightBaker::work() {
  Impl &impl = *m_impl;
  for (size_t job = m_next++; job < m_jobs && !m_stop; job = m_next++) {
    const Impl::Job &part = impl.jobs[job];
    if (part.grid) {
      for (uint32_t i = part.first; i < part.last && !m_stop; ++i)
        impl.bakePoint(part.index, i, &impl.gridLight[part.index][static_cast<size_t>(i) * (impl.flickerCount + 1)]);
    } else {
      const uint32_t width = static_cast<uint32_t>(impl.surfaces[part.index].width);
      for (uint32_t i = part.first * width; i < part.last * width && !m_stop; ++i)
        impl.bakeTexel(part.index, i, m_texels[part.index][i], impl.direct[part.index][i],
                       impl.flickerCount > 0 ? &m_flickers[part.index][i] : nullptr,
                       impl.flickerCount > 0 ? &impl.directFlickers[part.index][i] : nullptr);
    }
    ++m_finished;
  }
  --m_running;
}

int LightBaker::width(size_t surface) const { return m_impl->surfaces[surface].width; }

float LightBaker::progress() const {
  return m_jobs == 0 ? 1.0f : static_cast<float>(m_finished.load()) / static_cast<float>(m_jobs);
}

void LightBaker::wait() {
  if (m_threads.empty())
    return;
  for (std::thread &thread : m_threads)
    thread.join();
  m_threads.clear();
  if (m_stop)
    return;
  for (size_t i = 0; i < m_texels.size(); ++i)
    m_impl->finishSurface(i, m_texels[i], m_flickers[i]);
  for (size_t i = 0; i < m_points.size(); ++i)
    m_impl->finishGrid(i, m_points[i], m_gridFlickers[i]);
}

LightBaker::~LightBaker() {
  m_stop = true;
  for (std::thread &thread : m_threads)
    thread.join();
}
