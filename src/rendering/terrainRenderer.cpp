#include "rendering/terrainRenderer.h"
#include "components/hidden.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/renderer.h"
#include "rendering/resources/shader.h"
#include <algorithm>
#include <cmath>
#include <stb_image/stb_image.h>

namespace {
// How many sample spacings away the second level of detail begins to be all there is: a spacing is about a hundredth of
// the view there
constexpr float kFullDetail = 80.0f;

GLuint makeTexture(GLenum target, GLint wrap) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(target, texture);
  glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap);
  glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap);
  return texture;
}

// A box against the frustum's planes
bool boxVisible(const glm::vec4 *planes, const glm::vec3 &low, const glm::vec3 &high) {
  for (int i = 0; planes && i < 6; ++i) {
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

void TerrainRenderer::release(Ground &ground) {
  for (GLuint *texture : {&ground.heights, &ground.weights, &ground.colors, &ground.normals}) {
    if (*texture)
      glDeleteTextures(1, texture);
    *texture = 0;
  }
}

void TerrainRenderer::makeGrid() {
  if (m_vao)
    return;
  std::vector<glm::vec3> vertices;
  std::vector<uint16_t> indices;
  for (int z = 0; z <= kGrid; ++z)
    for (int x = 0; x <= kGrid; ++x)
      vertices.emplace_back(x, 0, z);
  for (int z = 0; z < kGrid; ++z)
    for (int x = 0; x < kGrid; ++x) {
      const uint16_t a = static_cast<uint16_t>(z * (kGrid + 1) + x), b = a + 1, c = a + kGrid + 1, d = c + 1;
      for (uint16_t index : {a, c, d, a, d, b}) // halved as the physics' height field halves it
        indices.push_back(index);
    }
  glGenVertexArrays(1, &m_vao);
  glBindVertexArray(m_vao);
  glGenBuffers(1, &m_vertices);
  glBindBuffer(GL_ARRAY_BUFFER, m_vertices);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(glm::vec3)), vertices.data(),
               GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
  glGenBuffers(1, &m_indices);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indices);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * 2), indices.data(), GL_STATIC_DRAW);
  glBindVertexArray(0);
}

void TerrainRenderer::uploadData(Ground &ground, const Terrain &terrain) {
  const TerrainData &data = *terrain.data;
  const bool partly = ground.samples == data.samples && ground.edit == data.previousEdit && data.previousEdit != 0;
  if (!partly) {
    for (GLuint *texture : {&ground.heights, &ground.weights})
      if (*texture)
        glDeleteTextures(1, texture);
    ground.samples = data.samples;
    ground.heights = makeTexture(GL_TEXTURE_2D, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R16, data.samples, data.samples, 0, GL_RED, GL_UNSIGNED_SHORT, nullptr);
    ground.weights = makeTexture(GL_TEXTURE_2D, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, data.samples, data.samples, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  }
  const glm::ivec4 area = partly ? data.changed : glm::ivec4(0, 0, data.samples - 1, data.samples - 1);
  const int width = area.z - area.x + 1, height = area.w - area.y + 1;
  GLint alignment = 4;
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, data.samples);
  glBindTexture(GL_TEXTURE_2D, ground.heights);
  glTexSubImage2D(GL_TEXTURE_2D, 0, area.x, area.y, width, height, GL_RED, GL_UNSIGNED_SHORT,
                  &data.heights[data.at(area.x, area.y)]);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindTexture(GL_TEXTURE_2D, ground.weights);
  glTexSubImage2D(GL_TEXTURE_2D, 0, area.x, area.y, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
                  &data.weights[data.at(area.x, area.y)]);
  glGenerateMipmap(GL_TEXTURE_2D);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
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
  for (GLuint *texture : {&ground.colors, &ground.normals}) {
    if (*texture)
      glDeleteTextures(1, texture);
    const bool normals = texture == &ground.normals;
    bool any = false;
    for (const TerrainLayer &layer : terrain.layers)
      any = any || !(normals ? layer.normalMap : layer.texture).empty();
    const int size = any ? kLayerSize : 1;
    int last = 0;
    while ((size >> last) > 1)
      ++last;
    *texture = makeTexture(GL_TEXTURE_2D_ARRAY, GL_REPEAT);
    for (int level = 0; level <= last; ++level)
      glTexImage3D(GL_TEXTURE_2D_ARRAY, level, GL_RGBA8, size >> level, size >> level, Terrain::kLayers, 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, last);

    GLint previousDraw = 0, previousRead = 0;
    GLfloat clear[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    GLuint framebuffers[2];
    glGenFramebuffers(2, framebuffers);
    for (int i = 0; i < Terrain::kLayers; ++i) {
      const TerrainLayer &layer = terrain.layers[static_cast<size_t>(i)];
      const std::string &path = normals ? layer.normalMap : layer.texture;
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffers[0]);
      glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, *texture, 0, i);
      // None: white, or flat
      glClearColor(normals ? 0.5f : 1.0f, normals ? 0.5f : 1.0f, 1.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      if (path.empty())
        continue;
      int width = 0, height = 0, channels = 0;
      stbi_set_flip_vertically_on_load_thread(1);
      stbi_uc *pixels = stbi_load(EngineConfig::resolveAsset(path).c_str(), &width, &height, &channels, 4);
      if (!pixels) {
        LOG_W("[Terrain] Cannot read the texture %s: %s", path.c_str(), stbi_failure_reason());
        continue;
      }
      // Made the size of the array by the GPU, from the mip level next above it
      GLuint image = makeTexture(GL_TEXTURE_2D, GL_REPEAT);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
      glGenerateMipmap(GL_TEXTURE_2D);
      stbi_image_free(pixels);
      int from = 0;
      while (std::min(width, height) >> (from + 1) >= size)
        ++from;
      glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffers[1]);
      glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, from);
      glBlitFramebuffer(0, 0, std::max(width >> from, 1), std::max(height >> from, 1), 0, 0, size, size,
                        GL_COLOR_BUFFER_BIT, GL_LINEAR);
      glDeleteTextures(1, &image);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDraw));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
    glDeleteFramebuffers(2, framebuffers);
    glClearColor(clear[0], clear[1], clear[2], clear[3]);
    if (scissor)
      glEnable(GL_SCISSOR_TEST);
    glBindTexture(GL_TEXTURE_2D_ARRAY, *texture);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
  }
}

void TerrainRenderer::update(ComponentManager &componentManager) {
  for (auto &[entity, ground] : m_terrains)
    ground.seen = false;
  GLint active = 0;
  bool saved = false;
  componentManager.forEachComponent<Terrain>([&](Entity entity, Terrain &terrain) {
    if (!terrain.data || !componentManager.has<Transform>(entity))
      return;
    if (!saved) {
      glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
      glActiveTexture(GL_TEXTURE0);
      saved = true;
    }
    makeGrid();
    Ground &ground = m_terrains[entity];
    ground.seen = true;
    if (ground.edit != terrain.data->edit)
      uploadData(ground, terrain);
    uploadLayers(ground, terrain);
  });
  if (saved)
    glActiveTexture(static_cast<GLenum>(active));
  for (auto it = m_terrains.begin(); it != m_terrains.end();) {
    if (it->second.seen) {
      ++it;
      continue;
    }
    release(it->second);
    it = m_terrains.erase(it);
  }
}

void TerrainRenderer::draw(Shader &shader, Renderer &renderer, ComponentManager &componentManager, const View &view,
                           bool depthOnly) {
  m_squares = 0;
  std::vector<InstanceData> squares;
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
      if (!boxVisible(view.frustum, low, high))
        return;
      const glm::vec2 eye(view.eye.x, view.eye.z);
      const glm::vec2 gap = eye - glm::clamp(eye, glm::vec2(low.x, low.z), glm::vec2(high.x, high.z));
      if (level == 0 || levelAt(glm::length(glm::vec3(gap.x, away, gap.y))) >= static_cast<float>(level)) {
        InstanceData square;
        square.model = glm::mat4(0.0f);
        square.model[0] = glm::vec4(x * span, z * span, 1 << level, 0.0f);
        squares.push_back(square);
        return;
      }
      for (int child = 0; child < 4; ++child)
        self(self, level - 1, x * 2 + (child & 1), z * 2 + (child >> 1));
    };
    visit(visit, last, 0, 0);
    if (squares.empty())
      continue;

    shader.setVec4("terrainPlace", glm::vec4(corner, spacing));
    shader.setVec4("terrainEye", glm::vec4(view.eye.x, away, view.eye.z, reach * 0.5f));
    shader.setVec3("terrainShape",
                   glm::vec3(terrain->height, static_cast<float>(ground.samples), static_cast<float>(last)));
    shader.setTex("terrainHeights", ground.heights, 0);
    if (!depthOnly) {
      glm::vec4 colors[Terrain::kLayers];
      glm::vec4 tiles;
      for (int i = 0; i < Terrain::kLayers; ++i) {
        const TerrainLayer &layer = terrain->layers[static_cast<size_t>(i)];
        colors[i] = glm::vec4(layer.color, layer.roughness);
        tiles[i] = 1.0f / std::max(layer.tile, 0.01f);
      }
      shader.setVec4Array("terrainLayers[0]", colors, Terrain::kLayers);
      shader.setVec4("terrainTiles", tiles);
      shader.setTex("terrainWeights", ground.weights, 1);
      shader.setTex("terrainColors", ground.colors, 2, GL_TEXTURE_2D_ARRAY);
      shader.setTex("terrainNormals", ground.normals, 3, GL_TEXTURE_2D_ARRAY);
    }
    renderer.uploadInstances(squares.data(), static_cast<int>(squares.size()));
    renderer.drawElementsInstanced(m_vao, kGrid * kGrid * 6, static_cast<int>(squares.size()));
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
  for (auto &[entity, ground] : m_terrains)
    release(ground);
  m_terrains.clear();
  if (m_vao)
    glDeleteVertexArrays(1, &m_vao);
  for (GLuint *buffer : {&m_vertices, &m_indices}) {
    if (*buffer)
      glDeleteBuffers(1, buffer);
    *buffer = 0;
  }
  m_vao = 0;
}
