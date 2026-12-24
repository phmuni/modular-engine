#include "rendering/terrainRenderer.h"
#include "components/hidden.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/renderer.h"
#include "rendering/resources/textureProcessing.h"
#include <algorithm>
#include <cmath>
#include <stb_image/stb_image.h>

namespace {
// How many sample spacings away the second level of detail begins to be all there is: a spacing is about a hundredth of
// the view there
constexpr float kFullDetail = 80.0f;

int levelsOfSize(int size) { return static_cast<int>(std::log2(std::max(size, 1))) + 1; }

gpu::OwnedTexture makeData(const char *name, gpu::Format format, int samples) {
  gpu::TextureDesc desc;
  desc.name = name;
  desc.format = format;
  desc.width = desc.height = samples;
  desc.levels = levelsOfSize(samples);
  desc.sampling.wrap = gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}

// A box against the planes of what is seen
bool boxVisible(const glm::vec4 *planes, int count, const glm::vec3 &low, const glm::vec3 &high) {
  for (int i = 0; i < count; ++i) {
    const glm::vec3 normal(planes[i]);
    const glm::vec3 corner(normal.x > 0 ? high.x : low.x, normal.y > 0 ? high.y : low.y, normal.z > 0 ? high.z : low.z);
    if (glm::dot(normal, corner) + planes[i].w < 0.0f)
      return false;
  }
  return true;
}

int levelsOf(int samples, int grid) {
  int levels = 1;
  while ((grid << (levels - 1)) < samples - 1)
    ++levels;
  return levels;
}
} // namespace

void TerrainRenderer::uploadData(Ground &ground, const Terrain &terrain) {
  const TerrainData &data = *terrain.data;
  const bool partly = ground.samples == data.samples && ground.edit == data.previousEdit && data.previousEdit != 0;
  if (!partly) {
    ground.samples = data.samples;
    ground.heights = makeData("terrain heights", gpu::Format::R16, data.samples);
    ground.weights = makeData("terrain weights", gpu::Format::RGBA8, data.samples);
  }
  const glm::ivec4 area = partly ? data.changed : glm::ivec4(0, 0, data.samples - 1, data.samples - 1);
  const int rows = area.w - area.y + 1;
  const size_t first = data.at(0, area.y), count = static_cast<size_t>(rows) * data.samples;
  gpu::upload(ground.heights, &data.heights[first], count * sizeof(data.heights[0]), 0, 0, area.y, rows);
  gpu::generateMipmaps(ground.heights);
  gpu::upload(ground.weights, &data.weights[first], count * sizeof(data.weights[0]), 0, 0, area.y, rows);
  gpu::generateMipmaps(ground.weights);
  ground.edit = data.edit;

  // How low and how high each square goes
  const int levels = levelsOf(data.samples, kGrid);
  if (!partly)
    ground.bounds.assign(static_cast<size_t>(levels), {});
  for (int level = 0; level < levels; ++level) {
    auto &squares = ground.bounds[static_cast<size_t>(level)];
    const int side = (data.samples - 1) / (kGrid << level), span = kGrid << level;
    squares.resize(static_cast<size_t>(side) * side);
    // A sample on an edge belongs to the squares on both sides of it
    const int x0 = std::max((area.x - 1) / span, 0), x1 = std::min(area.z / span, side - 1);
    const int z0 = std::max((area.y - 1) / span, 0), z1 = std::min(area.w / span, side - 1);
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        glm::u16vec2 range(65535, 0);
        if (level == 0) {
          for (int sz = z * span; sz <= (z + 1) * span; ++sz)
            for (int sx = x * span; sx <= (x + 1) * span; ++sx) {
              const uint16_t value = data.heights[data.at(sx, sz)];
              range = glm::u16vec2(std::min(range.x, value), std::max(range.y, value));
            }
        } else {
          for (int child = 0; child < 4; ++child) {
            const glm::u16vec2 &of =
                ground.bounds[static_cast<size_t>(level) - 1]
                             [static_cast<size_t>(z * 2 + (child >> 1)) * side * 2 + x * 2 + (child & 1)];
            range = glm::u16vec2(std::min(range.x, of.x), std::max(range.y, of.y));
          }
        }
        squares[static_cast<size_t>(z) * side + x] = range;
      }
  }
}

// The layers' images, one per layer of a texture array, all made kLayerSize across
void TerrainRenderer::uploadLayers(Ground &ground, const Terrain &terrain) {
  std::string key;
  for (const TerrainLayer &layer : terrain.layers)
    key += layer.texture + "|" + layer.normalMap + "|";
  if (ground.colors && key == ground.layerKey)
    return;
  ground.layerKey = key;
  for (gpu::OwnedTexture *texture : {&ground.colors, &ground.normals}) {
    const bool normals = texture == &ground.normals;
    const auto pathOf = [&](const TerrainLayer &layer) { return normals ? layer.normalMap : layer.texture; };
    const bool any = std::any_of(terrain.layers.begin(), terrain.layers.end(),
                                 [&](const TerrainLayer &layer) { return !pathOf(layer).empty(); });
    gpu::TextureDesc desc;
    desc.name = normals ? "terrain normals" : "terrain colors";
    desc.kind = gpu::TextureKind::Array;
    desc.width = desc.height = any ? kLayerSize : 1;
    desc.layers = Terrain::kLayers;
    desc.levels = levelsOfSize(desc.width);
    desc.target = true;
    *texture = gpu::createTexture(desc);
    for (int i = 0; i < Terrain::kLayers; ++i) {
      gpu::Target target{*texture, i};
      target.clear = normals ? glm::vec4(0.5f, 0.5f, 1.0f, 1.0f) : glm::vec4(1.0f); // without an image: flat, or white
      gpu::beginPass({{target}, {}, desc.name});
      gpu::endPass();
      const std::string path = pathOf(terrain.layers[static_cast<size_t>(i)]);
      if (path.empty())
        continue;
      gpu::TextureDesc image;
      image.name = "terrain layer";
      int channels = 0;
      stbi_set_flip_vertically_on_load_thread(1);
      stbi_uc *pixels = stbi_load(EngineConfig::resolveAsset(path).c_str(), &image.width, &image.height, &channels, 4);
      if (!pixels) {
        LOG_W("[Terrain] Cannot read the texture %s: %s", path.c_str(), stbi_failure_reason());
        continue;
      }
      // Halved to less than twice the size, and the GPU does the rest
      const std::vector<uint8_t> smaller =
          TextureProcessing::shrunkToFit(pixels, image.width, image.height, 4, 2 * kLayerSize - 1);
      const gpu::OwnedTexture source = gpu::createTexture(image);
      gpu::upload(source, smaller.empty() ? pixels : smaller.data(),
                  static_cast<size_t>(image.width) * image.height * 4);
      stbi_image_free(pixels);
      gpu::copy(source, *texture, gpu::Filter::Linear, i);
    }
    gpu::generateMipmaps(*texture);
  }
}

void TerrainRenderer::update(ComponentManager &componentManager) {
  for (auto &[entity, ground] : m_terrains)
    ground.seen = false;
  componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &terrain) {
    if (!terrain.data || !componentManager.has<Transform>(entity))
      return;
    Ground &ground = m_terrains[entity];
    ground.seen = true;
    if (ground.edit != terrain.data->edit)
      uploadData(ground, terrain);
    uploadLayers(ground, terrain);
  });
  for (auto it = m_terrains.begin(); it != m_terrains.end();)
    it = it->second.seen ? std::next(it) : m_terrains.erase(it);
  if (m_terrains.empty() || m_indices)
    return;
  std::vector<uint16_t> indices, edges;
  for (int z = 0; z < kGrid; ++z)
    for (int x = 0; x < kGrid; ++x) {
      const uint16_t a = static_cast<uint16_t>(z * (kGrid + 1) + x), b = a + 1, c = a + kGrid + 1, d = c + 1;
      for (uint16_t index : {a, c, d, a, d, b}) // halved as the physics' height field halves it
        indices.push_back(index);
      edges.insert(edges.end(), {a, c, c, d, d, a, d, b, b, a});
    }
  m_indices = gpu::createBuffer(indices.size() * sizeof(uint16_t), indices.data(), "terrain grid");
  m_edges = gpu::createBuffer(edges.size() * sizeof(uint16_t), edges.data(), "terrain edges");
}

void TerrainRenderer::draw(Renderer &renderer, ComponentManager &componentManager, const View &view,
                           shaders::Draw draw) {
  m_squares = 0;
  gpu::bindIndices(view.edges ? m_edges : m_indices, false);
  std::vector<glm::vec3> squares; // its corner's samples, and how many are between its own corners
  for (const auto &each : m_terrains) {
    const Entity entity = each.first;
    const Ground &ground = each.second;
    const Terrain *terrain = componentManager.tryGet<Terrain>(entity);
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!terrain || !transform || !terrain->data || !ground.heights || ground.bounds.empty() ||
        !(terrain->size > 0.0f) || componentManager.has<Hidden>(entity))
      continue;
    const glm::vec3 corner = transform->position - glm::vec3(terrain->size * 0.5f, 0.0f, terrain->size * 0.5f);
    const float spacing = terrain->size / static_cast<float>(ground.samples - 1);
    const auto worldHeight = [&](uint16_t value) {
      return corner.y + (static_cast<float>(value) - TerrainData::kFlat) / 65535.0f * terrain->height;
    };
    // Distances are across the ground, plus how far the eye is above or below all of it: what the vertex shader uses
    const glm::u16vec2 &whole = ground.bounds.back().front();
    const float away = view.eye.y - glm::clamp(view.eye.y, worldHeight(whole.x), worldHeight(whole.y));
    const float reach = std::max(kFullDetail * spacing * view.detail, 1e-3f);
    const int last = static_cast<int>(ground.bounds.size()) - 1;
    const auto levelAt = [&](float distance) {
      return std::clamp(std::log2(std::max(distance, 1e-3f) / (reach * 0.5f)), 0.0f, static_cast<float>(last));
    };

    squares.clear();
    const auto visit = [&](auto &&self, int level, int x, int z) -> void {
      const int span = kGrid << level, side = (ground.samples - 1) / span;
      const glm::u16vec2 &range = ground.bounds[static_cast<size_t>(level)][static_cast<size_t>(z) * side + x];
      const glm::vec3 low(corner.x + x * span * spacing, worldHeight(range.x), corner.z + z * span * spacing);
      const glm::vec3 high(low.x + span * spacing, worldHeight(range.y), low.z + span * spacing);
      if (!boxVisible(view.planes, view.planeCount, low, high))
        return;
      const glm::vec2 eye(view.eye.x, view.eye.z);
      const glm::vec2 gap = eye - glm::clamp(eye, glm::vec2(low.x, low.z), glm::vec2(high.x, high.z));
      if (level == 0 || levelAt(glm::length(glm::vec3(gap.x, away, gap.y))) >= static_cast<float>(level)) {
        squares.emplace_back(x * span, z * span, 1 << level);
        return;
      }
      for (int child = 0; child < 4; ++child)
        self(self, level - 1, x * 2 + (child & 1), z * 2 + (child >> 1));
    };
    visit(visit, last, 0, 0);
    if (squares.empty())
      continue;

    shaders::TerrainData data;
    data.squares = gpu::allocate(squares.data(), squares.size()).address;
    data.corner = corner;
    data.spacing = spacing;
    data.eye = glm::vec2(view.eye.x, view.eye.z);
    data.away = away;
    data.reach = reach * 0.5f;
    data.height = terrain->height;
    data.samples = static_cast<float>(ground.samples);
    data.lastLevel = static_cast<float>(last);
    data.heights = ground.heights;
    data.weights = ground.weights;
    data.colors = ground.colors;
    data.normals = ground.normals;
    for (int i = 0; i < Terrain::kLayers; ++i) {
      const TerrainLayer &layer = terrain->layers[static_cast<size_t>(i)];
      data.layers[i] = glm::vec4(layer.color, layer.roughness);
      data.tiles[i] = 1.0f / std::max(layer.tile, 0.01f);
    }
    draw.extra = gpu::allocateValue(data);
    gpu::push(draw);
    gpu::drawIndexed(kGrid * kGrid * (view.edges ? 10 : 6), static_cast<uint32_t>(squares.size()));
    renderer.countDraw(static_cast<int>(squares.size()), kGrid * kGrid * 2 * static_cast<int>(squares.size()));
    m_squares += static_cast<int>(squares.size());
  }
}

uint64_t TerrainRenderer::shadowHash(ComponentManager &componentManager, const glm::vec3 &center, float radius) const {
  uint64_t hash = 0;
  for (const auto &[entity, ground] : m_terrains) {
    const Terrain *terrain = componentManager.tryGet<Terrain>(entity);
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!terrain || !transform || componentManager.has<Hidden>(entity))
      continue;
    const glm::vec3 half(terrain->size * 0.5f, terrain->height * 0.5f, terrain->size * 0.5f);
    const glm::vec3 gap = center - glm::clamp(center, transform->position - half, transform->position + half);
    if (glm::dot(gap, gap) > radius * radius)
      continue;
    for (float value : {transform->position.x, transform->position.y, transform->position.z, terrain->size,
                        terrain->height, static_cast<float>(ground.edit % 1000003u)})
      hash = hash * 1099511628211ull + static_cast<uint64_t>(static_cast<int64_t>(value * 1000.0f)) + 1;
  }
  return hash;
}

void TerrainRenderer::shutdown() {
  m_terrains.clear();
  m_indices.reset();
  m_edges.reset();
}
