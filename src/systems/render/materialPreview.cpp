#include "systems/render/materialPreview.h"

#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/shader.h"
#include "systems/render/resourceSystem.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <vector>

namespace {
constexpr const char *kVertex = "../assets/shaders/materialPreview.vert";
constexpr const char *kFragment = "../assets/shaders/materialPreview.frag";
constexpr int kRings = 48, kSectors = 96;
constexpr int kFirstCustomUnit = 5; // after the material's five
constexpr int kMaxCustomTextures = 4;
constexpr int kUnits = kFirstCustomUnit + kMaxCustomTextures; // the units a preview binds (put back afterwards)

void mix(uint64_t &hash, const void *data, size_t size) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
}
template <typename T> void mixValue(uint64_t &hash, const T &value) { mix(hash, &value, sizeof(value)); }
} // namespace

MaterialPreview::MaterialPreview() = default;

MaterialPreview::~MaterialPreview() {
  // Only with a context still current (the editor may go away after the window)
  if (!SDL_GL_GetCurrentContext())
    return;
  for (auto &[handle, entry] : m_entries)
    if (entry.texture)
      glDeleteTextures(1, &entry.texture);
  if (m_vao)
    glDeleteVertexArrays(1, &m_vao);
  GLuint buffers[] = {m_vbo, m_ebo};
  glDeleteBuffers(2, buffers);
  if (m_fbo)
    glDeleteFramebuffers(1, &m_fbo);
  if (m_depth)
    glDeleteRenderbuffers(1, &m_depth);
  if (m_white)
    glDeleteTextures(1, &m_white);
}

GLuint MaterialPreview::request(uint32_t materialHandle, bool live) {
  Entry &entry = m_entries[materialHandle];
  entry.wantedFrame = m_frame;
  if (live)
    entry.liveFrame = m_frame;
  return entry.texture;
}

Shader *MaterialPreview::customVariant(ResourceSystem &resources, const std::string &path) {
  const CustomShader *custom = resources.findCustomShader(path);
  if (!custom || !custom->ok)
    return nullptr;
  std::string source = custom->code.vertexStage;
  source += '\0';
  source += custom->code.fragmentStage;
  if (auto found = m_custom.find(path); found != m_custom.end() && found->second.source == source)
    return found->second.shader.get(); // made from this source already (null: it did not compile here)
  CustomVariant &variant = m_custom[path];
  variant.source = std::move(source);
  std::string defines = "#define CUSTOM_SURFACE\n";
  if (custom->code.hasSurface)
    defines += "#define CUSTOM_HAS_SURFACE\n";
  if (custom->code.hasVertex)
    defines += "#define CUSTOM_HAS_VERTEX\n";
  ShaderInjection injection{path + " (material preview)", custom->code.vertexStage, custom->code.fragmentStage};
  variant.shader = std::make_unique<Shader>(EngineConfig::resolvePath(kVertex), EngineConfig::resolvePath(kFragment),
                                            defines, injection);
  if (variant.shader->getShaderID() == 0) {
    LOG_W("[MaterialPreview] %s does not compile in the preview (it may use something only the lit shader has): its "
          "material's own values show",
          path.c_str());
    variant.shader.reset();
  }
  return variant.shader.get();
}

uint64_t MaterialPreview::materialHash(ResourceSystem &resources, uint32_t materialHandle) {
  const Material &material = resources.getMaterial(materialHandle);
  uint64_t hash = 1469598103934665603ull;
  for (GLuint texture : {material.getDiffuse(), material.getNormal(), material.getEmission(),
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

bool MaterialPreview::ensureResources() {
  if (m_shader || m_failed)
    return !m_failed;
  m_shader = std::make_unique<Shader>(EngineConfig::resolvePath(kVertex), EngineConfig::resolvePath(kFragment));
  if (m_shader->getShaderID() == 0) {
    LOG_W("[MaterialPreview] The preview shader did not compile: no material previews");
    m_failed = true;
    return false;
  }

  // A sphere of radius 1: position, normal, texture coordinates (u around, v from the bottom) and tangent along u
  std::vector<float> vertices;
  std::vector<uint32_t> indices;
  for (int y = 0; y <= kRings; ++y)
    for (int x = 0; x <= kSectors; ++x) {
      const float u = static_cast<float>(x) / kSectors, v = static_cast<float>(y) / kRings;
      const float around = u * 6.2831853f, down = (1.0f - v) * 3.1415927f;
      const glm::vec3 p(std::sin(down) * std::cos(around), std::cos(down), -std::sin(down) * std::sin(around));
      const glm::vec3 tangent(-std::sin(around), 0.0f, -std::cos(around));
      for (float value : {p.x, p.y, p.z, p.x, p.y, p.z, u * 2.0f, v, tangent.x, tangent.y, tangent.z, 1.0f})
        vertices.push_back(value);
    }
  for (int y = 0; y < kRings; ++y)
    for (int x = 0; x < kSectors; ++x) {
      const uint32_t a = static_cast<uint32_t>(y * (kSectors + 1) + x), b = a + 1, c = a + kSectors + 1, d = c + 1;
      for (uint32_t i : {a, b, d, a, d, c})
        indices.push_back(i);
    }
  m_indexCount = static_cast<GLsizei>(indices.size());

  GLint vao = 0, arrayBuffer = 0;
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
  glGenVertexArrays(1, &m_vao);
  glGenBuffers(1, &m_vbo);
  glGenBuffers(1, &m_ebo);
  glBindVertexArray(m_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(),
               GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_ebo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)), indices.data(),
               GL_STATIC_DRAW);
  constexpr GLsizei stride = 12 * sizeof(float);
  const int sizes[] = {3, 3, 2, 4};
  size_t offset = 0;
  for (GLuint location = 0; location < 4; ++location) {
    glEnableVertexAttribArray(location);
    glVertexAttribPointer(location, sizes[location], GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void *>(offset * sizeof(float)));
    offset += static_cast<size_t>(sizes[location]);
  }
  glBindVertexArray(static_cast<GLuint>(vao));
  glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer));

  // For a slot a material has no texture in (the lit shader's materials always have one: this is a guard)
  GLint texture2D = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture2D);
  const unsigned char white[4] = {255, 255, 255, 255};
  glGenTextures(1, &m_white);
  glBindTexture(GL_TEXTURE_2D, m_white);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture2D));

  glGenFramebuffers(1, &m_fbo);
  glGenRenderbuffers(1, &m_depth);
  glBindRenderbuffer(GL_RENDERBUFFER, m_depth);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize, kSize);
  return true;
}

void MaterialPreview::update(ResourceSystem &resources, int budget) {
  ++m_frame;
  // A material let go (unused after a scene change or Stop) takes its preview with it
  for (auto it = m_entries.begin(); it != m_entries.end();) {
    if (!resources.hasMaterial(it->first)) {
      if (it->second.texture)
        glDeleteTextures(1, &it->second.texture);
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
  if (stale.empty() || !ensureResources())
    return;
  std::sort(stale.begin(), stale.end()); // new materials (no texture yet) are not starved by one changing each frame
  std::stable_partition(stale.begin(), stale.end(),
                        [this](const auto &item) { return m_entries[item.first].texture == 0; });

  GLint framebuffer = 0, viewport[4], program = 0, vao = 0, activeTexture = 0, polygonMode[2];
  GLfloat clearColor[4];
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  glGetIntegerv(GL_VIEWPORT, viewport);
  glGetIntegerv(GL_CURRENT_PROGRAM, &program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
  glGetIntegerv(GL_POLYGON_MODE, polygonMode);
  glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
  const GLboolean blend = glIsEnabled(GL_BLEND), scissor = glIsEnabled(GL_SCISSOR_TEST),
                  depthTest = glIsEnabled(GL_DEPTH_TEST), cull = glIsEnabled(GL_CULL_FACE),
                  multisample = glIsEnabled(GL_MULTISAMPLE), alphaToCoverage = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
  GLboolean depthMask = GL_TRUE, colorMask[4];
  glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
  glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
  GLint blendFunc[4], blendEquation[2], renderbuffer = 0;
  glGetIntegerv(GL_BLEND_SRC_RGB, &blendFunc[0]);
  glGetIntegerv(GL_BLEND_DST_RGB, &blendFunc[1]);
  glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendFunc[2]);
  glGetIntegerv(GL_BLEND_DST_ALPHA, &blendFunc[3]);
  glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEquation[0]);
  glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendEquation[1]);
  glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
  GLint depthFunc = GL_LESS, cullFace = GL_BACK;
  glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
  glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
  GLint bound[kUnits];
  for (int unit = 0; unit < kUnits; ++unit) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound[unit]);
  }

  for (size_t i = 0; i < stale.size() && static_cast<int>(i) < budget; ++i) {
    Entry &entry = m_entries[stale[i].first];
    if (draw(resources, stale[i].first, entry))
      entry.hash = stale[i].second;
  }

  for (int unit = 0; unit < kUnits; ++unit) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(bound[unit]));
  }
  glActiveTexture(static_cast<GLenum>(activeTexture));
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  glUseProgram(static_cast<GLuint>(program));
  glBindVertexArray(static_cast<GLuint>(vao));
  glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));
  glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
  auto setEnabled = [](GLenum capability, GLboolean on) { on ? glEnable(capability) : glDisable(capability); };
  setEnabled(GL_BLEND, blend);
  setEnabled(GL_SCISSOR_TEST, scissor);
  setEnabled(GL_DEPTH_TEST, depthTest);
  setEnabled(GL_CULL_FACE, cull);
  setEnabled(GL_MULTISAMPLE, multisample);
  setEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE, alphaToCoverage);
  glDepthMask(depthMask);
  glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
  glBlendFuncSeparate(static_cast<GLenum>(blendFunc[0]), static_cast<GLenum>(blendFunc[1]),
                      static_cast<GLenum>(blendFunc[2]), static_cast<GLenum>(blendFunc[3]));
  glBlendEquationSeparate(static_cast<GLenum>(blendEquation[0]), static_cast<GLenum>(blendEquation[1]));
  glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(renderbuffer));
  glDepthFunc(static_cast<GLenum>(depthFunc));
  glCullFace(static_cast<GLenum>(cullFace));
}

bool MaterialPreview::draw(ResourceSystem &resources, uint32_t materialHandle, Entry &entry) {
  if (!entry.texture) {
    glGenTextures(1, &entry.texture);
    glBindTexture(GL_TEXTURE_2D, entry.texture);
    const int levels = static_cast<int>(std::log2(kSize)) + 1;
    for (int level = 0, size = kSize; level < levels; ++level, size = std::max(1, size / 2))
      glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, entry.texture, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depth);
  const GLenum colorTarget = GL_COLOR_ATTACHMENT0;
  glDrawBuffers(1, &colorTarget);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    // Not drawn: no picture (rather than whatever the new texture held), tried again next frame
    glDeleteTextures(1, &entry.texture);
    entry.texture = 0;
    return false;
  }

  const Material &material = resources.getMaterial(materialHandle);
  const bool blending = material.getAlphaMode() == AlphaMode::Blend;
  glViewport(0, 0, kSize, kSize);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);
  glDepthMask(GL_TRUE);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  glEnable(GL_CULL_FACE);
  glCullFace(GL_BACK);
  if (blending) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  } else {
    glDisable(GL_BLEND);
  }
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  const glm::vec3 eye(0.0f, 0.35f, 3.1f);
  const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::mat4 projection = glm::perspective(glm::radians(40.0f), 1.0f, 0.1f, 10.0f);
  // A custom shader's variant when it compiles here, else the plain preview (the material's own values)
  const CustomShader *custom =
      material.getShaderPath().empty() ? nullptr : resources.findCustomShader(material.getShaderPath());
  Shader *variant = custom ? customVariant(resources, material.getShaderPath()) : nullptr;
  Shader &shader = variant ? *variant : *m_shader;
  shader.use();
  shader.setMat4("viewProjection", projection * view);
  shader.setVec3("viewPos", eye);
  auto texture = [this](GLuint id) { return id ? id : m_white; };
  shader.setTex("diffuseMap", texture(material.getDiffuse()), 0, GL_TEXTURE_2D, false);
  shader.setTex("metallicRoughnessMap", texture(material.getMetallicRoughness()), 1, GL_TEXTURE_2D, false);
  shader.setTex("normalMap", texture(material.getNormal()), 2, GL_TEXTURE_2D, false);
  shader.setTex("occlusionMap", texture(material.getOcclusion()), 3, GL_TEXTURE_2D, false);
  shader.setTex("emissionMap", texture(material.getEmission()), 4, GL_TEXTURE_2D, false);
  shader.setInt("useNormalMap", material.getNormal() != 0 ? 1 : 0);
  shader.setInt("useSolidDiffuseColor", material.hasDiffuseTexture() ? 0 : 1);
  shader.setVec3("solidDiffuseColor", material.getDiffuseColor());
  shader.setVec4("baseColorFactor", material.getBaseColorFactor());
  shader.setFloat("metallicFactor", material.getMetallic());
  shader.setFloat("roughnessFactor", material.getRoughness());
  shader.setFloat("occlusionStrength", material.getOcclusionStrength());
  shader.setVec3("emissionColor", material.getEmissionColor());
  shader.setFloat("emissionStrength", material.getEmissionStrength());
  shader.setInt("unlit", material.isUnlit() ? 1 : 0);
  shader.setFloat("alphaCutoff", material.getAlphaMode() == AlphaMode::Mask ? material.getAlphaCutoff() : -1.0f);
  shader.setInt("blend", blending ? 1 : 0);
  if (variant) {
    shader.setFloat("time", static_cast<float>(SDL_GetTicksNS() % 3600000000000ull) * 1e-9f);
    int unit = kFirstCustomUnit;
    for (const ShaderParamDecl &decl : custom->code.params) {
      const auto found = material.getShaderParams().find(decl.name);
      const ShaderParam *param = found == material.getShaderParams().end() ? nullptr : &found->second;
      const glm::vec4 value = param ? shaderValueAsVec4(param->value) : decl.defaultValue;
      switch (decl.type) {
      case ShaderParamType::Float:
        shader.setFloat(decl.name, value.x);
        break;
      case ShaderParamType::Vec2:
        shader.setVec2(decl.name, glm::vec2(value));
        break;
      case ShaderParamType::Vec3:
        shader.setVec3(decl.name, glm::vec3(value));
        break;
      case ShaderParamType::Vec4:
        shader.setVec4(decl.name, value);
        break;
      case ShaderParamType::Texture:
        if (unit < kUnits)
          shader.setTex(decl.name, param && param->texture ? param->texture : m_white, unit++, GL_TEXTURE_2D, false);
        break;
      }
    }
  }
  glBindVertexArray(m_vao);
  glDrawElements(GL_TRIANGLES, m_indexCount, GL_UNSIGNED_INT, nullptr);

  glBindTexture(GL_TEXTURE_2D, entry.texture);
  glGenerateMipmap(GL_TEXTURE_2D);
  ++m_drawCount;
  return true;
}

void MaterialPreview::forgetOld() {
  for (auto it = m_entries.begin(); it != m_entries.end();) {
    if (it->second.wantedFrame + kForgetFrames < m_frame) {
      if (it->second.texture)
        glDeleteTextures(1, &it->second.texture);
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
    if (oldest->second.texture)
      glDeleteTextures(1, &oldest->second.texture);
    m_entries.erase(oldest);
  }
}
