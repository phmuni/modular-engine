#include "rendering/impostors.h"
#include "components/model.h"
#include "foundation/core/logger.h"
#include "rendering/renderer.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/shader.h"
#include "rendering/resources/textureUploader.h"
#include "systems/resourceSystem.h"
#include <algorithm>
#include <cstring>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <utility>

namespace {
constexpr float kMinRoughness = 0.3f;
constexpr int kAtlasSize = Impostors::kViews * Impostors::kCell;

void hashIn(uint64_t &hash, uint64_t value) {
  hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
}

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
  uint64_t hash = material.getShaderHandle();
  for (GLuint texture : {material.getDiffuse(), material.getNormal(), material.getEmission(),
                         material.getMetallicRoughness(), material.getOcclusion()})
    hashIn(hash, static_cast<uint64_t>(texture));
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

GLuint makeTexture(int size, int lastLevel) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  for (int level = 0; level <= lastLevel; ++level)
    glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, size >> level, size >> level, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, lastLevel);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lastLevel > 0 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return texture;
}

// The mean of a drawn texture over what the model covers (its colors are times their coverage, which is their alpha)
// comes from a mip level with a few hundred texels: eight bits of the 1x1 one would not hold a small model's average
constexpr int kMeanSide = 32;

int meanLevel(int size) {
  int level = 0;
  while ((size >> level) > kMeanSide)
    ++level;
  return level;
}

void makeMeanLevel(GLuint texture) {
  glBindTexture(GL_TEXTURE_2D, texture);
  glGenerateMipmap(GL_TEXTURE_2D);
}

// Waits for the GPU if it has not made that level yet
glm::vec4 readMean(GLuint texture, int size) {
  std::vector<glm::vec4> texels(static_cast<size_t>(kMeanSide) * kMeanSide, glm::vec4(0.0f));
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
  glBindTexture(GL_TEXTURE_2D, texture);
  glGetTexImage(GL_TEXTURE_2D, meanLevel(size), GL_RGBA, GL_FLOAT, texels.data());
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
  glm::vec4 mean(0.0f);
  for (const glm::vec4 &texel : texels)
    mean += texel;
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
  for (GLuint *texture : {&atlas.color, &atlas.surface, &atlas.emission}) {
    if (*texture)
      glDeleteTextures(1, texture);
    *texture = 0;
  }
}

void Impostors::beginFrame() {
  ++m_frame;
  // Now and then, forgets the kinds not seen for a while (a scene that is gone)
  constexpr uint64_t kForgetAfter = 3600;
  if (m_frame % kForgetAfter != 0)
    return;
  for (auto it = m_atlases.begin(); it != m_atlases.end();) {
    if (it->second.checkedFrame + kForgetAfter >= m_frame) {
      ++it;
      continue;
    }
    release(it->second);
    it = m_atlases.erase(it);
  }
}

void Impostors::forgetReleased(const ResourceSystem &resources) {
  for (auto it = m_atlases.begin(); it != m_atlases.end();) {
    if (resources.hasMesh(it->second.mesh)) {
      ++it;
      continue;
    }
    release(it->second);
    it = m_atlases.erase(it);
  }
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
  auto found = m_atlases.find(std::tie(model.meshHandle, model.materialHandles)); // (a tie: no copy per model drawn)
  if (found == m_atlases.end())
    found = m_atlases.emplace(Kind(model.meshHandle, model.materialHandles), Atlas()).first;
  Atlas &atlas = found->second;
  if (atlas.checkedFrame != m_frame) {
    if (atlas.checkedFrame == 0) {
      atlas.mesh = model.meshHandle;
      atlas.materials = model.materialHandles;
    }
    atlas.checkedFrame = m_frame;
    atlas.wantedTriangles = 0;
    atlas.wanted = false;
    check(atlas, resources);
  }
  if (!atlas.eligible)
    return nullptr;
  atlas.usedFrame = m_frame;
  atlas.wantedTriangles = std::min(atlas.wantedTriangles + triangles, kMinTriangles);
  atlas.wanted = atlas.wanted || always || atlas.wantedTriangles >= kMinTriangles;
  return atlas.ready() ? &atlas : nullptr;
}

bool Impostors::hasWanted() const {
  if (m_capture)
    return true;
  if (TextureUploader::pendingCount() > 0)
    return false;
  for (const auto &[key, atlas] : m_atlases)
    if (atlas.checkedFrame == m_frame && atlas.wanted && !atlas.ready())
      return true;
  return false;
}

bool Impostors::captureWanted(Shader &shader, Renderer &renderer, ResourceSystem &resources) {
  if (m_capture) {
    // What it is of may have gone or changed since: it starts over if it is still wanted
    const auto found = m_atlases.find(m_capture->key);
    if (found == m_atlases.end() || found->second.ready() || !found->second.eligible ||
        !resources.hasMesh(found->second.mesh) || found->second.materialHash != m_capture->materialHash ||
        resources.getMesh(found->second.mesh).revision() != m_capture->meshRevision) {
      endCapture(*m_capture);
      m_capture.reset();
      return false;
    }
    if (captureStep(found->second, *m_capture, shader, renderer, resources, false))
      m_capture.reset();
    return true;
  }
  // Textures still on their way would be in the pictures as they are now: blurry
  if (TextureUploader::pendingCount() > 0)
    return false;
  for (auto &[key, atlas] : m_atlases) {
    if (atlas.checkedFrame != m_frame || !atlas.wanted || atlas.ready())
      continue;
    makeRoom();
    if (atlasCount() >= kMaxAtlases)
      return false;
    if (m_spread) {
      m_capture = std::make_unique<Capture>(startCapture(key, atlas, resources));
      captureStep(atlas, *m_capture, shader, renderer, resources, false); // (its first is never its last)
    } else {
      capture(atlas, shader, renderer, resources);
    }
    return true;
  }
  return false;
}

const Impostors::Atlas *Impostors::captureNow(const Model &model, Shader &shader, Renderer &renderer,
                                              ResourceSystem &resources) {
  if (const Atlas *ready = request(model, resources, 0, true))
    return ready;
  for (auto &[key, atlas] : m_atlases)
    if (atlas.checkedFrame == m_frame && atlas.wanted && !atlas.ready() && atlas.mesh == model.meshHandle &&
        atlas.materials == model.materialHandles) {
      capture(atlas, shader, renderer, resources);
      return atlas.ready() ? &atlas : nullptr;
    }
  return nullptr;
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

void Impostors::capture(Atlas &atlas, Shader &shader, Renderer &renderer, ResourceSystem &resources) {
  Capture capture = startCapture(Kind(), atlas, resources);
  while (!captureStep(atlas, capture, shader, renderer, resources, true)) {
  }
}

Impostors::Capture Impostors::startCapture(const Kind &key, Atlas &atlas, ResourceSystem &resources) {
  Capture capture;
  capture.key = key;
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

void Impostors::endCapture(Capture &capture) {
  glDeleteFramebuffers(1, &capture.frame);
  glDeleteRenderbuffers(1, &capture.depth);
  glDeleteTextures(Capture::kTargets, capture.drawn);
  glDeleteTextures(1, &capture.color);
  glDeleteTextures(1, &capture.surface);
  glDeleteTextures(1, &capture.emission);
  if (capture.drawnAll)
    glDeleteSync(capture.drawnAll);
  capture = Capture();
}

// The pictures row by row, then their smaller copies, then what the GPU worked out of them: a step a frame, so that no
// frame draws them all nor waits for the GPU. `now`: every picture in one step, and waiting. True when it is over.
bool Impostors::captureStep(Atlas &atlas, Capture &capture, Shader &shader, Renderer &renderer,
                            ResourceSystem &resources, bool now) {
  constexpr int size = kAtlasSize * kSupersample, targets = Capture::kTargets;
  if (capture.drawnAll) { // everything is drawn: the averages are what is left
    const GLenum state = now ? GL_ALREADY_SIGNALED : glClientWaitSync(capture.drawnAll, 0, 0);
    if (state == GL_TIMEOUT_EXPIRED)
      return false;
    const glm::vec4 properties = readMean(capture.drawn[2], size);
    // Averaged normals glint where the model's own facets do not
    atlas.roughness = std::max(properties.r, kMinRoughness);
    atlas.metallic = properties.g;
    atlas.occlusion = properties.b;
    atlas.color = std::exchange(capture.color, 0);
    atlas.surface = std::exchange(capture.surface, 0);
    atlas.emission = std::exchange(capture.emission, 0);
    endCapture(capture);
    return true;
  }
  const Mesh &mesh = resources.getMesh(atlas.mesh);

  GLint framebuffer = 0, viewport[4], polygonMode[2], activeTexture = 0, texture2D = 0;
  GLfloat clearColor[4];
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  glGetIntegerv(GL_VIEWPORT, viewport);
  glGetIntegerv(GL_POLYGON_MODE, polygonMode);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
  const GLboolean blend = glIsEnabled(GL_BLEND), scissor = glIsEnabled(GL_SCISSOR_TEST),
                  depthTest = glIsEnabled(GL_DEPTH_TEST);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
  glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture2D);

  // Drawn large: color, surface, the averaged properties, emission
  const bool first = capture.frame == 0;
  if (first) {
    for (int i = 0; i < targets; ++i) // (the properties' with room for the level they are read from)
      capture.drawn[i] = makeTexture(size, i == 2 ? meanLevel(size) : 0);
    glGenRenderbuffers(1, &capture.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, capture.depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size, size);
    glGenFramebuffers(1, &capture.frame);
    glBindFramebuffer(GL_FRAMEBUFFER, capture.frame);
    GLenum buffers[targets];
    for (int i = 0; i < targets; ++i) {
      buffers[i] = GL_COLOR_ATTACHMENT0 + i;
      glFramebufferTexture2D(GL_FRAMEBUFFER, buffers[i], GL_TEXTURE_2D, capture.drawn[i], 0);
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, capture.depth);
    glDrawBuffers(targets, buffers);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, capture.frame);
  const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

  if (complete && capture.nextRow < kViews) {
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    renderer.setAlphaToCoverage(false);
    glViewport(0, 0, size, size);
    if (first) {
      glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    shader.use();
    shader.setInt("useInstancing", 0);
    shader.setInt("jointOffset", -1);
    shader.setMat4("model", glm::mat4(1.0f));
    shader.setMat3("normalMatrix", glm::mat3(1.0f));
    shader.setInt("depthOnly", 0);
    shader.setFloat("textureBias", 0.0f);
    shader.setInt("alphaToCoverage", 0);
    shader.setInt("gammaCorrect", 1); // only the emission's, which is stored as light
    shader.setFloat("captureEmission", atlas.emissionScale > 0.0f ? 1.0f / atlas.emissionScale : 0.0f);

    const int rowsEnd = now ? kViews : std::min(capture.nextRow + kRowsPerStep, kViews);
    for (uint32_t part : mesh.getDrawOrder()) {
      const IndexRange range = mesh.partRange(part, capture.level);
      if (range.count == 0)
        continue;
      const Material &material = resources.getMaterial(part < atlas.materials.size() ? atlas.materials[part] : 0);
      shader.setTex("material.diffuse", material.getDiffuse(), 0, GL_TEXTURE_2D, false);
      shader.setTex("material.metallicRoughness", material.getMetallicRoughness(), 1, GL_TEXTURE_2D, false);
      shader.setTex("material.emission", material.getEmission(), 2, GL_TEXTURE_2D, false);
      shader.setTex("material.normal", material.getNormal(), 3, GL_TEXTURE_2D, false);
      shader.setTex("material.occlusionMap", material.getOcclusion(), 6, GL_TEXTURE_2D, false);
      shader.setInt("useNormalMap", material.getNormal() != 0 ? 1 : 0);
      shader.setFloat("material.metallic", material.getMetallic());
      shader.setFloat("material.roughness", material.getRoughness());
      shader.setFloat("material.occlusionStrength", material.getOcclusionStrength());
      shader.setVec3("material.emissionColor", material.getEmissionColor());
      shader.setFloat("material.emissionStrength", material.getEmissionStrength());
      shader.setInt("useSolidDiffuseColor", material.hasDiffuseTexture() ? 0 : 1);
      shader.setVec3("solidDiffuseColor", material.getDiffuseColor());
      shader.setVec4("baseColorFactor", material.getBaseColorFactor());
      // An opaque material's alpha says nothing: only a cut-out one's cuts
      shader.setFloat("alphaCutoff", material.getAlphaMode() == AlphaMode::Mask ? material.getAlphaCutoff() : -1.0f);
      shader.setInt("doubleSided", material.isDoubleSided() ? 1 : 0);
      renderer.setFaceCulling(!material.isDoubleSided());

      for (int y = capture.nextRow; y < rowsEnd; ++y)
        for (int x = 0; x < kViews; ++x) {
          const glm::vec3 direction = viewDirection(glm::vec2(x, y));
          glm::vec3 right, up;
          viewAxes(direction, right, up);
          const glm::vec3 reach(glm::dot(atlas.extent, glm::abs(right)), glm::dot(atlas.extent, glm::abs(up)),
                                glm::dot(atlas.extent, glm::abs(direction)));
          const glm::mat4 view = glm::lookAt(atlas.center + direction * (reach.z * 2.0f), atlas.center, up);
          const glm::mat4 projection =
              glm::ortho(-reach.x, reach.x, -reach.y, reach.y, reach.z * 0.9f, reach.z * 3.1f);
          shader.setMat4("MVP", projection * view);
          shader.setVec3("viewPos", atlas.center + direction * (reach.z * 2.0f));
          // How near the camera a point is, 0 to 1 across the model
          shader.setVec4("captureDepth", glm::vec4(direction / (2.0f * reach.z),
                                                   0.5f - glm::dot(atlas.center, direction) / (2.0f * reach.z)));
          constexpr int cell = kCell * kSupersample, padding = kPadding * kSupersample;
          glViewport(x * cell + padding, y * cell + padding, cell - 2 * padding, cell - 2 * padding);
          renderer.drawIndexRange(mesh, range.start, range.count);
        }
    }

    capture.nextRow = rowsEnd;
  } else if (complete) {
    // Averaged down into the textures that stay
    glDisable(GL_SCISSOR_TEST);
    GLuint resolve = 0;
    glGenFramebuffers(1, &resolve);
    auto keep = [&](int target) {
      const GLuint texture = makeTexture(kAtlasSize, kMaxLevel);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, capture.frame);
      glReadBuffer(GL_COLOR_ATTACHMENT0 + target);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve);
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
      glBlitFramebuffer(0, 0, size, size, 0, 0, kAtlasSize, kAtlasSize, GL_COLOR_BUFFER_BIT, GL_LINEAR);
      glBindTexture(GL_TEXTURE_2D, texture);
      glGenerateMipmap(GL_TEXTURE_2D);
      return texture;
    };
    glActiveTexture(GL_TEXTURE0);
    capture.color = keep(0);
    capture.surface = keep(1);
    if (atlas.emissionScale > 0.0f)
      capture.emission = keep(3);
    glDeleteFramebuffers(1, &resolve);
    makeMeanLevel(capture.drawn[2]);
    capture.drawnAll = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  } else {
    LOG_W("[Impostors] Cannot draw into a %d x %d target", size, size);
    atlas.eligible = false;
  }

  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  glPolygonMode(GL_FRONT_AND_BACK, polygonMode[0]);
  glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
  if (blend)
    glEnable(GL_BLEND);
  if (scissor)
    glEnable(GL_SCISSOR_TEST);
  if (!depthTest)
    glDisable(GL_DEPTH_TEST);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture2D));
  glActiveTexture(static_cast<GLenum>(activeTexture));
  renderer.setFaceCulling(true);
  if (!complete)
    endCapture(capture);
  return !complete;
}

void Impostors::draw(const Atlas &atlas, Shader &shader, Renderer &renderer,
                     const std::vector<InstanceData> &instances) {
  if (!m_vao)
    glGenVertexArrays(1, &m_vao);
  if (!m_black)
    m_black = Material::createSolidColorTexture({0, 0, 0});
  shader.setTex("material.diffuse", atlas.color, 0);
  shader.setTex("material.normal", atlas.surface, 3);
  shader.setTex("material.emission", atlas.emission ? atlas.emission : m_black, 2, GL_TEXTURE_2D, false);
  shader.setFloat("material.emissionStrength", atlas.emissionScale);
  shader.setFloat("material.metallic", atlas.metallic);
  shader.setFloat("material.roughness", atlas.roughness);
  shader.setFloat("material.occlusionStrength", atlas.occlusion);
  shader.setVec3("impostorCenter", atlas.center);
  shader.setVec3("impostorExtent", atlas.extent);
  renderer.uploadInstances(instances.data(), static_cast<int>(instances.size()));
  renderer.drawQuadsInstanced(m_vao, static_cast<int>(instances.size()));
}

int Impostors::atlasCount() const {
  return static_cast<int>(
      std::count_if(m_atlases.begin(), m_atlases.end(), [](const auto &entry) { return entry.second.ready(); }));
}

void Impostors::clear() {
  if (m_capture)
    endCapture(*m_capture);
  m_capture.reset();
  for (auto &[key, atlas] : m_atlases)
    release(atlas);
  m_atlases.clear();
}

void Impostors::shutdown() {
  clear();
  if (m_vao)
    glDeleteVertexArrays(1, &m_vao);
  if (m_black)
    glDeleteTextures(1, &m_black);
  m_vao = m_black = 0;
}
