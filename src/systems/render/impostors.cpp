#include "systems/render/impostors.h"
#include "components/model.h"
#include "foundation/logger.h"
#include "rendering/renderer.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/shader.h"
#include "rendering/resources/textureUploader.h"
#include "systems/render/materialData.h"
#include "systems/render/resourceSystem.h"
#include <algorithm>
#include <cstring>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <utility>

namespace {
constexpr float kMinRoughness = 0.3f;
constexpr int kAtlasSize = Impostors::kViews * Impostors::kCell;

void hashIn(uint64_t &hash, uint64_t value) { hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2); }

void hashIn(uint64_t &hash, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  hashIn(hash, static_cast<uint64_t>(bits));
}

void hashIn(uint64_t &hash, const glm::vec3 &value) {
  for (int i = 0; i < 3; ++i)
    hashIn(hash, value[i]);
}

// What of a material shows in the pictures
uint64_t hashOf(const Material &material) {
  uint64_t hash = material.getSurface();
  for (gpu::Texture texture : {material.getDiffuse(), material.getNormal(), material.getEmission(),
                               material.getMetallicRoughness(), material.getOcclusion()})
    hashIn(hash, static_cast<uint64_t>(texture.id));
  hashIn(hash, material.getDiffuseColor());
  hashIn(hash, glm::vec3(material.getBaseColorFactor()));
  hashIn(hash, material.getBaseColorFactor().a);
  hashIn(hash, material.getEmissionColor());
  for (float value : {material.getEmissionStrength(), material.getMetallic(), material.getRoughness(),
                      material.getOcclusionStrength(), material.getAlphaCutoff()})
    hashIn(hash, value);
  hashIn(hash, static_cast<uint64_t>(material.getAlphaMode()) | (material.isDoubleSided() ? 16u : 0u) |
                   (material.isUnlit() ? 32u : 0u) | (material.hasDiffuseTexture() ? 64u : 0u));
  return hash;
}

// The picture's axes on the screen, seen from `direction` (the shaders have the same)
void viewAxes(const glm::vec3 &direction, glm::vec3 &right, glm::vec3 &up) {
  const glm::vec3 side(direction.z, 0.0f, -direction.x); // cross(+Y, direction)
  const float length = glm::length(side);
  right = length > 1e-4f ? side / length : glm::vec3(1.0f, 0.0f, 0.0f);
  up = glm::cross(direction, right);
}

gpu::OwnedTexture makeTexture(const char *name, int size, int levels, gpu::Format format = gpu::Format::RGBA8) {
  gpu::TextureDesc desc;
  desc.name = name;
  desc.format = format;
  desc.width = desc.height = size;
  desc.levels = levels;
  desc.target = true;
  desc.sampling.wrap = gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}

// The mean of a drawn texture over what the model covers (its colors are times their coverage, which is their alpha)
// comes from a mip level with a few hundred texels: eight bits of the 1x1 one would not hold a small model's average
constexpr int kMeanSide = 32;

constexpr int meanLevel(int size) {
  int level = 0;
  while ((size >> level) > kMeanSide)
    ++level;
  return level;
}

glm::vec4 meanOf(const std::vector<uint8_t> &texels) {
  glm::vec4 mean(0.0f);
  for (size_t i = 0; i < texels.size(); ++i)
    mean[static_cast<int>(i % 4)] += static_cast<float>(texels[i]);
  return mean.a > 0.0f ? mean / mean.a : glm::vec4(0.0f);
}
} // namespace

glm::vec3 Impostors::viewDirection(const glm::vec2 &cell) {
  const glm::vec2 place = cell / static_cast<float>(kViews - 1) * 2.0f - 1.0f;
  const glm::vec2 side((place.x + place.y) * 0.5f, (place.x - place.y) * 0.5f);
  return glm::normalize(glm::vec3(side.x, 1.0f - std::abs(side.x) - std::abs(side.y), side.y));
}

glm::vec2 Impostors::viewCell(const glm::vec3 &direction) {
  const float y = std::max(direction.y, 0.0f);
  const float sum = std::max(std::abs(direction.x) + y + std::abs(direction.z), 1e-6f);
  const glm::vec2 side(direction.x / sum, direction.z / sum);
  return (glm::vec2(side.x + side.y, side.x - side.y) * 0.5f + 0.5f) * static_cast<float>(kViews - 1);
}

void Impostors::release(Atlas &atlas) {
  atlas.color.reset();
  atlas.surface.reset();
  atlas.emission.reset();
}

template <typename Condition> void Impostors::forgetIf(Condition condition) {
  for (auto it = m_atlases.begin(); it != m_atlases.end();) {
    Atlas *atlas = &it->second;
    if (!condition(*atlas)) {
      ++it;
      continue;
    }
    if (m_capture && m_capture->atlas == atlas)
      dropCapture();
    m_wanted.erase(std::remove(m_wanted.begin(), m_wanted.end(), atlas), m_wanted.end());
    it = m_atlases.erase(it);
  }
}

void Impostors::beginFrame() {
  ++m_frame;
  m_wanted.clear();
  // Now and then, forgets the kinds not seen for a while (a scene that is gone)
  constexpr uint64_t kForgetAfter = 3600;
  if (m_frame % kForgetAfter == 0)
    forgetIf([&](const Atlas &atlas) { return atlas.askedFrame + kForgetAfter < m_frame; });
}

void Impostors::forgetReleased(const ResourceSystem &resources) {
  forgetIf([&](const Atlas &atlas) { return !resources.hasMesh(atlas.mesh); });
}

Impostors::Atlas &Impostors::atlasOf(const Model &model) {
  uint64_t hash = model.meshHandle;
  for (uint32_t material : model.materialHandles)
    hashIn(hash, static_cast<uint64_t>(material));
  const auto [first, last] = m_atlases.equal_range(hash);
  for (auto it = first; it != last; ++it)
    if (it->second.mesh == model.meshHandle && it->second.materials == model.materialHandles)
      return it->second;
  Atlas &atlas = m_atlases.emplace(hash, Atlas())->second;
  atlas.mesh = model.meshHandle;
  atlas.materials = model.materialHandles;
  return atlas;
}

// Whether its materials can be drawn this way, and whether they are still the ones in the pictures
void Impostors::check(Atlas &atlas, ResourceSystem &resources) {
  const Mesh &mesh = resources.getMesh(atlas.mesh);
  uint64_t hash = 1;
  bool eligible = mesh.isLoaded() && !mesh.isSkinned() && mesh.getIndexCount() > 0;
  const size_t parts = mesh.getSubmeshes().size();
  for (size_t part = 0; part < parts; ++part) {
    const uint32_t handle = part < atlas.materials.size() ? atlas.materials[part] : 0;
    const Material &material = resources.getMaterial(handle);
    hashIn(hash, hashOf(material));
    eligible = eligible && material.getAlphaMode() != AlphaMode::Blend && !material.isUnlit() &&
               material.getShaderPath().empty();
  }
  if (hash != atlas.materialHash || mesh.revision() != atlas.meshRevision) {
    release(atlas); // taken again when asked for
    atlas.materialHash = hash;
    atlas.meshRevision = mesh.revision();
  }
  atlas.eligible = eligible;
}

const Impostors::Atlas *Impostors::request(const Model &model, ResourceSystem &resources, int triangles, bool always) {
  Atlas &atlas = atlasOf(model);
  if (atlas.askedFrame != m_frame) {
    atlas.askedFrame = m_frame;
    atlas.wantedTriangles = 0;
    atlas.wanted = false;
  }
  atlas.wantedTriangles = std::min(atlas.wantedTriangles + triangles, kMinTriangles);
  const bool worthIt = always || atlas.wantedTriangles >= kMinTriangles;
  if (!worthIt && !atlas.ready())
    return nullptr; // whatever its materials are
  if (atlas.checkedFrame != m_frame) {
    atlas.checkedFrame = m_frame;
    check(atlas, resources);
  }
  if (!atlas.eligible)
    return nullptr;
  atlas.usedFrame = m_frame;
  if (atlas.ready())
    return &atlas;
  if (worthIt && !atlas.wanted) {
    atlas.wanted = true;
    m_wanted.push_back(&atlas);
  }
  return nullptr;
}

bool Impostors::hasWanted() const { return m_capture || (!m_wanted.empty() && TextureUploader::pendingCount() == 0); }

bool Impostors::captureWanted(const Shader &shader, Renderer &renderer, ResourceSystem &resources) {
  if (m_capture) {
    // What it is of may have gone or changed since: it starts over if it is still wanted
    const Atlas &atlas = *m_capture->atlas;
    const bool materialsGone = std::any_of(atlas.materials.begin(), atlas.materials.end(),
                                           [&](uint32_t material) { return !resources.hasMaterial(material); });
    if (!atlas.eligible || !resources.hasMesh(atlas.mesh) || materialsGone ||
        atlas.materialHash != m_capture->materialHash ||
        resources.getMesh(atlas.mesh).revision() != m_capture->meshRevision) {
      dropCapture();
      return false;
    }
    if (captureStep(*m_capture, shader, renderer, resources, false))
      m_capture.reset();
    return true;
  }
  // Textures still on their way would be in the pictures as they are now: blurry
  if (!hasWanted())
    return false;
  makeRoom();
  if (atlasCount() >= kMaxAtlases)
    return false;
  Atlas &atlas = *m_wanted.front();
  if (m_spread) {
    m_capture = startCapture(atlas, resources);
    captureStep(*m_capture, shader, renderer, resources, false); // (its first is never its last)
  } else {
    capture(atlas, shader, renderer, resources);
  }
  return true;
}

// Below the limit by letting go of the atlas unused for the longest, if it is not in use now
void Impostors::makeRoom() {
  while (atlasCount() >= kMaxAtlases) {
    Atlas *oldest = nullptr;
    for (auto &[key, atlas] : m_atlases)
      if (atlas.ready() && (!oldest || atlas.usedFrame < oldest->usedFrame))
        oldest = &atlas;
    if (!oldest || oldest->usedFrame + 1 >= m_frame)
      return;
    release(*oldest);
  }
}

void Impostors::capture(Atlas &atlas, const Shader &shader, Renderer &renderer, ResourceSystem &resources) {
  Capture capture = startCapture(atlas, resources);
  while (!captureStep(capture, shader, renderer, resources, true)) {
  }
}

Impostors::Capture Impostors::startCapture(Atlas &atlas, ResourceSystem &resources) {
  Capture capture;
  capture.atlas = &atlas;
  const Mesh &mesh = resources.getMesh(atlas.mesh);
  capture.materialHash = atlas.materialHash;
  capture.meshRevision = mesh.revision();
  atlas.center = (mesh.getBoundsMin() + mesh.getBoundsMax()) * 0.5f;
  const glm::vec3 half = (mesh.getBoundsMax() - mesh.getBoundsMin()) * 0.5f;
  const float longest = std::max({half.x, half.y, half.z, 1e-4f});
  atlas.extent = glm::max(half, glm::vec3(longest * 1e-3f)); // a flat model still has a box
  atlas.emissionScale = 0.0f;
  for (size_t part = 0; part < mesh.getSubmeshes().size(); ++part) {
    const Material &material = resources.getMaterial(part < atlas.materials.size() ? atlas.materials[part] : 0);
    const glm::vec3 color = material.getEmissionColor();
    atlas.emissionScale =
        std::max(atlas.emissionScale, material.getEmissionStrength() * std::max({color.r, color.g, color.b}));
  }
  // The coarsest level of detail whose error is under half a texel of the picture it is drawn into
  int level = mesh.lodCount() - 1;
  while (level > 0 && mesh.lodError(level) > longest / static_cast<float>(kCell * kSupersample))
    --level;
  capture.level = level;
  return capture;
}

// The pictures row by row, then their smaller copies, then what the GPU worked out of them: a step a frame, so that no
// frame draws them all nor waits for the GPU. `now`: every picture in one step, and waiting. True when it is over.
bool Impostors::captureStep(Capture &capture, const Shader &shader, Renderer &renderer, ResourceSystem &resources,
                            bool now) {
  Atlas &atlas = *capture.atlas;
  constexpr int size = kAtlasSize * kSupersample, level = meanLevel(size);
  if (capture.properties) { // everything is drawn: the averages are what is left
    if (!now && !gpu::isDone(capture.properties.work))
      return false;
    const glm::vec4 properties = meanOf(gpu::finishReading(capture.properties));
    // Averaged normals glint where the model's own facets do not
    atlas.roughness = std::max(properties.r, kMinRoughness);
    atlas.metallic = properties.g;
    atlas.occlusion = properties.b;
    atlas.color = std::move(capture.color);
    atlas.surface = std::move(capture.surface);
    atlas.emission = std::move(capture.emission);
    return true;
  }

  if (capture.nextRow < kViews) {
    const bool first = !capture.depth;
    if (first) {
      for (int i = 0; i < Capture::kTargets; ++i) // (the properties' with room for the level they are read from)
        capture.drawn[i] = makeTexture("impostor drawing", size, i == 2 ? level + 1 : 1);
      capture.depth = makeTexture("impostor drawing depth", size, 1, gpu::Format::Depth);
    }
    const int rowsEnd = now ? kViews : std::min(capture.nextRow + kRowsPerStep, kViews);
    drawViews(capture, rowsEnd, shader, renderer, resources);
    capture.nextRow = rowsEnd;
    return false;
  }

  // Averaged down into the textures that stay
  const auto keep = [&](int target) {
    gpu::OwnedTexture texture = makeTexture("impostor", kAtlasSize, kMaxLevel + 1);
    gpu::copy(capture.drawn[target], texture, gpu::Filter::Linear);
    gpu::generateMipmaps(texture);
    return texture;
  };
  capture.color = keep(0);
  capture.surface = keep(1);
  if (atlas.emissionScale > 0.0f)
    capture.emission = keep(3);
  gpu::generateMipmaps(capture.drawn[2]);
  capture.properties = gpu::startReading(capture.drawn[2], level);
  if (capture.color && capture.surface && capture.properties)
    return false;
  gpu::destroy(capture.properties.buffer);
  LOG_W("[Impostors] The GPU has no room for the pictures of a model");
  atlas.eligible = false;
  return true;
}

// The capture's next rows of pictures, up to `rowsEnd`
void Impostors::drawViews(const Capture &capture, int rowsEnd, const Shader &shader, Renderer &renderer,
                          ResourceSystem &resources) {
  const Atlas &atlas = *capture.atlas;
  gpu::PassDesc pass;
  pass.name = "impostor pictures";
  const gpu::Load load = capture.nextRow == 0 ? gpu::Load::Clear : gpu::Load::Keep;
  for (const gpu::OwnedTexture &texture : capture.drawn) {
    pass.colors.push_back({texture});
    pass.colors.back().load = load;
  }
  pass.depth = {capture.depth};
  pass.depth.load = load;
  pass.depth.clear.x = 1.0f;

  // A part of the model with its material
  struct Part {
    IndexRange range;
    uint64_t material;
    float alphaCutoff;
    bool doubleSided;
  };
  const Mesh &mesh = resources.getMesh(atlas.mesh);
  std::vector<Part> parts;
  for (uint32_t part : mesh.getDrawOrder()) {
    const IndexRange range = mesh.partRange(part, capture.level);
    if (range.count == 0)
      continue;
    const Material &material = resources.getMaterial(part < atlas.materials.size() ? atlas.materials[part] : 0);
    shaders::MaterialData data = materialDataOf(material, nullptr, true);
    data.heightScale = 0.0f;
    // An opaque material's alpha says nothing: only a cut-out one's cuts
    parts.push_back({range, gpu::allocateValue(data),
                     material.getAlphaMode() == AlphaMode::Mask ? material.getAlphaCutoff() : -1.0f,
                     material.isDoubleSided()});
  }
  shaders::Draw draw;
  draw.instances = gpu::allocateValue(shaders::Instance());

  gpu::beginPass(pass);
  shader.use();
  for (int y = capture.nextRow; y < rowsEnd; ++y)
    for (int x = 0; x < kViews; ++x) {
      const glm::vec3 direction = viewDirection(glm::vec2(x, y));
      glm::vec3 right, up;
      viewAxes(direction, right, up);
      const glm::vec3 reach(glm::dot(atlas.extent, glm::abs(right)), glm::dot(atlas.extent, glm::abs(up)),
                            glm::dot(atlas.extent, glm::abs(direction)));
      shaders::FrameData frame;
      frame.eye = atlas.center + direction * (reach.z * 2.0f);
      frame.view = glm::lookAt(frame.eye, atlas.center, up);
      frame.projection = glm::ortho(-reach.x, reach.x, -reach.y, reach.y, reach.z * 0.9f, reach.z * 3.1f);
      frame.viewProjection = frame.projection * frame.view;
      shaders::CaptureData data;
      // How near the camera a point is, 0 to 1 across the model
      data.depth = glm::vec4(direction / (2.0f * reach.z), 0.5f - glm::dot(atlas.center, direction) / (2.0f * reach.z));
      data.emission = atlas.emissionScale > 0.0f ? 1.0f / atlas.emissionScale : 0.0f;
      draw.pass = gpu::allocateValue(frame);
      draw.extra = gpu::allocateValue(data);
      constexpr int cell = kCell * kSupersample, padding = kPadding * kSupersample;
      gpu::setViewport(x * cell + padding, y * cell + padding, cell - 2 * padding, cell - 2 * padding);
      for (const Part &part : parts) {
        gpu::setCulling(!part.doubleSided);
        draw.material = part.material;
        draw.alphaCutoff = part.alphaCutoff;
        renderer.drawMesh(mesh, part.range.start, part.range.count, draw);
      }
    }
  gpu::endPass();
}

void Impostors::prepare(const Shader &shader) const {
  gpu::PipelineDesc desc;
  std::fill_n(desc.colors.begin(), Capture::kTargets, gpu::Format::RGBA8);
  desc.depth = gpu::Format::Depth;
  shader.prepare(desc);
}

void Impostors::describe(const Atlas &atlas, shaders::Draw &draw) {
  shaders::MaterialData material;
  material.diffuse = atlas.color;
  material.normal = atlas.surface;
  material.emissionMap = atlas.emission;
  material.emission = glm::vec3(atlas.emission ? atlas.emissionScale : 0.0f);
  material.metallic = atlas.metallic;
  material.roughness = atlas.roughness;
  material.occlusionStrength = atlas.occlusion;
  draw.material = gpu::allocateValue(material);
  draw.extra = gpu::allocateValue(shaders::ImpostorBox{atlas.center, atlas.extent});
}

int Impostors::atlasCount() const {
  return static_cast<int>(
      std::count_if(m_atlases.begin(), m_atlases.end(), [](const auto &entry) { return entry.second.ready(); }));
}

void Impostors::dropCapture() {
  if (m_capture)
    gpu::destroy(m_capture->properties.buffer);
  m_capture.reset();
}

void Impostors::clear() {
  dropCapture();
  m_wanted.clear();
  m_atlases.clear();
}
