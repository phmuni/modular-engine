#include "rendering/decals.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/random.h"
#include "rendering/resources/material.h"
#include "systems/resourceSystem.h"
#include "systems/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <random>

namespace {
constexpr size_t kMaxVertices = 60000; // of a decal on one thing: more is a decal too large for what it is on
constexpr float kSolid = 0.95f;        // models more see-through than this take none

bool finite(const glm::mat4 &m) {
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      if (!std::isfinite(m[i][j]))
        return false;
  return true;
}

float between01(float value, float otherwise) {
  return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : otherwise;
}

uint64_t mix(uint64_t hash, uint64_t value) { return (hash ^ value) * 1099511628211ull; }

uint64_t mix(uint64_t hash, const glm::mat4 &matrix) {
  uint32_t bits[16];
  std::memcpy(bits, &matrix[0][0], sizeof(bits));
  for (uint32_t value : bits)
    hash = mix(hash, value);
  return hash;
}

// The bones of a point between two corners, `t` of the way: the four that weigh most of both, weighed as it is placed
void mixSkin(const glm::vec4 &jointsA, const glm::vec4 &weightsA, const glm::vec4 &jointsB, const glm::vec4 &weightsB,
             float t, glm::vec4 &joints, glm::vec4 &weights) {
  if (weightsA == glm::vec4(0.0f) && weightsB == glm::vec4(0.0f)) {
    joints = weights = glm::vec4(0.0f);
    return;
  }
  float ids[8], amounts[8];
  int count = 0;
  const auto add = [&](float id, float amount) {
    if (!(amount > 0.0f))
      return;
    for (int i = 0; i < count; ++i)
      if (ids[i] == id) {
        amounts[i] += amount;
        return;
      }
    ids[count] = id;
    amounts[count++] = amount;
  };
  for (int i = 0; i < 4; ++i) {
    add(jointsA[i], weightsA[i] * (1.0f - t));
    add(jointsB[i], weightsB[i] * t);
  }
  joints = weights = glm::vec4(0.0f);
  float total = 0.0f;
  for (int slot = 0; slot < 4 && count > 0; ++slot) {
    const int most = static_cast<int>(std::max_element(amounts, amounts + count) - amounts);
    joints[slot] = ids[most];
    weights[slot] = amounts[most];
    total += amounts[most];
    ids[most] = ids[count - 1];
    amounts[most] = amounts[--count];
  }
  if (total > 0.0f)
    weights /= total;
}

// Joint matrices blended by a vertex's weights, as the vertex shader does (skinMatrix)
glm::mat4 skinMatrix(const std::vector<glm::mat4> &pose, const glm::vec4 &joints, const glm::vec4 &weights) {
  glm::mat4 sum(0.0f);
  for (int i = 0; i < 4; ++i) {
    const size_t joint = static_cast<size_t>(std::max(joints[i], 0.0f));
    if (weights[i] != 0.0f && joint < pose.size())
      sum += pose[joint] * weights[i];
  }
  sum[3][3] = weights.x + weights.y + weights.z + weights.w;
  return sum;
}

// A thing a decal can be on
bool takesDecals(Entity entity, ComponentManager &components) {
  if (!components.has<Transform>(entity))
    return false;
  const Terrain *terrain = components.tryGet<Terrain>(entity);
  if (terrain && terrain->data && terrain->size > 0.0f)
    return true;
  const Model *model = components.tryGet<Model>(entity);
  return model && model->opacity >= kSolid && model->farState != FarState::StandIn &&
         model->farState != FarState::StandInAway;
}

glm::mat4 matrixOf(Entity entity, ComponentManager &components) {
  const Transform &transform = components.get<Transform>(entity);
  return components.has<Terrain>(entity) ? glm::translate(glm::mat4(1.0f), transform.position)
                                         : TransformSystem::calculateModelMatrix(transform);
}
} // namespace

namespace decals {
glm::mat4 boxAt(const glm::vec3 &position, const glm::vec3 &normal, float turnDegrees, const glm::vec2 &size,
                float depth) {
  const float length = glm::length(normal);
  const glm::vec3 y = length > 1e-6f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
  // The picture's top is up on a wall, and north (-Z) on a floor or a ceiling
  const glm::vec3 helper = std::abs(y.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, -1.0f);
  const glm::vec3 top = glm::normalize(helper - y * glm::dot(helper, y));
  const glm::vec3 right = glm::cross(top, y);
  const float turn = glm::radians(turnDegrees);
  const glm::vec3 z = -(top * std::cos(turn) - right * std::sin(turn));
  const glm::vec3 x = glm::cross(y, z);
  return glm::mat4(glm::vec4(x * size.x, 0.0f), glm::vec4(y * depth, 0.0f), glm::vec4(z * size.y, 0.0f),
                   glm::vec4(position, 1.0f));
}

Cutter::Cutter(const glm::mat4 &box, const glm::mat4 &model, float maxAngleDegrees) : m_model(model) {
  const float boxVolume = glm::determinant(glm::mat3(box)), modelVolume = glm::determinant(glm::mat3(model));
  if (!finite(box) || !finite(model) || std::abs(boxVolume) < 1e-12f || std::abs(modelVolume) < 1e-12f)
    return;
  m_toBox = glm::inverse(box) * model;
  m_normals = glm::transpose(glm::inverse(glm::mat3(model)));
  m_up = glm::normalize(glm::vec3(box[1]));
  m_tangent = glm::inverse(glm::mat3(model)) * glm::vec3(box[0]);
  m_tangent = glm::normalize(m_tangent);
  m_minCosine = std::cos(glm::radians(std::clamp(maxAngleDegrees, 0.0f, 89.0f)));
  m_valid = finite(m_toBox);
}

bool Cutter::reaches(const glm::vec3 &min, const glm::vec3 &max) const {
  // The bounds' box, in the space of the decal's, has an axis that keeps them apart or may touch it
  const glm::vec3 center = glm::vec3(m_toBox * glm::vec4((min + max) * 0.5f, 1.0f)), half = (max - min) * 0.5f;
  for (int axis = 0; axis < 3; ++axis) {
    const float extent = std::abs(m_toBox[0][axis]) * half.x + std::abs(m_toBox[1][axis]) * half.y +
                         std::abs(m_toBox[2][axis]) * half.z;
    if (std::abs(center[axis]) > 0.5f + extent)
      return false;
  }
  return m_valid;
}

void Cutter::cut(const Corner (&triangle)[3], bool bothSides, std::vector<DecalVertex> &out) const {
  struct Point {
    glm::vec3 at; // in the box
    Corner corner;
  };
  Point points[10], next[10];
  int count = 3;
  for (int i = 0; i < 3; ++i)
    points[i] = {glm::vec3(m_toBox * glm::vec4(triangle[i].position, 1.0f)), triangle[i]};
  for (int axis = 0; axis < 3; ++axis) {
    const float a = points[0].at[axis], b = points[1].at[axis], c = points[2].at[axis];
    if (std::min({a, b, c}) > 0.5f || std::max({a, b, c}) < -0.5f)
      return;
  }
  // Which way it faces, in the world: as its corners' normals do, whatever way it winds
  glm::vec3 face = m_normals * glm::cross(triangle[1].position - triangle[0].position,
                                          triangle[2].position - triangle[0].position);
  const float length = glm::length(face);
  if (!(length > 1e-20f))
    return;
  face /= length;
  if (glm::dot(face, m_normals * (triangle[0].normal + triangle[1].normal + triangle[2].normal)) < 0.0f)
    face = -face;
  const float cosine = glm::dot(face, m_up);
  if ((bothSides ? std::abs(cosine) : cosine) < m_minCosine)
    return;

  for (int plane = 0; plane < 6 && count >= 3; ++plane) {
    const int axis = plane / 2;
    const float side = plane % 2 ? -1.0f : 1.0f;
    int kept = 0;
    for (int i = 0; i < count; ++i) {
      const Point &from = points[i], &to = points[(i + 1) % count];
      const float before = 0.5f - side * from.at[axis], after = 0.5f - side * to.at[axis];
      if (before >= 0.0f)
        next[kept++] = from;
      if ((before >= 0.0f) != (after >= 0.0f)) {
        const float t = before / (before - after);
        Point made{glm::mix(from.at, to.at, t),
                   {glm::mix(from.corner.position, to.corner.position, t),
                    glm::mix(from.corner.normal, to.corner.normal, t),
                    glm::mix(from.corner.lightmapUv, to.corner.lightmapUv, t)}};
        mixSkin(from.corner.joints, from.corner.weights, to.corner.joints, to.corner.weights, t, made.corner.joints,
                made.corner.weights);
        next[kept++] = made;
      }
    }
    count = kept;
    std::copy(next, next + count, points);
  }
  const auto vertex = [&](const Point &point) {
    DecalVertex made{};
    made.position = point.corner.position;
    made.normal = point.corner.normal;
    made.uv = glm::vec2(point.at.x + 0.5f, 0.5f - point.at.z);
    made.tangent = glm::vec4(m_tangent, 1.0f);
    made.fade.z = point.at.y;
    made.lightmapUv = point.corner.lightmapUv;
    made.joints = point.corner.joints;
    made.weights = point.corner.weights;
    return made;
  };
  for (int i = 2; i < count; ++i) {
    out.push_back(vertex(points[0]));
    out.push_back(vertex(points[i - 1]));
    out.push_back(vertex(points[i]));
  }
}
} // namespace decals

int Decals::count() const { return static_cast<int>(m_added.size()); }

void Decals::setMax(int count) {
  m_max = std::clamp(count, 0, 1024);
  if (m_added.size() > static_cast<size_t>(m_max)) {
    m_added.erase(m_added.begin(), m_added.end() - m_max);
    m_dirty = true;
  }
}

void Decals::clear() {
  m_dirty = m_dirty || !m_added.empty();
  m_added.clear();
}

bool Decals::remove(int id) {
  const auto found = std::find_if(m_added.begin(), m_added.end(), [&](const Item &item) { return item.id == id; });
  if (found == m_added.end())
    return false;
  m_added.erase(found);
  m_dirty = true;
  return true;
}

uint64_t Decals::stateOf(Entity entity, ComponentManager &components, ResourceSystem &resources) {
  uint64_t state = mix(1469598103934665603ull, static_cast<uint64_t>(entity));
  if (const Terrain *terrain = components.tryGet<Terrain>(entity); terrain && terrain->data) {
    float shape[2] = {terrain->size, terrain->height};
    uint32_t bits[2];
    std::memcpy(bits, shape, sizeof(bits));
    return mix(mix(mix(state, terrain->data->edit), bits[0]), bits[1]);
  }
  const Model &model = components.get<Model>(entity);
  state = mix(mix(state, model.meshHandle), resources.getMesh(model.meshHandle).revision());
  for (size_t part = 0; part < model.hiddenParts.size(); ++part)
    state = mix(state, model.hiddenParts[part] ? part + 1 : 0);
  // What of it is cut-out or see-through takes none
  for (uint32_t handle : model.materialHandles) {
    const Material &material = resources.getMaterial(handle);
    state = mix(state, static_cast<uint64_t>(material.getAlphaMode()) * 2 + (material.isDoubleSided() ? 1 : 0));
  }
  return state;
}

std::vector<Decals::Surface> Decals::surfacesIn(const glm::mat4 &box, ComponentManager &components,
                                                ResourceSystem &resources, const Test &accept) const {
  std::vector<Surface> found;
  const glm::vec3 center(box[3]);
  const float radius = 0.5f * (glm::length(glm::vec3(box[0])) + glm::length(glm::vec3(box[1])) +
                               glm::length(glm::vec3(box[2])));
  if (!finite(box))
    return found;
  components.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = components.tryGet<Transform>(entity);
    if (!transform || components.has<Terrain>(entity))
      return;
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    // A pose may reach out of the rest pose's bounds: an animated model's are taken twice as large
    const float grow = mesh.isSkinned() ? 2.0f : 1.0f;
    // Cheap and generous first: most of the scene is nowhere near
    const float scale = std::max({std::abs(transform->scale.x), std::abs(transform->scale.y), std::abs(transform->scale.z)});
    const float reach = radius + (glm::length(mesh.getBoundsCenter()) + mesh.getBoundsRadius() * grow) * scale;
    const glm::vec3 apart = transform->position - center;
    if (!(glm::dot(apart, apart) <= reach * reach) || !mesh.isLoaded() || (mesh.isSkinned() && !m_poses) ||
        !takesDecals(entity, components))
      return;
    const glm::mat4 matrix = TransformSystem::calculateModelMatrix(*transform);
    const glm::vec3 middle = mesh.getBoundsCenter(), half = (mesh.getBoundsMax() - mesh.getBoundsMin()) * 0.5f * grow;
    if (!decals::Cutter(box, matrix, 0.0f).reaches(middle - half, middle + half) || (accept && !accept(entity)))
      return;
    found.push_back({entity, matrix, stateOf(entity, components, resources)});
  });
  components.forEachComponent<Terrain>([&](Entity entity, Terrain &terrain) {
    if (!takesDecals(entity, components) || (accept && !accept(entity)))
      return;
    const glm::mat4 matrix = matrixOf(entity, components);
    const glm::vec3 half(terrain.size * 0.5f, terrain.height, terrain.size * 0.5f);
    if (decals::Cutter(box, matrix, 0.0f).reaches(-half, half))
      found.push_back({entity, matrix, stateOf(entity, components, resources)});
  });
  std::sort(found.begin(), found.end(), [](const Surface &a, const Surface &b) { return a.entity < b.entity; });
  return found;
}

bool Decals::cutOn(Item &item, const Surface &surface, ComponentManager &components, ResourceSystem &resources) {
  const decals::Cutter cutter(item.box, surface.model, item.look.maxAngle);
  if (!cutter.valid())
    return false;
  Piece sides[2]; // what is seen from one side, and from both
  for (int i = 0; i < 2; ++i) {
    sides[i].surface = surface;
    sides[i].bothSides = i == 1;
  }

  if (const Terrain *terrain = components.tryGet<Terrain>(surface.entity); terrain && terrain->data) {
    const TerrainData &data = *terrain->data;
    const float spacing = terrain->spacing(), half = terrain->size * 0.5f;
    const glm::vec3 origin(surface.model[3]);
    // The squares of the ground around the box
    const glm::vec3 reach = 0.5f * (glm::abs(glm::vec3(item.box[0])) + glm::abs(glm::vec3(item.box[1])) +
                                    glm::abs(glm::vec3(item.box[2])));
    const glm::vec3 middle = glm::vec3(item.box[3]) - origin;
    const auto square = [&](float at) { return static_cast<int>(std::clamp(std::floor((at + half) / spacing), 0.0f,
                                                                             static_cast<float>(data.samples - 2))); };
    const auto corner = [&](int x, int z) {
      decals::Cutter::Corner made;
      made.position = glm::vec3(x * spacing - half,
                                (static_cast<float>(data.heights[data.at(x, z)]) - TerrainData::kFlat) / 65535.0f * terrain->height,
                                z * spacing - half);
      made.normal = terrain::normalAt(*terrain, origin, origin.x + made.position.x, origin.z + made.position.z);
      return made;
    };
    // No more than so many, around its middle: a decal as large as the land would stop the game
    constexpr int kMostSquares = 128; // to each side
    const int centerX = square(middle.x), centerZ = square(middle.z);
    const int firstX = std::max(square(middle.x - reach.x), centerX - kMostSquares);
    const int firstZ = std::max(square(middle.z - reach.z), centerZ - kMostSquares);
    const int lastX = std::min(square(middle.x + reach.x), centerX + kMostSquares);
    const int lastZ = std::min(square(middle.z + reach.z), centerZ + kMostSquares);
    for (int z = firstZ; z <= lastZ && sides[0].vertices.size() < kMaxVertices; ++z)
      for (int x = firstX; x <= lastX && sides[0].vertices.size() < kMaxVertices; ++x) {
        const decals::Cutter::Corner a = corner(x, z), b = corner(x + 1, z), c = corner(x, z + 1), d = corner(x + 1, z + 1);
        cutter.cut({a, c, b}, false, sides[0].vertices);
        cutter.cut({b, c, d}, false, sides[0].vertices);
      }
  } else {
    const Model &model = components.get<Model>(surface.entity);
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    Shape &shape = m_shapes[model.meshHandle];
    if (shape.geometry.indices.empty() || shape.revision != mesh.revision()) {
      shape.geometry = mesh.readGeometry();
      shape.skin = mesh.readSkin();
      shape.revision = mesh.revision();
    }
    shape.used = m_frame;
    const MeshGeometry &geometry = shape.geometry;
    // An animated model is cut as it is posed now; each vertex made is taken back to the rest pose by its bones' matrices
    // of now, so the bones take it along from there
    const std::vector<glm::mat4> *pose = nullptr;
    std::vector<glm::vec3> posed, posedNormals;
    if (mesh.isSkinned()) {
      pose = m_poses ? m_poses(surface.entity) : nullptr;
      if (!pose || pose->empty() || shape.skin.size() != geometry.vertices.size())
        return false;
      posed.resize(geometry.vertices.size());
      posedNormals.resize(geometry.vertices.size());
      for (size_t v = 0; v < geometry.vertices.size(); ++v) {
        const glm::mat4 skin = skinMatrix(*pose, shape.skin[v].joints, shape.skin[v].weights);
        posed[v] = glm::vec3(skin * glm::vec4(geometry.vertices[v].position, 1.0f));
        posedNormals[v] = glm::mat3(skin) * geometry.vertices[v].normal;
      }
    }
    const std::vector<glm::vec2> *lightmapUvs = mesh.lightmapUvs() ? &mesh.lightmapUvs()->uvs : nullptr;
    if (lightmapUvs && lightmapUvs->size() != geometry.vertices.size())
      lightmapUvs = nullptr;
    const auto &parts = mesh.getSubmeshes();
    for (size_t part = 0; part < parts.size(); ++part) {
      if (!model.isPartVisible(part))
        continue;
      const Material &material = resources.getMaterial(part < model.materialHandles.size() ? model.materialHandles[part] : 0);
      if (material.getAlphaMode() != AlphaMode::Opaque)
        continue;
      const bool bothSides = material.isDoubleSided();
      std::vector<DecalVertex> &out = sides[bothSides ? 1 : 0].vertices;
      const size_t from = out.size();
      const size_t end = std::min<size_t>(static_cast<size_t>(parts[part].indexStart) + parts[part].indexCount, geometry.indices.size());
      for (size_t i = parts[part].indexStart; i + 2 < end && out.size() < kMaxVertices; i += 3) {
        decals::Cutter::Corner corners[3];
        bool good = true;
        for (int k = 0; k < 3; ++k) {
          const uint32_t index = geometry.indices[i + k];
          if (index >= geometry.vertices.size()) {
            good = false;
            break;
          }
          if (pose) {
            corners[k].position = posed[index];
            corners[k].normal = posedNormals[index];
            corners[k].joints = shape.skin[index].joints;
            corners[k].weights = shape.skin[index].weights;
          } else {
            corners[k].position = geometry.vertices[index].position;
            corners[k].normal = geometry.vertices[index].normal;
          }
          if (lightmapUvs)
            corners[k].lightmapUv = (*lightmapUvs)[index];
        }
        if (good)
          cutter.cut(corners, bothSides, out);
      }
      if (!pose)
        continue;
      for (size_t v = from; v < out.size(); ++v) {
        DecalVertex &vertex = out[v];
        const glm::mat4 skin = skinMatrix(*pose, vertex.joints, vertex.weights);
        if (!(std::abs(glm::determinant(glm::mat3(skin))) > 1e-12f) || !finite(skin))
          continue; // bones scaled to nothing: the model is flat there now, and so is the decal
        const glm::mat4 back = glm::inverse(skin);
        vertex.position = glm::vec3(back * glm::vec4(vertex.position, 1.0f));
        vertex.normal = glm::mat3(back) * vertex.normal;
        vertex.tangent = glm::vec4(glm::normalize(glm::mat3(back) * glm::vec3(vertex.tangent)), vertex.tangent.w);
      }
    }
    for (Piece &piece : sides)
      piece.skinned = pose != nullptr;
  }
  bool any = false;
  for (Piece &piece : sides)
    if (!piece.vertices.empty()) {
      item.pieces.push_back(std::move(piece));
      any = true;
    }
  return any;
}

void Decals::cut(Item &item, const std::vector<Surface> &surfaces, ComponentManager &components, ResourceSystem &resources) {
  std::vector<Piece> before = std::move(item.pieces);
  item.pieces.clear();
  // What is on an animated model keeps the pose it was cut in: cut again, it would take the pose of now, somewhere else
  const bool sameBox = item.cutBox == item.box && item.cutMaxAngle == item.look.maxAngle;
  for (const Surface &surface : surfaces) {
    bool kept = false;
    for (Piece &piece : before)
      if (sameBox && piece.skinned && piece.surface.entity == surface.entity && piece.surface.state == surface.state &&
          piece.surface.model == surface.model) {
        item.pieces.push_back(std::move(piece));
        piece.surface.entity = -1;
        kept = true;
      }
    if (!kept)
      cutOn(item, surface, components, resources);
  }
  item.cutBox = item.box;
  item.cutMaxAngle = item.look.maxAngle;
  m_dirty = true;
}

void Decals::loadTextures(Item &item, ResourceSystem &resources) {
  const auto load = [&](const std::string &path, TextureKind kind) {
    return path.empty() ? 0 : resources.loadTexture(EngineConfig::resolveAsset(path), kind);
  };
  item.texture = load(item.look.texture, TextureKind::Color);
  item.normalMap = load(item.look.normalMap, TextureKind::Normal);
}

int Decals::add(const DecalOptions &options, ComponentManager &components, ResourceSystem &resources, float now) {
  if (m_max == 0)
    return 0;
  Item item;
  item.look = options;
  const glm::vec2 size = glm::abs(options.size);
  item.look.size = size;
  item.look.depth = std::abs(options.reach.value_or(std::clamp(std::max(size.x, size.y) * 0.5f, 0.05f, 1.0f)));
  const float turn = options.turn ? *options.turn : std::uniform_real_distribution<float>(0.0f, 360.0f)(Random::generator());
  item.box = decals::boxAt(options.position, options.normal, turn, size, item.look.depth);
  const std::vector<Surface> surfaces = surfacesIn(item.box, components, resources, [&](Entity entity) {
    return !components.has<Hidden>(entity) && (options.entity == -1 || entity == options.entity);
  });
  cut(item, surfaces, components, resources);
  if (item.pieces.empty())
    return 0;
  if (options.life > 0.0f && std::isfinite(options.life)) {
    item.ends = now + options.life;
    item.fade = std::isfinite(options.fade) ? std::clamp(options.fade, 0.0f, options.life) : 0.0f;
  }
  loadTextures(item, resources);
  item.id = m_nextId++;
  m_added.push_back(std::move(item));
  if (m_added.size() > static_cast<size_t>(m_max))
    m_added.erase(m_added.begin());
  return m_added.back().id;
}

bool Decals::keepUp(Item &item, ComponentManager &components, ResourceSystem &resources) {
  // What is only hidden or far for now keeps its decals: they are not drawn then
  const auto there = [&](Entity entity) {
    if (!components.has<Transform>(entity))
      return false;
    const Terrain *terrain = components.tryGet<Terrain>(entity);
    return (terrain && terrain->data) || components.has<Model>(entity);
  };
  bool changed = false;
  for (const Piece &piece : item.pieces) {
    const Entity entity = piece.surface.entity;
    if (!there(entity) || stateOf(entity, components, resources) != piece.surface.state)
      changed = true;
  }
  if (!changed)
    return true;
  // Cut again from what is still there, each where it was when it was first cut
  std::vector<Surface> surfaces;
  for (const Piece &piece : item.pieces) {
    Surface surface = piece.surface;
    if (!there(surface.entity) || (!surfaces.empty() && surfaces.back().entity == surface.entity))
      continue;
    surface.state = stateOf(surface.entity, components, resources);
    surfaces.push_back(surface);
  }
  cut(item, surfaces, components, resources);
  return !item.pieces.empty();
}

void Decals::place(Entity entity, Item &item, ComponentManager &components, ResourceSystem &resources,
                   const Test &isStatic, bool running) {
  // While the game runs, what moves keeps what it was given (it takes it along) and is not painted anew as it passes
  const auto moves = [&](Entity other) { return isStatic && !components.has<Terrain>(other) && !isStatic(other); };
  const bool settled = running && !item.waiting;
  std::vector<Surface> surfaces = surfacesIn(item.box, components, resources, [&](Entity other) {
    return other != entity && !(settled && moves(other));
  });
  if (settled) {
    for (const Piece &piece : item.pieces) {
      Surface kept = piece.surface;
      const bool listed = std::any_of(surfaces.begin(), surfaces.end(), [&](const Surface &s) { return s.entity == kept.entity; });
      if (listed || !moves(kept.entity) || !components.has<Transform>(kept.entity) || !components.has<Model>(kept.entity))
        continue;
      kept.state = stateOf(kept.entity, components, resources);
      surfaces.push_back(kept);
    }
    std::sort(surfaces.begin(), surfaces.end(), [](const Surface &a, const Surface &b) { return a.entity < b.entity; });
  }
  uint64_t state = 1469598103934665603ull;
  for (const Surface &surface : surfaces)
    state = mix(mix(state, surface.state), surface.model);
  if (!item.waiting && state == item.surfaces)
    return;
  item.waiting = false;
  item.surfaces = state;
  cut(item, surfaces, components, resources);
}

void Decals::update(ComponentManager &components, ResourceSystem &resources, float now, const Test &isStatic,
                    bool running) {
  m_now = now;
  ++m_frame;

  const size_t before = m_added.size();
  m_added.erase(std::remove_if(m_added.begin(), m_added.end(),
                               [&](Item &item) {
                                 return (item.ends > 0.0f && now >= item.ends) || !keepUp(item, components, resources);
                               }),
                m_added.end());
  m_dirty = m_dirty || m_added.size() != before;

  for (auto each = m_placed.begin(); each != m_placed.end();) {
    const bool there = components.has<Decal>(each->first) && components.has<Transform>(each->first) &&
                       !components.has<Hidden>(each->first);
    m_dirty = m_dirty || !there;
    each = there ? std::next(each) : m_placed.erase(each);
  }
  components.forEachComponent<Decal>([&](Entity entity, Decal &decal) {
    const Transform *transform = components.tryGet<Transform>(entity);
    if (!transform || components.has<Hidden>(entity))
      return;
    const auto [found, added] = m_placed.try_emplace(entity);
    Item &item = found->second;
    const glm::mat4 box = TransformSystem::calculateModelMatrix(*transform) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(decal.size.x, decal.depth, decal.size.y));
    if (!added && item.look == decal && item.box == box)
      return;
    if (added || item.look.texture != decal.texture || item.look.normalMap != decal.normalMap) {
      item.look = decal;
      loadTextures(item, resources);
    }
    if (added || item.box != box || item.look.maxAngle != decal.maxAngle)
      item.waiting = true;
    item.id = added ? m_nextId++ : item.id;
    item.look = decal;
    item.box = box;
    m_dirty = true;
  });
  // What is around a component's decal may have come, gone or moved: one of them is looked at each frame
  if (!m_placed.empty()) {
    auto next = m_placed.upper_bound(m_lastChecked);
    if (next == m_placed.end())
      next = m_placed.begin();
    m_lastChecked = next->first;
    place(next->first, next->second, components, resources, isStatic, running);
  }
  for (auto &[entity, item] : m_placed)
    if (item.waiting)
      place(entity, item, components, resources, isStatic, running);

  for (auto each = m_shapes.begin(); each != m_shapes.end();)
    each = each->second.used + 600 < m_frame ? m_shapes.erase(each) : std::next(each);
  if (m_dirty)
    rebuild();
}

void Decals::rebuild() {
  m_dirty = false;
  m_upload = true;
  m_batches.clear();
  m_vertices.clear();
  std::vector<const Item *> items;
  for (const auto &[entity, item] : m_placed)
    items.push_back(&item);
  for (const Item &item : m_added)
    items.push_back(&item);
  // The newest over the others
  std::stable_sort(items.begin(), items.end(), [](const Item *a, const Item *b) { return a->id < b->id; });

  std::vector<std::vector<std::pair<const Item *, const Piece *>>> members;
  for (const Item *item : items)
    for (const Piece &piece : item->pieces) {
      Batch batch;
      batch.entity = piece.surface.entity;
      batch.texture = item->texture;
      batch.normalMap = item->normalMap;
      batch.roughness = between01(item->look.roughness, 0.9f);
      batch.metallic = between01(item->look.metallic, 0.0f);
      batch.blend = item->look.blend;
      batch.bothSides = piece.bothSides;
      batch.skinned = piece.skinned;
      size_t at = 0;
      for (; at < m_batches.size(); ++at) {
        const Batch &other = m_batches[at];
        if (other.entity == batch.entity && other.texture == batch.texture && other.normalMap == batch.normalMap &&
            other.roughness == batch.roughness && other.metallic == batch.metallic && other.blend == batch.blend &&
            other.bothSides == batch.bothSides && other.skinned == batch.skinned)
          break;
      }
      if (at == m_batches.size()) {
        m_batches.push_back(batch);
        members.emplace_back();
      }
      members[at].emplace_back(item, &piece);
    }
  for (size_t at = 0; at < m_batches.size(); ++at) {
    Batch &batch = m_batches[at];
    batch.first = static_cast<int>(m_vertices.size());
    glm::vec3 min(std::numeric_limits<float>::max()), max(-std::numeric_limits<float>::max());
    for (const auto &[item, piece] : members[at]) {
      const glm::vec3 &given = item->look.color;
      const bool good = std::isfinite(given.x) && std::isfinite(given.y) && std::isfinite(given.z);
      const glm::vec3 color = good ? glm::max(given, glm::vec3(0.0f)) : glm::vec3(1.0f);
      for (DecalVertex vertex : piece->vertices) {
        vertex.color = glm::vec4(color, between01(item->look.opacity, 1.0f));
        vertex.fade.x = item->ends;
        vertex.fade.y = item->fade > 0.0f ? 1.0f / item->fade : 0.0f;
        m_vertices.push_back(vertex);
        min = glm::min(min, vertex.position);
        max = glm::max(max, vertex.position);
      }
    }
    batch.count = static_cast<int>(m_vertices.size()) - batch.first;
    batch.center = (min + max) * 0.5f;
    batch.radius = glm::length(max - min) * 0.5f;
  }
}

GLuint Decals::vertexArray() {
  if (!m_vao) {
    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    const auto attribute = [](GLuint location, GLint size, size_t offset) {
      glVertexAttribPointer(location, size, GL_FLOAT, GL_FALSE, sizeof(DecalVertex), reinterpret_cast<void *>(offset));
      glEnableVertexAttribArray(location);
    };
    attribute(0, 3, offsetof(DecalVertex, position));
    attribute(1, 3, offsetof(DecalVertex, normal));
    attribute(2, 2, offsetof(DecalVertex, uv));
    attribute(10, 4, offsetof(DecalVertex, tangent));
    // Color and fade where an instance's lightmap place and matrix would be (decals are not instanced), so the joints
    // and weights are where the vertex shader skins from
    attribute(15, 4, offsetof(DecalVertex, color));
    attribute(3, 4, offsetof(DecalVertex, fade));
    attribute(11, 4, offsetof(DecalVertex, joints));
    attribute(12, 4, offsetof(DecalVertex, weights));
    attribute(14, 2, offsetof(DecalVertex, lightmapUv));
    glBindVertexArray(0);
    m_upload = true;
  }
  if (m_upload) {
    m_upload = false;
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_vertices.size() * sizeof(DecalVertex)), m_vertices.data(),
                 GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
  }
  return m_vao;
}
