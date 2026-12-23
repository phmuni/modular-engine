// Engine: baked lighting (see components/lightmap.h and components/lightProbeVolume.h). A bake copies the open scenes'
// static models, the lights that are not real-time and the sky for the path tracer (rendering/lightBaker.h), which
// works in the background, and puts what it found into the lightmaps' and light probe volumes' files.

#include "engine/engine.h"

#include "components/animationStateMachine.h"
#include "components/hidden.h"
#include "components/lightPlacement.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/name.h"
#include "components/terrain.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/lightBaker.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/textureUploader.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneSky.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <glm/gtc/packing.hpp>
#include <limits>

// A bake under way: the path tracer, and where each thing it makes goes
struct Engine::LightingBake {
  struct Volume {
    Entity entity;
    LightProbeData data; // all but the points
  };
  struct Map {
    Entity entity;
    LightmapData data; // all but the texels
  };
  struct Rect { // a surface of the baker's
    size_t map;
    int page, x, y;
  };
  std::vector<Volume> volumes; // in the order of the baker's grids
  std::vector<Map> maps;
  std::vector<Rect> rects;
  std::unique_ptr<LightBaker> baker;
  std::vector<BakedLightId> lights; // the baker's
  std::chrono::steady_clock::time_point start;
};

namespace {
constexpr int kSmallestSurface = 8; // texels across
constexpr int kLargestSurface = 1024;

uint64_t hashBytes(const void *data, size_t size, uint64_t hash) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  return hash;
}
// To a thousandth, so a value that went through a scene file still counts as the same
void mix(uint64_t &hash, float value) {
  const int64_t rounded = std::isfinite(value) ? std::llround(std::clamp(value, -1e12f, 1e12f) * 1000.0) : 0;
  hash = hashBytes(&rounded, sizeof(rounded), hash);
}
void mix(uint64_t &hash, const glm::vec3 &value) {
  mix(hash, value.x);
  mix(hash, value.y);
  mix(hash, value.z);
}
void mix(uint64_t &hash, const std::string &text) { hash = hashBytes(text.data(), text.size(), hash); }
constexpr uint64_t kHashStart = 1469598103934665603ull;

std::string fileSafe(const std::string &name, const std::string &fallback) {
  std::string safe;
  for (unsigned char c : name)
    safe += (std::isalnum(c) || c == '-' || c == '_') ? static_cast<char>(c) : '_';
  return safe.empty() ? fallback : safe;
}

// A texture's average color, as it is stored (the last of its levels holds it)
glm::vec3 averageColor(GLuint texture) {
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
  glBindTexture(GL_TEXTURE_2D, texture);
  int level = -1, width = 0, height = 0;
  GLint first = 0, last = 0;
  glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, &first);
  glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &last);
  for (int i = first; i <= std::min(last, 16); ++i) {
    GLint w = 0, h = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, i, GL_TEXTURE_WIDTH, &w);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, i, GL_TEXTURE_HEIGHT, &h);
    if (w <= 0 || h <= 0)
      break;
    level = i;
    width = w;
    height = h;
  }
  glm::vec4 sum(0.0f);
  if (level >= 0) {
    std::vector<glm::vec4> texels(static_cast<size_t>(width) * height);
    glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_FLOAT, texels.data());
    for (const glm::vec4 &texel : texels)
      sum += texel;
    sum /= static_cast<float>(texels.size());
  } else {
    sum = glm::vec4(0.5f);
  }
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
  return glm::vec3(sum);
}

// A surface waiting for its place on a page
struct Piece {
  size_t surface;
  int width, height;
  int page = 0, x = 0, y = 0;
};
// Places the pieces in rows on square pages: how many pages it takes (a piece must fit a page)
int packPages(std::vector<Piece *> &pieces, int size) {
  std::stable_sort(pieces.begin(), pieces.end(), [](const Piece *a, const Piece *b) { return a->height > b->height; });
  int page = 0, x = 0, y = 0, row = 0;
  for (Piece *piece : pieces) {
    if (x + piece->width > size) {
      x = 0;
      y += row;
      row = 0;
    }
    if (y + piece->height > size) {
      ++page;
      x = y = row = 0;
    }
    piece->page = page;
    piece->x = x;
    piece->y = y;
    x += piece->width;
    row = std::max(row, piece->height);
  }
  return page + 1;
}
} // namespace

// Where a baked file goes: its own bakedPath (`current`) when the project chose one (absolute, or starting with ../;
// only one that ends as such a file does, so that a scene cannot have a bake write over some other file), else
// lighting/<scene file name>/<entity name><extension> relative to assets/
std::string Engine::lightingFile(Entity entity, const std::string &current, const char *extension) {
  const std::filesystem::path chosen(current);
  if ((chosen.is_absolute() || current.compare(0, 3, "../") == 0) && chosen.extension() == extension)
    return current;
  std::string stem = "untitled";
  const int scene = m_entityManager.sceneOf(entity);
  if (const EntityManager::Scene *open = m_entityManager.findScene(scene))
    if (!open->path.empty())
      stem = fileSafe(std::filesystem::path(open->path).stem().string(), "scene");
  auto nameOf = [&](Entity each) {
    const Name *name = m_componentManager.tryGet<Name>(each);
    return fileSafe(name ? name->name : std::string(), "lighting");
  };
  std::string name = nameOf(entity);
  auto other = [&](Entity each) {
    if (each < entity && m_entityManager.sceneOf(each) == scene && nameOf(each) == nameOf(entity))
      name = nameOf(entity) + "_" + std::to_string(entity);
  };
  m_componentManager.forEachComponent<LightProbeVolume>([&](Entity each, LightProbeVolume &) { other(each); });
  m_componentManager.forEachComponent<Lightmap>([&](Entity each, Lightmap &) { other(each); });
  return "lighting/" + stem + "/" + name + extension;
}

// Everything a bake depends on in the scenes: a sum, so the order of the entities does not matter
uint64_t Engine::lightingSceneHash() {
  uint64_t scene = 0;
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  m_componentManager.forEachComponent<Model>([&](Entity id, Model &model) {
    const Transform *transform = m_componentManager.tryGet<Transform>(id);
    if (!transform || has<Hidden>(id) || !m_editing.isStaticModel(id))
      return;
    uint64_t one = kHashStart;
    mix(one, transform->position);
    mix(one, transform->rotation);
    mix(one, transform->scale);
    mix(one, model.opacity);
    mix(one, model.lightmapScale);
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    mix(one, mesh.getBoundsCenter());
    mix(one, mesh.getBoundsRadius());
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resources.getMaterial(handle);
      mix(one, material.getDiffuseColor());
      mix(one, glm::vec3(material.getBaseColorFactor()));
      mix(one, material.getEmissionColor() * material.getEmissionStrength());
    }
    scene += one;
  });
  m_componentManager.forEachComponent<Terrain>([&](Entity id, Terrain &ground) {
    const Transform *transform = m_componentManager.tryGet<Transform>(id);
    if (!transform || has<Hidden>(id) || !ground.data)
      return;
    uint64_t one = kHashStart + 3;
    mix(one, transform->position);
    mix(one, ground.size);
    mix(one, ground.height);
    for (const TerrainLayer &layer : ground.layers)
      mix(one, layer.color);
    // All of its heights, once per change: the editor asks often whether a bake is old
    auto &[edit, heights] = m_terrainHashes[id];
    if (edit != ground.data->edit) {
      edit = ground.data->edit;
      heights = ground.data->contentHash();
    }
    mix(one, static_cast<float>(heights & 0xffffff));
    scene += one;
  });
  m_componentManager.forEachComponent<Light>([&](Entity id, Light &light) {
    if (light.mode == LightMode::Realtime)
      return;
    const Transform *transform = m_componentManager.tryGet<Transform>(id);
    uint64_t one = kHashStart + 1;
    mix(one, static_cast<float>(light.type));
    mix(one, static_cast<float>(light.mode));
    if (light.flicker != LightFlicker::None)
      mix(one, 1.0f);
    mix(one, lightWorldPosition(light, transform));
    mix(one, lightWorldDirection(light, transform));
    mix(one, light.color);
    mix(one, light.intensity);
    mix(one, glm::vec3(light.range, light.cutOff, light.outerCutOff));
    mix(one, light.castShadows ? 1.0f : 0.0f);
    scene += one;
  });
  if (const Skybox *sky = findSceneSky(m_componentManager, &m_entityManager)) {
    uint64_t one = kHashStart + 2;
    mix(one, sky->path);
    mix(one, sky->color);
    mix(one, glm::vec3(sky->intensity, sky->rotation, sky->environmentIntensity));
    scene += one;
  }
  return scene;
}

uint64_t Engine::lightVolumeHash(Entity entity) {
  const LightProbeVolume &volume = m_componentManager.get<LightProbeVolume>(entity);
  uint64_t hash = kHashStart;
  mix(hash, m_componentManager.get<Transform>(entity).position);
  mix(hash, volume.size);
  mix(hash, glm::vec3(volume.pointCounts()));
  const uint64_t scene = lightingSceneHash();
  return hashBytes(&scene, sizeof(scene), hash);
}

uint64_t Engine::lightmapHash(Entity entity) {
  const Lightmap &lightmap = m_componentManager.get<Lightmap>(entity);
  uint64_t hash = kHashStart;
  mix(hash, lightmap.texelsPerUnit);
  mix(hash, static_cast<float>(lightmap.bounces));
  const uint64_t scene = lightingSceneHash();
  return hashBytes(&scene, sizeof(scene), hash);
}

// Gathers what a bake starts from: the open scenes for the path tracer, and where each surface goes on the lightmaps
struct Engine::LightingBakeSetup {
  LightingBakeSetup(Engine &engine, LightingBake &bake)
      : engine(engine), bake(bake), resources(engine.m_systemManager.getSystem<ResourceSystem>()),
        gamma(engine.m_systemManager.getSystem<StateSystem>().isToggled(Toggle::GammaCorrect)) {}

  // In this order. Those that return a bool say why when there is nothing to bake
  bool findTargets();
  void addSky();
  void addModels();
  void addTerrains();
  bool placeOnPages();
  void addLights();
  void chooseShadowChannels();
  void chooseFlickerSlots();
  void finishMaps();
  std::unique_ptr<LightBaker> makeBaker() {
    return std::make_unique<LightBaker>(std::move(scene), settings, std::move(surfaces), std::move(grids));
  }

private:
  struct Shadowed { // a mixed light that wants a channel of the masks
    size_t light;
    float weight;
  };
  // The size of a surface's triangles, for how many texels it gets
  struct Extent {
    double area = 0.0, wanted = 0.0; // in the world; that, times how many units a unit of the lightmap covers
  };

  glm::vec3 toLinear(const glm::vec3 &color) const {
    return gamma ? glm::pow(glm::max(color, glm::vec3(0.0f)), glm::vec3(2.2f)) : color;
  }
  glm::vec3 averageOf(GLuint texture);
  uint32_t materialFor(uint32_t handle);
  float texelsPerUnit(size_t map) const {
    return std::clamp(engine.m_componentManager.get<Lightmap>(bake.maps[map].entity).texelsPerUnit, 0.05f, 256.0f);
  }
  void findCoarsest();
  void addModel(Entity entity, Model &model);
  Extent addTriangles(Entity entity, const Model &model, const Mesh &mesh, const MeshGeometry &geometry,
                      const glm::mat4 &toWorld, std::vector<glm::vec2> *uvs);
  void addSurface(LightBakeSurface surface, const Extent &extent, size_t map, const Model &model,
                  const Transform &transform, const std::string &path, const Mesh &mesh);

  Engine &engine;
  LightingBake &bake;
  ResourceSystem &resources;
  const bool gamma;

  LightBakeScene scene;
  LightBakeSettings settings;
  std::vector<LightBakeGrid> grids;
  std::vector<LightBakeSurface> surfaces;

  std::unordered_map<int, size_t> mapOf; // a scene's lightmap
  std::unordered_map<GLuint, glm::vec3> averages;
  std::unordered_map<uint32_t, uint32_t> materialOf;
  std::vector<Piece> pieces;
  std::unordered_map<uint32_t, MeshGeometry> geometries;
  std::vector<std::unordered_map<uint32_t, uint32_t>> meshesOf; // per map, by handle: in LightmapData::meshes
  // How coarse the lightmap is at worst on each mesh, in texels along a unit of its own: its coordinates are made for
  // that
  std::unordered_map<uint32_t, float> coarsest;
  bool anyStatic = false;
  std::vector<Shadowed> shadowed;
  std::vector<size_t> flickering; // in scene.lights
  std::vector<LightmapData::BakedLight> known;
  int channels = 0, flickerLayers = 0;
};

// The light probe volumes and the lightmaps to fill
bool Engine::LightingBakeSetup::findTargets() {
  engine.m_componentManager.forEachComponent<LightProbeVolume>([&](Entity entity, LightProbeVolume &volume) {
    const Transform *transform = engine.m_componentManager.tryGet<Transform>(entity);
    if (!transform || engine.has<Hidden>(entity))
      return;
    LightingBake::Volume job;
    job.entity = entity;
    job.data.counts = volume.pointCounts();
    const glm::vec3 half = glm::max(volume.size, glm::vec3(0.01f)) * 0.5f;
    job.data.lo = transform->position - half;
    job.data.hi = transform->position + half;
    job.data.hash = engine.lightVolumeHash(entity);
    grids.push_back({job.data.counts, job.data.lo, job.data.hi});
    bake.volumes.push_back(std::move(job));
  });
  engine.m_componentManager.forEachComponent<Lightmap>([&](Entity entity, Lightmap &lightmap) {
    if (engine.has<Hidden>(entity))
      return;
    if (!mapOf.emplace(engine.m_entityManager.sceneOf(entity), bake.maps.size()).second) {
      LOG_W("[Lighting] A scene has more than one Lightmap; entity %d's is not used", entity);
      return;
    }
    if (bake.maps.empty())
      settings = {lightmap.samples, lightmap.bounces};
    LightingBake::Map map;
    map.entity = entity;
    map.data.hash = engine.lightmapHash(entity);
    bake.maps.push_back(std::move(map));
  });
  if (bake.volumes.empty() && bake.maps.empty()) {
    LOG_W("[Lighting] Nothing to bake: the open scenes have no Lightmap and no Light Probe Volume");
    return false;
  }
  meshesOf.resize(bake.maps.size());
  return true;
}

void Engine::LightingBakeSetup::addSky() {
  engine.m_systemManager.getSystem<RenderSystem>().bakeSky(engine.m_componentManager, gamma, scene);
}

glm::vec3 Engine::LightingBakeSetup::averageOf(GLuint texture) {
  const auto [found, added] = averages.try_emplace(texture);
  if (added)
    found->second = averageColor(texture);
  return found->second;
}

// A material's place in the scene, added the first time
uint32_t Engine::LightingBakeSetup::materialFor(uint32_t handle) {
  const auto [found, added] = materialOf.try_emplace(handle, static_cast<uint32_t>(scene.materials.size()));
  if (!added)
    return found->second;
  const Material &material = resources.getMaterial(handle);
  LightBakeScene::Material out;
  out.albedo = toLinear(material.hasDiffuseTexture()
                            ? averageOf(material.getDiffuse()) * glm::vec3(material.getBaseColorFactor())
                            : material.getDiffuseColor());
  out.emission = toLinear(material.getEmissionColor()) * material.getEmissionStrength();
  if (out.emission != glm::vec3(0.0f) && material.getEmission())
    out.emission *= toLinear(averageOf(material.getEmission()));
  if (material.isUnlit()) {
    out.emission = out.albedo;
    out.albedo = glm::vec3(0.0f);
  }
  out.albedo *= 1.0f - material.getMetallic();
  out.doubleSided = material.isDoubleSided();
  scene.materials.push_back(out);
  return found->second;
}

void Engine::LightingBakeSetup::findCoarsest() {
  engine.m_componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = engine.m_componentManager.tryGet<Transform>(entity);
    const auto map = mapOf.find(engine.m_entityManager.sceneOf(entity));
    if (!transform || map == mapOf.end() || model.lightmapScale <= 0.0f || engine.has<Hidden>(entity) ||
        !engine.editing().isStaticModel(entity))
      return;
    const float scale = std::cbrt(std::abs(transform->scale.x * transform->scale.y * transform->scale.z));
    const float texels = texelsPerUnit(map->second) * std::min(model.lightmapScale, 64.0f) * scale;
    if (!(texels > 0.0f))
      return;
    const auto [found, added] = coarsest.try_emplace(model.meshHandle, texels);
    if (!added)
      found->second = std::min(found->second, texels);
  });
}

void Engine::LightingBakeSetup::addModels() {
  findCoarsest();
  engine.m_componentManager.forEachComponent<Model>([&](Entity entity, Model &model) { addModel(entity, model); });
}

void Engine::LightingBakeSetup::addModel(Entity entity, Model &model) {
  const Transform *transform = engine.m_componentManager.tryGet<Transform>(entity);
  if (!transform || engine.has<Hidden>(entity) || model.opacity < 0.99f || !engine.editing().isStaticModel(entity))
    return;
  Mesh &mesh = resources.getMesh(model.meshHandle);
  if (!mesh.isLoaded() || mesh.isSkinned())
    return;
  anyStatic = true;
  const auto map = mapOf.find(engine.m_entityManager.sceneOf(entity));
  const std::string path = EngineConfig::relativePath(resources.getMeshPath(model.meshHandle));
  bool mapped = map != mapOf.end() && model.lightmapScale > 0.0f && !path.empty();
  if (mapped && !mesh.lightmapUvs()) {
    const std::shared_ptr<const LightmapUvs> uvs = mesh.makeLightmapUvs(coarsest[model.meshHandle]);
    mapped = uvs && mesh.applyLightmapUvs(uvs);
    geometries.erase(model.meshHandle);
    if (!mapped)
      LOG_W("[Lighting] Cannot make lightmap coordinates for %s", path.c_str());
  }
  const auto [found, added] = geometries.try_emplace(model.meshHandle);
  if (added)
    found->second = mesh.readGeometry();
  const MeshGeometry &geometry = found->second;

  const glm::mat4 toWorld = TransformSystem::calculateModelMatrix(*transform);
  const glm::mat3 linear(toWorld);
  if (std::abs(glm::determinant(linear)) < 1e-12f)
    return; // flat: no normals, and nothing of it to see
  LightBakeSurface surface;
  surface.firstTriangle = scene.triangles.size();
  const Extent extent = addTriangles(entity, model, mesh, geometry, toWorld, mapped ? &surface.uvs : nullptr);
  surface.triangleCount = scene.triangles.size() - surface.firstTriangle;
  if (!mapped || surface.triangleCount == 0 || !(extent.area > 0.0))
    return;
  addSurface(std::move(surface), extent, map->second, model, *transform, path, mesh);
}

// Adds the triangles of a model's visible, opaque parts to the scene, and their lightmap coordinates to `uvs` when it
// has a lightmap
Engine::LightingBakeSetup::Extent Engine::LightingBakeSetup::addTriangles(Entity entity, const Model &model,
                                                                          const Mesh &mesh,
                                                                          const MeshGeometry &geometry,
                                                                          const glm::mat4 &toWorld,
                                                                          std::vector<glm::vec2> *uvs) {
  const glm::mat3 normals = glm::transpose(glm::inverse(glm::mat3(toWorld)));
  Extent extent;
  const auto &parts = mesh.getSubmeshes();
  for (size_t part = 0; part < parts.size(); ++part) {
    if (!model.isPartVisible(part) || model.materialHandles.empty())
      continue;
    const uint32_t handle = model.materialHandles[std::min(part, model.materialHandles.size() - 1)];
    if (resources.getMaterial(handle).getAlphaMode() == AlphaMode::Blend)
      continue; // see-through: light goes by
    const uint32_t material = materialFor(handle);
    for (uint32_t i = parts[part].indexStart; i + 2 < parts[part].indexStart + parts[part].indexCount; i += 3) {
      LightBakeScene::Triangle triangle;
      triangle.material = material;
      triangle.owner = entity;
      glm::vec2 uv[3];
      for (int corner = 0; corner < 3; ++corner) {
        const uint32_t index = geometry.indices[i + corner];
        const Vertex &vertex = geometry.vertices[index];
        triangle.position[corner] = glm::vec3(toWorld * glm::vec4(vertex.position, 1.0f));
        triangle.normal[corner] = glm::normalize(normals * vertex.normal);
        if (!std::isfinite(triangle.normal[corner].x))
          triangle.normal[corner] = glm::vec3(0.0f, 1.0f, 0.0f);
        if (uvs)
          uv[corner] = mesh.lightmapUvs()->uvs[index];
      }
      scene.triangles.push_back(triangle);
      if (!uvs)
        continue;
      const double size = 0.5 * glm::length(glm::cross(triangle.position[1] - triangle.position[0],
                                                       triangle.position[2] - triangle.position[0]));
      const double uvSize =
          0.5 * std::abs((uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (uv[2].x - uv[0].x) * (uv[1].y - uv[0].y));
      uvs->insert(uvs->end(), uv, uv + 3);
      if (uvSize > 1e-12) {
        extent.area += size;
        extent.wanted += size * std::sqrt(size / uvSize);
      }
    }
  }
  return extent;
}

// A model that gets a lightmap: how many texels it takes, for placeOnPages
void Engine::LightingBakeSetup::addSurface(LightBakeSurface surface, const Extent &extent, size_t map,
                                           const Model &model, const Transform &transform, const std::string &path,
                                           const Mesh &mesh) {
  const float across = std::clamp(static_cast<float>(extent.wanted / extent.area) * texelsPerUnit(map) *
                                      std::min(model.lightmapScale, 64.0f),
                                  static_cast<float>(kSmallestSurface), static_cast<float>(kLargestSurface - 2));
  glm::vec2 most(0.0f);
  for (glm::vec2 &uv : surface.uvs) {
    most = glm::max(most, uv);
    uv = uv * across + 1.0f; // a texel of margin all around
  }
  surface.width = std::clamp(static_cast<int>(std::ceil(most.x * across)) + 2, 1, kLargestSurface);
  surface.height = std::clamp(static_cast<int>(std::ceil(most.y * across)) + 2, 1, kLargestSurface);

  LightmapData &data = bake.maps[map].data;
  const auto [slot, fresh] = meshesOf[map].try_emplace(model.meshHandle, static_cast<uint32_t>(data.meshes.size()));
  if (fresh)
    data.meshes.push_back({path, mesh.lightmapUvs()});
  LightmapData::Surface entry;
  entry.mesh = slot->second;
  entry.place = transform;
  entry.scale = across; // and the rest, once it is on a page
  data.surfaces.push_back(entry);
  pieces.push_back({surfaces.size(), surface.width, surface.height});
  bake.rects.push_back({map, 0, 0, 0});
  surfaces.push_back(std::move(surface));
}

// The ground stops light and throws it back, but has no lightmap (it is lit by probes): some large triangles will do
void Engine::LightingBakeSetup::addTerrains() {
  engine.m_componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &ground) {
    const Transform *transform = engine.m_componentManager.tryGet<Transform>(entity);
    if (!transform || engine.has<Hidden>(entity) || !ground.data || !(ground.size > 0.0f))
      return;
    glm::vec3 color(0.0f);
    float paint = 0.0f;
    for (const glm::u8vec4 &weight : ground.data->weights)
      for (int layer = 0; layer < Terrain::kLayers; ++layer) {
        color += ground.layers[static_cast<size_t>(layer)].color * static_cast<float>(weight[layer] / 255.0);
        paint += weight[layer] / 255.0f;
      }
    LightBakeScene::Material material;
    material.albedo = toLinear(color / std::max(paint, 1.0f));
    const uint32_t which = static_cast<uint32_t>(scene.materials.size());
    scene.materials.push_back(material);
    const int quads = std::min(ground.data->samples - 1, 128);
    const auto corner = [&](int x, int z, LightBakeScene::Triangle &triangle, int at) {
      const float half = ground.size * 0.5f * (1.0f - 1e-5f);
      const glm::vec2 place = glm::vec2(transform->position.x, transform->position.z) +
                              (glm::vec2(x, z) / static_cast<float>(quads) * 2.0f - 1.0f) * half;
      triangle.position[at] = glm::vec3(
          place.x, terrain::heightAt(ground, transform->position, place.x, place.y).value_or(transform->position.y),
          place.y);
      triangle.normal[at] = terrain::normalAt(ground, transform->position, place.x, place.y);
    };
    for (int z = 0; z < quads; ++z)
      for (int x = 0; x < quads; ++x)
        for (int half = 0; half < 2; ++half) {
          LightBakeScene::Triangle triangle;
          triangle.material = which;
          triangle.owner = entity;
          corner(x, z, triangle, 0);
          corner(x + half, z + 1, triangle, 1);
          corner(x + 1, z + 1 - half, triangle, 2);
          scene.triangles.push_back(triangle);
        }
    anyStatic = true;
  });
}

// Where each surface goes on the pages of its lightmap
bool Engine::LightingBakeSetup::placeOnPages() {
  if (!anyStatic)
    LOG_W("[Lighting] No model is static, so the bake sees only the sky (Model section > Static)");

  for (size_t which = 0; which < bake.maps.size(); ++which) {
    LightmapData &data = bake.maps[which].data;
    std::vector<Piece *> own;
    int largest = 1;
    for (Piece &piece : pieces)
      if (bake.rects[piece.surface].map == which) {
        own.push_back(&piece);
        largest = std::max({largest, piece.width, piece.height});
      }
    if (own.empty()) {
      LOG_W("[Lighting] The lightmap of entity %d has nothing to show: its scene has no static model",
            bake.maps[which].entity);
      continue;
    }
    // The smallest page that takes everything, or several of 1024 or 2048
    for (int size : {64, 128, 256, 512, 1024, 2048}) {
      if (size < largest)
        continue;
      data.pageSize = size;
      data.pages = packPages(own, size);
      if (data.pages == 1 || (size == 1024 && data.pages <= 4))
        break;
    }
    if (data.pages > LightmapData::kMaxPages) {
      LOG_E("[Lighting] The scene needs a lightmap larger than %d pages of %d: lower its Texels per unit",
            LightmapData::kMaxPages, data.pageSize);
      return false;
    }
    size_t next = 0;
    std::vector<Piece *> inOrder;
    for (Piece &piece : pieces)
      if (bake.rects[piece.surface].map == which)
        inOrder.push_back(&piece);
    for (const Piece *piece : inOrder) {
      bake.rects[piece->surface] = {which, piece->page, piece->x, piece->y};
      LightmapData::Surface &entry = data.surfaces[next++];
      const float size = static_cast<float>(data.pageSize);
      entry.page = piece->page;
      entry.offset = glm::vec2(piece->x + 1, piece->y + 1) / size;
      entry.scale /= size;
    }
  }
  return true;
}

void Engine::LightingBakeSetup::addLights() {
  bool unbaked = false;
  const bool mapped =
      std::any_of(bake.maps.begin(), bake.maps.end(), [](const auto &map) { return map.data.pages > 0; });
  engine.m_componentManager.forEachComponent<Light>([&](Entity entity, Light &light) {
    if (light.mode == LightMode::Realtime ||
        (light.type == LightType::Directional && engine.m_entityManager.isAreaEntity(entity)))
      return;
    const Transform *transform = engine.m_componentManager.tryGet<Transform>(entity);
    LightBakeScene::Light out;
    out.type = static_cast<int>(light.type);
    out.position = lightWorldPosition(light, transform);
    out.direction = glm::normalize(lightWorldDirection(light, transform));
    out.color = toLinear(light.color) * std::max(light.intensity, 0.0f);
    out.range = light.range;
    out.cutOff = light.cutOff;
    out.outerCutOff = light.outerCutOff;
    out.baked = light.mode == LightMode::Baked && mapped;
    unbaked = unbaked || (light.mode == LightMode::Baked && !out.baked);
    out.owner = entity;
    if (const Parent *parent = engine.m_componentManager.tryGet<Parent>(entity); parent && !engine.has<Model>(entity))
      out.owner = parent->entity;
    if (!out.baked && mapped && (light.castShadows || light.type == LightType::Directional))
      shadowed.push_back(
          {scene.lights.size(), light.type == LightType::Directional ? 1e30f : light.intensity * light.range});
    LightmapData::BakedLight record;
    record.type = light.type;
    record.position = out.position;
    record.direction = out.direction;
    record.baked = out.baked;
    known.push_back(record);
    if (light.flicker != LightFlicker::None)
      flickering.push_back(scene.lights.size());
    scene.lights.push_back(out);
  });
  if (unbaked)
    LOG_W(
        "[Lighting] The open scenes have baked lights but no Lightmap (Add Entity > Effects): they stay real-time ones");
}

// Lights that reach the same places take different channels; one that finds all four taken has no baked shadows
void Engine::LightingBakeSetup::chooseShadowChannels() {
  std::stable_sort(shadowed.begin(), shadowed.end(),
                   [](const Shadowed &a, const Shadowed &b) { return a.weight > b.weight; });
  for (size_t i = 0; i < shadowed.size(); ++i) {
    LightBakeScene::Light &light = scene.lights[shadowed[i].light];
    bool taken[4] = {};
    for (size_t j = 0; j < i; ++j) {
      const LightBakeScene::Light &other = scene.lights[shadowed[j].light];
      if (other.channel >= 0 && (other.type == 0 || light.type == 0 ||
                                 glm::length(other.position - light.position) < other.range + light.range))
        taken[other.channel] = true;
    }
    for (int channel = 0; channel < 4 && light.channel < 0; ++channel)
      if (!taken[channel])
        light.channel = channel;
    known[shadowed[i].light].channel = light.channel;
    channels = std::max(channels, light.channel + 1);
  }
}

// The lights that flicker: the strongest choose first, each the slot where it is least in the way of the others
void Engine::LightingBakeSetup::chooseFlickerSlots() {
  std::stable_sort(flickering.begin(), flickering.end(), [&](size_t a, size_t b) {
    auto weight = [&](size_t i) {
      const LightBakeScene::Light &light = scene.lights[i];
      return light.type == 0 ? 1e30f : std::max(light.color.x, std::max(light.color.y, light.color.z)) * light.range;
    };
    return weight(a) > weight(b);
  });
  if (flickering.size() > static_cast<size_t>(LightBakeScene::kMaxFlickers)) {
    LOG_W("[Lighting] More than %d baked or mixed lights flicker: the light the others bounce stays steady",
          LightBakeScene::kMaxFlickers);
    flickering.resize(static_cast<size_t>(LightBakeScene::kMaxFlickers));
  }
  for (size_t i = 0; i < flickering.size(); ++i) {
    LightBakeScene::Light &light = scene.lights[flickering[i]];
    float inTheWay[4] = {};
    for (size_t j = 0; j < i; ++j) {
      const LightBakeScene::Light &other = scene.lights[flickering[j]];
      const float reach = std::max(other.range + light.range, 1e-3f);
      const float overlap = other.type == 0 || light.type == 0
                                ? 1.0f
                                : std::max(1.0f - glm::length(other.position - light.position) / reach, 0.0f);
      inTheWay[other.flickerSlot] += overlap * overlap;
    }
    light.flicker = known[flickering[i]].flicker = static_cast<int>(i);
    light.flickerSlot =
        static_cast<int>(std::min_element(std::begin(inTheWay), std::end(inTheWay)) - std::begin(inTheWay));
    flickerLayers = std::max(flickerLayers, light.flickerSlot + 1);
  }
}

void Engine::LightingBakeSetup::finishMaps() {
  for (LightingBake::Map &map : bake.maps) {
    map.data.lights = known;
    map.data.layersPerPage = (channels > 2 ? 3 : 2) + flickerLayers;
    map.data.flickerLayers = flickerLayers;
  }
  bake.lights.assign(known.begin(), known.end());
  bool moving = false;
  engine.m_componentManager.forEachComponent<Model>(
      [&](Entity entity, Model &) { moving = moving || !engine.editing().isStaticModel(entity); });
  if (bake.volumes.empty() && moving &&
      std::any_of(known.begin(), known.end(), [](const LightmapData::BakedLight &light) { return light.baked; }))
    LOG_W("[Lighting] There is no Light Probe Volume: what is not static gets nothing from the baked lights");
}

bool EngineEditing::startLightingBake() {
  if (m_engine.m_lightingBake)
    return true;
  if (isTesting()) {
    LOG_W("[Lighting] Not baking while the game is testing in the editor: stop it first");
    return false;
  }
  auto bake = std::make_shared<Engine::LightingBake>();
  bake->start = std::chrono::steady_clock::now();
  Engine::LightingBakeSetup setup(m_engine, *bake);
  if (!setup.findTargets())
    return false;
  TextureUploader::pump(static_cast<size_t>(-1)); // the textures whole, for their colors
  setup.addSky();
  setup.addModels();
  setup.addTerrains();
  if (!setup.placeOnPages())
    return false;
  setup.addLights();
  setup.chooseShadowChannels();
  setup.chooseFlickerSlots();
  setup.finishMaps();
  bake->baker = setup.makeBaker();
  m_engine.m_lightingBake = std::move(bake);
  return true;
}

int Engine::finishLightingBake() {
  const std::shared_ptr<LightingBake> bake = std::move(m_lightingBake);
  m_lightingBake.reset();
  bake->baker->wait();
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  const bool undoable = m_editing.m_playMode == EngineEditing::PlayMode::Editing && !m_editing.hasOpenCheckpoint();
  if (undoable)
    m_editing.beginCheckpoint();
  int written = 0, points = 0, texels = 0;
  auto keep = [&](std::string &bakedPath, const std::string &path) {
    ++written;
    if (bakedPath != path) {
      bakedPath = path;
      m_editing.contentsChanged();
    }
  };
  // The lightmaps first: the volumes hold the light of the lights they take off the frame, so without them it would
  // count twice
  bool failed = false;
  for (size_t which = 0; which < bake->maps.size(); ++which) {
    LightingBake::Map &map = bake->maps[which];
    LightmapData &data = map.data;
    if (data.pages == 0) { // nothing to show: an older bake's would stand for lights this one left out
      std::string &bakedPath = m_componentManager.get<Lightmap>(map.entity).bakedPath;
      m_editing.m_dirtyValid = m_editing.m_dirtyValid && bakedPath.empty();
      bakedPath.clear();
      continue;
    }
    data.texels.assign(data.layerTexels() * data.pages * data.layersPerPage, 0);
    auto half = [](float value) { return glm::packHalf1x16(glm::clamp(value, -65000.0f, 65000.0f)); };
    for (size_t i = 0; i < bake->rects.size(); ++i) {
      const LightingBake::Rect &rect = bake->rects[i];
      if (rect.map != which)
        continue;
      const std::vector<LightBakeTexel> &found = bake->baker->texels(i);
      const int width = bake->baker->width(i);
      texels += static_cast<int>(found.size());
      for (size_t t = 0; t < found.size(); ++t) {
        const int x = rect.x + static_cast<int>(t) % width, y = rect.y + static_cast<int>(t) / width;
        const size_t at = (static_cast<size_t>(y) * data.pageSize + x) * 4;
        uint16_t *layer = &data.texels[data.layerTexels() * rect.page * data.layersPerPage + at];
        const LightBakeTexel &texel = found[t];
        for (int k = 0; k < 3; ++k) {
          layer[k] = half(texel.light[k]);
          layer[data.layerTexels() + k] = half(texel.direction[k]);
        }
        layer[3] = half(texel.mask[0]);
        layer[data.layerTexels() + 3] = half(texel.mask[1]);
        for (int slot = 0; slot < data.flickerLayers; ++slot) {
          const LightBakeFlickers &flickers = bake->baker->flickers(i)[t];
          uint16_t *own = layer + data.layerTexels() * (data.layersPerPage - data.flickerLayers + slot);
          for (int k = 0; k < 3; ++k)
            own[k] = half(flickers.light[slot][k]);
          own[3] = half(flickers.which[slot]);
        }
        if (data.layersPerPage - data.flickerLayers > 2) {
          layer[data.layerTexels() * 2] = half(texel.mask[2]);
          layer[data.layerTexels() * 2 + 1] = half(texel.mask[3]);
        }
      }
    }
    Lightmap &component = m_componentManager.get<Lightmap>(map.entity);
    const std::string path = lightingFile(map.entity, component.bakedPath, ".lightmap");
    if (!writeLightmapFile(EngineConfig::resolveAsset(path), data)) {
      LOG_E("[Lighting] Cannot write %s", EngineConfig::resolveAsset(path).c_str());
      failed = true;
      continue;
    }
    LOG_I("[Lighting] %s: %d page(s) of %d x %d, %.1f MB", path.c_str(), data.pages, data.pageSize, data.pageSize,
          static_cast<double>(data.texels.size() * sizeof(uint16_t)) / (1024.0 * 1024.0));
    keep(component.bakedPath, path);
    renderSystem.lightmaps().setData(map.entity, std::move(data), component.bakedPath);
  }
  for (size_t i = 0; i < bake->volumes.size() && !failed; ++i) {
    LightingBake::Volume &volume = bake->volumes[i];
    LightProbeVolume &component = m_componentManager.get<LightProbeVolume>(volume.entity);
    volume.data.points = bake->baker->points(i);
    for (const LightBakeGridFlicker &flicker : bake->baker->gridFlickers(i))
      volume.data.flickers.push_back({bake->lights[flicker.light], flicker.color, flicker.values});
    points += static_cast<int>(volume.data.points.size());
    const std::string path = lightingFile(volume.entity, component.bakedPath, ".lightprobes");
    if (!writeLightProbeFile(EngineConfig::resolveAsset(path), volume.data)) {
      LOG_E("[Lighting] Cannot write %s", EngineConfig::resolveAsset(path).c_str());
      continue;
    }
    keep(component.bakedPath, path);
    renderSystem.lightProbes().setData(volume.entity, std::move(volume.data), component.bakedPath);
  }
  renderSystem.lightProbes().update(m_componentManager);
  renderSystem.lightmaps().update(m_componentManager, m_systemManager.getSystem<ResourceSystem>());
  if (undoable)
    m_editing.endCheckpoint();
  LOG_I("[Lighting] Baked %d texels and %d light probes in %.1f s", texels, points,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - bake->start).count());
  return written;
}

int Engine::bakeLighting() {
  m_editing.cancelLightingBake();
  return m_editing.startLightingBake() ? finishLightingBake() : 0;
}

void EngineEditing::cancelLightingBake() { m_engine.m_lightingBake.reset(); }

float EngineEditing::lightingBakeProgress() const {
  return m_engine.m_lightingBake ? m_engine.m_lightingBake->baker->progress() : -1.0f;
}

void Engine::updateLightingBake() {
  if (!m_lightingBake)
    return;
  bool gone = m_editing.isTesting();
  for (const LightingBake::Volume &volume : m_lightingBake->volumes)
    gone = gone || !m_entityManager.isAlive(volume.entity) || !has<LightProbeVolume>(volume.entity);
  for (const LightingBake::Map &map : m_lightingBake->maps)
    gone = gone || !m_entityManager.isAlive(map.entity) || !has<Lightmap>(map.entity);
  if (gone) {
    LOG_W("[Lighting] The bake was stopped: %s",
          m_editing.isTesting() ? "the game started" : "what it was for is gone");
    m_editing.cancelLightingBake();
  } else if (m_lightingBake->baker->done()) {
    finishLightingBake();
  }
}

int Engine::clearLighting() {
  if (m_editing.isTesting()) {
    LOG_W("[Lighting] Not while the game is testing in the editor: stop it first");
    return 0;
  }
  m_editing.cancelLightingBake();
  const bool undoable = m_editing.m_playMode == EngineEditing::PlayMode::Editing && !m_editing.hasOpenCheckpoint();
  if (undoable)
    m_editing.beginCheckpoint();
  int cleared = 0;
  auto clear = [&](std::string &bakedPath) {
    if (bakedPath.empty())
      return;
    bakedPath.clear(); // the file stays, for undo
    m_editing.contentsChanged();
    ++cleared;
  };
  m_componentManager.forEachComponent<LightProbeVolume>(
      [&](Entity, LightProbeVolume &volume) { clear(volume.bakedPath); });
  m_componentManager.forEachComponent<Lightmap>([&](Entity, Lightmap &lightmap) { clear(lightmap.bakedPath); });
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  renderSystem.lightProbes().update(m_componentManager);
  renderSystem.lightmaps().update(m_componentManager, m_systemManager.getSystem<ResourceSystem>());
  if (undoable)
    m_editing.endCheckpoint();
  return cleared;
}

bool Engine::isLightingStale(Entity entity) {
  if (!m_entityManager.isAlive(entity))
    return false;
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  if (has<LightProbeVolume>(entity) && has<Transform>(entity)) {
    renderSystem.lightProbes().update(m_componentManager);
    const LightProbeData *data = renderSystem.lightProbes().data(entity);
    if (data && data->hash != lightVolumeHash(entity))
      return true;
  }
  if (has<Lightmap>(entity)) {
    const LightmapData *data = renderSystem.lightmaps().data(entity);
    if (data && data->hash != lightmapHash(entity))
      return true;
  }
  return false;
}

bool EngineEditing::isStaticModel(Entity entity) {
  const Model *model = m_engine.m_componentManager.tryGet<Model>(entity);
  if (!model || model->staticMode != StaticMode::Auto)
    return model && model->staticMode == StaticMode::Yes;
  if (m_engine.m_entityManager.isRuntime(entity))
    return false;
  // Anything that can move it, on it or on what it hangs from
  for (int depth = 0; entity != -1 && depth < 1000; ++depth) {
    const RigidBody *body = m_engine.m_componentManager.tryGet<RigidBody>(entity);
    if ((body && body->type != BodyType::Static) || m_engine.m_componentManager.has<Animator>(entity) ||
        m_engine.m_componentManager.has<AnimationStateMachine>(entity) ||
        m_engine.m_componentManager.has<CharacterController>(entity) ||
        m_engine.m_componentManager.has<Script>(entity) || m_engine.m_componentManager.has<Joint>(entity) ||
        m_engine.m_componentManager.has<NavAgent>(entity))
      return false;
    const Parent *parent = m_engine.m_componentManager.tryGet<Parent>(entity);
    entity = parent ? parent->entity : Entity(-1);
  }
  return true;
}

int EngineEditing::setAllLightModes(LightMode mode) {
  std::vector<Entity> others;
  m_engine.m_componentManager.forEachComponent<Light>([&](Entity entity, Light &light) {
    if (light.mode != mode)
      others.push_back(entity);
  });
  if (others.empty())
    return 0;
  const bool undoable = m_playMode == EngineEditing::PlayMode::Editing && !hasOpenCheckpoint();
  if (undoable)
    beginCheckpoint();
  for (Entity entity : others)
    m_engine.m_componentManager.get<Light>(entity).mode = mode;
  m_dirtyValid = false;
  if (undoable)
    endCheckpoint();
  return static_cast<int>(others.size());
}
