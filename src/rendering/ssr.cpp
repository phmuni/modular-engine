// Screen-space reflections pass and depth-aware upsample (see ssr.h).

#include "rendering/ssr.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "foundation/core/profiler.h"
#include <algorithm>

namespace {
constexpr const char *kFullscreenVertex = "../assets/shaders/fullscreen.vert";
constexpr const char *kTraceFragment = "../assets/shaders/ssr.frag";
constexpr const char *kUpsampleFragment = "../assets/shaders/ssrUpsample.frag";
constexpr const char *kDebugFragment = "../assets/shaders/ssrDebug.frag";

GLuint createTarget(GLenum internalFormat, GLenum format, GLenum type, int width, int height, GLenum filter) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, type, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return texture;
}

GLuint createColorFramebuffer(GLuint texture) {
  GLuint framebuffer = 0;
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    LOG_E("[Ssr] A color target is incomplete");
  return framebuffer;
}

// Fullscreen passes run without depth, culling or blending, filled even in wireframe mode
struct PassState {
  GLint polygonMode[2] = {GL_FILL, GL_FILL};
  GLboolean depthTest, cullFace, blend;
  GLint framebuffer = 0;
  GLint viewport[4] = {};
  PassState() {
    glGetIntegerv(GL_POLYGON_MODE, polygonMode);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
    glGetIntegerv(GL_VIEWPORT, viewport);
    depthTest = glIsEnabled(GL_DEPTH_TEST);
    cullFace = glIsEnabled(GL_CULL_FACE);
    blend = glIsEnabled(GL_BLEND);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
  }
  ~PassState() {
    glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));
    if (depthTest)
      glEnable(GL_DEPTH_TEST);
    if (cullFace)
      glEnable(GL_CULL_FACE);
    if (blend)
      glEnable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  }
};
} // namespace

void Ssr::ensureResources() {
  if (m_shadersFailed || (m_traceShader && m_upsampleShader && m_debugShader))
    return;
  const std::string vertex = EngineConfig::resolvePath(kFullscreenVertex);
  m_traceShader.emplace(vertex, EngineConfig::resolvePath(kTraceFragment));
  m_upsampleShader.emplace(vertex, EngineConfig::resolvePath(kUpsampleFragment));
  m_debugShader.emplace(vertex, EngineConfig::resolvePath(kDebugFragment));
  if (m_traceShader->getShaderID() == 0 || m_upsampleShader->getShaderID() == 0 ||
      m_debugShader->getShaderID() == 0) {
    LOG_E("[Ssr] Failed to compile SSR shaders; SSR disabled");
    m_traceShader.reset();
    m_upsampleShader.reset();
    m_debugShader.reset();
    m_shadersFailed = true;
    return;
  }
  glGenVertexArrays(1, &m_vao);
}

void Ssr::releaseTargets() {
  if (m_rawFBO)
    glDeleteFramebuffers(1, &m_rawFBO);
  if (m_finalFBO)
    glDeleteFramebuffers(1, &m_finalFBO);
  if (m_raw)
    glDeleteTextures(1, &m_raw);
  if (m_rawDepth)
    glDeleteTextures(1, &m_rawDepth);
  if (m_final)
    glDeleteTextures(1, &m_final);
  m_rawFBO = m_finalFBO = m_raw = m_rawDepth = m_final = 0;
  m_width = m_height = 0;
}

void Ssr::resizeTargets(int width, int height, bool half) {
  width = std::max(width, 1);
  height = std::max(height, 1);
  if (width != m_width || height != m_height || !m_final) {
    releaseTargets();
    m_width = width;
    m_height = height;
    m_final = createTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height, GL_NEAREST);
    m_finalFBO = createColorFramebuffer(m_final);
    m_raw = 0;
  }
  if (!m_raw || half != m_rawHalf) {
    if (m_rawFBO)
      glDeleteFramebuffers(1, &m_rawFBO);
    if (m_raw)
      glDeleteTextures(1, &m_raw);
    if (m_rawDepth)
      glDeleteTextures(1, &m_rawDepth);
    m_rawHalf = half;
    const int rawWidth = half ? std::max(width / 2, 1) : width;
    const int rawHeight = half ? std::max(height / 2, 1) : height;
    m_raw = createTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, rawWidth, rawHeight, GL_NEAREST);
    m_rawDepth = createTarget(GL_RG16F, GL_RG, GL_FLOAT, rawWidth, rawHeight, GL_NEAREST);
    m_rawFBO = createColorFramebuffer(m_raw);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_rawDepth, 0);
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      LOG_E("[Ssr] The raw SSR target is incomplete");
  }
}

void Ssr::compute(const Inputs &inputs, const SsrSettings &requested) {
  if (!inputs.depthTexture || !inputs.surfaceTexture)
    return;
  ensureResources();
  if (m_shadersFailed || !m_traceShader || !m_upsampleShader)
    return;
  const SsrSettings settings = requested.clamped();
  const bool half = settings.halfResolution;
  const int width = std::max(inputs.width, 1);
  const int height = std::max(inputs.height, 1);

  const bool historyValid = m_hasHistory && inputs.prevColorTexture != 0 && inputs.camera == m_camera &&
                            width == m_width && height == m_height && inputs.sceneGeneration == m_sceneGeneration;

  PassState state;
  resizeTargets(width, height, half);

  const int scale = half ? 2 : 1;
  const int rawWidth = half ? std::max(m_width / 2, 1) : m_width;
  const int rawHeight = half ? std::max(m_height / 2, 1) : m_height;
  const glm::vec4 projInfo(1.0f / inputs.projection[0][0], 1.0f / inputs.projection[1][1], inputs.projection[2][2],
                           inputs.projection[3][2]);
  const glm::vec2 projShift(inputs.projection[2][0], inputs.projection[2][1]);
  // Computed in doubles so camera motion far from the world origin stays accurate
  const glm::mat4 viewToPrevClip =
      historyValid ? glm::mat4(glm::dmat4(m_prevViewProjection) * glm::inverse(glm::dmat4(inputs.view)))
                   : glm::mat4(1.0f);

  glBindVertexArray(m_vao);

  {
    PROFILE_GPU("ssr");
    glBindFramebuffer(GL_FRAMEBUFFER, m_rawFBO);
    glViewport(0, 0, rawWidth, rawHeight);
    m_traceShader->use();
    m_traceShader->setTex("depthTexture", inputs.depthTexture, 0);
    m_traceShader->setTex("surfaceTexture", inputs.surfaceTexture, 1);
    m_traceShader->setTex("prevColorTexture", inputs.prevColorTexture, 2);
    m_traceShader->setMat4("projection", inputs.projection);
    m_traceShader->setVec4("projInfo", projInfo);
    m_traceShader->setVec2("projShift", projShift);
    m_traceShader->setMat4("viewToPrevClip", viewToPrevClip);
    m_traceShader->setInt("hasHistory", historyValid ? 1 : 0);
    m_traceShader->setInt("depthScale", scale);
    m_traceShader->setInt("maxSteps", ssrStepCount(settings.quality));
    m_traceShader->setFloat("maxDistance", settings.maxDistance);
    m_traceShader->setFloat("thickness", settings.thickness);
    m_traceShader->setFloat("maxRoughness", settings.maxRoughness);
    m_traceShader->setFloat("intensity", settings.intensity);
    m_traceShader->setFloat("nearPlane", std::max(inputs.nearPlane, 0.01f));
    m_traceShader->setInt("frame", inputs.frame);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }

  {
    PROFILE_GPU("ssr upsample");
    glBindFramebuffer(GL_FRAMEBUFFER, m_finalFBO);
    glViewport(0, 0, m_width, m_height);
    m_upsampleShader->use();
    m_upsampleShader->setTex("ssrTexture", m_raw, 0);
    m_upsampleShader->setTex("viewDepthTexture", m_rawDepth, 1);
    m_upsampleShader->setTex("depthTexture", inputs.depthTexture, 2);
    m_upsampleShader->setVec4("projInfo", projInfo);
    m_upsampleShader->setInt("depthScale", scale);
    m_upsampleShader->setFloat("maxRoughness", settings.maxRoughness);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }

  glBindVertexArray(0);

  m_prevViewProjection = inputs.unjitteredProjection * inputs.view;
  m_camera = inputs.camera;
  m_sceneGeneration = inputs.sceneGeneration;
  m_hasHistory = true;
}

void Ssr::drawDebug() {
  if (!m_final || !m_debugShader)
    return;
  PassState state;
  glBindVertexArray(m_vao);
  m_debugShader->use();
  m_debugShader->setTex("ssrTexture", m_final, 0);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBindVertexArray(0);
}

void Ssr::releaseOpaqueCopy() {
  if (m_opaqueCopyFBO)
    glDeleteFramebuffers(1, &m_opaqueCopyFBO);
  if (m_opaqueCopy)
    glDeleteTextures(1, &m_opaqueCopy);
  m_opaqueCopyFBO = m_opaqueCopy = 0;
  m_opaqueCopyWidth = m_opaqueCopyHeight = 0;
}

GLuint Ssr::copyOpaqueColor(GLuint readFBO, int width, int height) {
  width = std::max(width, 1);
  height = std::max(height, 1);
  PROFILE_GPU("opaque copy");
  GLint prevRead = 0, prevDraw = 0;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glDisable(GL_SCISSOR_TEST);

  if (width != m_opaqueCopyWidth || height != m_opaqueCopyHeight || !m_opaqueCopy) {
    releaseOpaqueCopy();
    m_opaqueCopyWidth = width;
    m_opaqueCopyHeight = height;
    m_opaqueCopy = createTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height, GL_LINEAR);
    m_opaqueCopyFBO = createColorFramebuffer(m_opaqueCopy);
  }

  glBindFramebuffer(GL_READ_FRAMEBUFFER, readFBO);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_opaqueCopyFBO);
  glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

  glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevRead));
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
  if (scissor)
    glEnable(GL_SCISSOR_TEST);
  return m_opaqueCopy;
}

void Ssr::shutdown() {
  releaseTargets();
  releaseOpaqueCopy();
  if (m_vao)
    glDeleteVertexArrays(1, &m_vao);
  m_vao = 0;
  m_hasHistory = false;
  m_shadersFailed = false;
  m_camera = -1;
  m_sceneGeneration = 0;
  m_traceShader.reset();
  m_upsampleShader.reset();
  m_debugShader.reset();
}
