#include "systems/render/materialPreview.h"

#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/shaderTypes.h"
#include "systems/render/materialData.h"
#include "systems/render/resourceSystem.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <vector>

namespace {
constexpr int kRings = 48, kSectors = 96;

void mix(uint64_t &hash, const void *data, size_t size) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
}
template <typename T> void mixValue(uint64_t &hash, const T &value) { mix(hash, &value, sizeof(value)); }
} // namespace

gpu::Texture MaterialPreview::request(uint32_t materialHandle, bool live) {
  Entry &entry = m_entries[materialHandle];
  entry.wantedFrame = m_frame;
  if (live)
    entry.liveFrame = m_frame;
  return entry.texture;
}

MaterialPreview::CustomVariant &MaterialPreview::customVariant(const CustomShader &custom) {
  std::string source = custom.code.vertexStage + '\0' + custom.code.fragmentStage;
  CustomVariant &variant = m_custom[custom.path];
  if (variant.source != source) {
    variant = CustomVariant();
    variant.source = std::move(source);
  }
  return variant;
}

// A custom shader's variant when it compiles here, else the plain preview (the material's own values)
const Shader &MaterialPreview::shaderFor(const CustomShader *custom, bool blending) {
  const char *blend = blending ? "#define TRANSPARENT\n" : "";
  if (custom) {
    CustomVariant &variant = customVariant(*custom);
    std::optional<Shader> &shader = variant.shaders[blending ? 1 : 0];
    if (!shader) {
      const CustomShaderText text{custom->path + " (material preview)", custom->code.vertexStage,
                                  custom->code.fragmentStage};
      shader.emplace("surface.vert", "materialPreview.frag", SurfaceShaders::definesFor(custom->code) + blend, &text);
      if (!shader->isValid())
        LOG_W("[MaterialPreview] %s does not compile in the preview (it may use something only the lit shader has): "
              "its material's own values show",
              custom->path.c_str());
    }
    variant.ran = shader->isValid();
    if (variant.ran)
      return *shader;
  }
  std::optional<Shader> &shader = m_shaders[blending ? 1 : 0];
  if (!shader)
    shader.emplace("surface.vert", "materialPreview.frag", blend);
  return *shader;
}

uint64_t MaterialPreview::materialHash(ResourceSystem &resources, uint32_t materialHandle) {
  const Material &material = resources.getMaterial(materialHandle);
  uint64_t hash = 1469598103934665603ull;
  for (gpu::Texture texture : {material.getDiffuse(), material.getNormal(), material.getEmission(),
                               material.getMetallicRoughness(), material.getOcclusion()})
    mixValue(hash, texture);
  mixValue(hash, material.getMetallic());
  mixValue(hash, material.getRoughness());
  mixValue(hash, material.getOcclusionStrength());
  mixValue(hash, material.hasDiffuseTexture());
  mixValue(hash, material.getDiffuseColor());
  mixValue(hash, material.getEmissionColor());
  mixValue(hash, material.getEmissionStrength());
  mixValue(hash, material.getBaseColorFactor());
  mixValue(hash, material.getAlphaMode());
  mixValue(hash, material.getAlphaCutoff());
  mixValue(hash, material.isUnlit());
  // A custom shader: its code (a graph edited live) and the values the material gives it
  if (!material.getShaderPath().empty()) {
    mix(hash, material.getShaderPath().data(), material.getShaderPath().size());
    if (const CustomShader *custom = resources.findCustomShader(material.getShaderPath()); custom && custom->ok) {
      mix(hash, custom->code.vertexStage.data(), custom->code.vertexStage.size());
      mix(hash, custom->code.fragmentStage.data(), custom->code.fragmentStage.size());
    }
    for (const auto &[name, param] : material.getShaderParams()) {
      mix(hash, name.data(), name.size());
      const glm::vec4 value = shaderValueAsVec4(param.value);
      mixValue(hash, value);
      mixValue(hash, param.texture);
    }
  }
  return hash;
}

// Of radius 1, with texture coordinates (u around, twice, and v from the bottom) and tangents along u
void MaterialPreview::makeSphere() {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  for (int y = 0; y <= kRings; ++y)
    for (int x = 0; x <= kSectors; ++x) {
      const float u = static_cast<float>(x) / kSectors, v = static_cast<float>(y) / kRings;
      const float around = u * 6.2831853f, down = (1.0f - v) * 3.1415927f;
      Vertex vertex;
      vertex.position = {std::sin(down) * std::cos(around), std::cos(down), -std::sin(down) * std::sin(around)};
      vertex.normal = vertex.position;
      vertex.texCoord = {u * 2.0f, v};
      vertex.tangent = {-std::sin(around), 0.0f, -std::cos(around), 1.0f};
      vertices.push_back(vertex);
    }
  for (int y = 0; y < kRings; ++y)
    for (int x = 0; x < kSectors; ++x) {
      const uint32_t a = static_cast<uint32_t>(y * (kSectors + 1) + x), b = a + 1, c = a + kSectors + 1, d = c + 1;
      for (uint32_t i : {a, b, d, a, d, c})
        indices.push_back(i);
    }
  m_vertices = gpu::createBuffer(vertices.size() * sizeof(Vertex), vertices.data(), "preview sphere");
  m_indices = gpu::createBuffer(indices.size() * sizeof(uint32_t), indices.data(), "preview sphere indices");
  m_indexCount = static_cast<uint32_t>(indices.size());
}

void MaterialPreview::update(ResourceSystem &resources, int budget) {
  ++m_frame;
  // A material let go (unused after a scene change or Stop) takes its preview with it
  for (auto it = m_entries.begin(); it != m_entries.end();) {
    if (!resources.hasMaterial(it->first)) {
      it = m_entries.erase(it);
    } else {
      ++it;
    }
  }
  forgetOld();
  if (budget <= 0)
    return;
  // The ones asked for this frame or the last whose material changed
  std::vector<std::pair<uint32_t, uint64_t>> stale;
  for (auto &[handle, entry] : m_entries) {
    if (entry.wantedFrame + 1 < m_frame)
      continue;
    const uint64_t hash = materialHash(resources, handle);
    if (!entry.texture || hash != entry.hash || entry.liveFrame + 1 >= m_frame)
      stale.emplace_back(handle, hash);
  }
  std::sort(stale.begin(), stale.end()); // new materials (no texture yet) are not starved by one changing each frame
  std::stable_partition(stale.begin(), stale.end(),
                        [this](const auto &item) { return !m_entries[item.first].texture; });

  for (size_t i = 0; i < stale.size() && static_cast<int>(i) < budget; ++i) {
    Entry &entry = m_entries[stale[i].first];
    if (draw(resources, stale[i].first, entry))
      entry.hash = stale[i].second;
  }
}

bool MaterialPreview::draw(ResourceSystem &resources, uint32_t materialHandle, Entry &entry) {
  const Material &material = resources.getMaterial(materialHandle);
  const bool blending = material.getAlphaMode() == AlphaMode::Blend;
  const CustomShader *custom = resources.customShader(material.getSurface());
  const Shader &shader = shaderFor(custom, blending);
  if (!shader.isValid())
    return false;
  gpu::TextureDesc desc;
  desc.width = desc.height = kSize;
  desc.target = true;
  desc.sampling.wrap = gpu::Wrap::Clamp;
  if (!entry.texture) {
    desc.name = "material preview";
    desc.levels = static_cast<int>(std::log2(kSize)) + 1;
    entry.texture = gpu::createTexture(desc);
  }
  if (!m_depth) {
    desc.name = "material preview depth";
    desc.levels = 1;
    desc.format = gpu::Format::Depth;
    m_depth = gpu::createTexture(desc);
  }
  if (!entry.texture || !m_depth)
    return false;
  if (!m_vertices)
    makeSphere();

  shaders::FrameData frame;
  frame.eye = {0.0f, 0.35f, 3.1f};
  frame.view = glm::lookAt(frame.eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  frame.projection = glm::perspective(glm::radians(40.0f), 1.0f, 0.1f, 10.0f);
  frame.viewProjection = frame.projection * frame.view;
  frame.pixel = glm::vec2(1.0f / kSize);
  frame.time = static_cast<float>(SDL_GetTicksNS() % 3600000000000ull) * 1e-9f;
  shaders::Draw constants;
  constants.pass = gpu::allocateValue(frame);
  constants.instances = gpu::allocateValue(shaders::Instance());
  constants.material = gpu::allocateValue(materialDataOf(material, custom, true));
  constants.vertices = gpu::address(m_vertices);
  constants.extra = custom ? writeShaderParams(material, *custom) : 0;
  constants.alphaCutoff = material.getAlphaMode() == AlphaMode::Mask ? material.getAlphaCutoff() : -1.0f;

  gpu::Target depth{m_depth};
  depth.clear.x = 1.0f;
  depth.store = false;
  gpu::beginPass({{{entry.texture}}, depth, "material preview"});
  shader.use(blending ? gpu::Blend::Alpha : gpu::Blend::None);
  gpu::push(constants);
  gpu::bindIndices(m_indices);
  gpu::drawIndexed(m_indexCount);
  gpu::endPass();
  gpu::generateMipmaps(entry.texture);
  ++m_drawCount;
  return true;
}

void MaterialPreview::forgetOld() {
  for (auto it = m_entries.begin(); it != m_entries.end();) {
    if (it->second.wantedFrame + kForgetFrames < m_frame) {
      it = m_entries.erase(it);
    } else {
      ++it;
    }
  }
  // Past the cap, the ones asked for longest ago go first
  while (m_entries.size() > static_cast<size_t>(kMaxEntries)) {
    auto oldest = std::min_element(m_entries.begin(), m_entries.end(), [](const auto &a, const auto &b) {
      return a.second.wantedFrame < b.second.wantedFrame;
    });
    m_entries.erase(oldest);
  }
}
