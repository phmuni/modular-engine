// Temporal antialiasing (see taa.h).

#include "rendering/taa.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int kMinShifts = 8;
constexpr int kMaxShifts = 64;
constexpr float kStill = 10000.0f; // in the picture of what moved: nothing did

// The Halton sequence: numbers from 0 to 1 that stay evenly spread however many are taken
float halton(int index, int base) {
  float result = 0.0f, share = 1.0f;
  for (; index > 0; index /= base) {
    share /= static_cast<float>(base);
    result += share * static_cast<float>(index % base);
  }
  return result;
}

GLuint createTarget(GLenum format, GLenum components, GLenum filter, int width, int height, GLuint &framebuffer) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, components, GL_FLOAT, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    LOG_E("[Taa] A target is incomplete");
  return texture;
}

GLuint createDepthTarget(int width, int height, GLuint &framebuffer) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, texture, 0);
  glDrawBuffer(GL_NONE);
  glReadBuffer(GL_NONE);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    LOG_E("[Taa] The previous-depth target is incomplete");
  return texture;
}
} // namespace

glm::mat4 Taa::begin(const glm::mat4 &view, const glm::mat4 &projection, int renderWidth, int renderHeight,
                     int displayWidth, int displayHeight, int camera) {
  renderWidth = std::max(renderWidth, 1);
  renderHeight = std::max(renderHeight, 1);
  displayWidth = std::max(displayWidth, 1);
  displayHeight = std::max(displayHeight, 1);
  const bool upscaling = renderWidth < displayWidth || renderHeight < displayHeight;
  const int historyWidth = upscaling ? displayWidth : renderWidth;
  const int historyHeight = upscaling ? displayHeight : renderHeight;
  m_upscaling = upscaling;

  if (!m_resolveShader) {
    m_resolveShader.emplace(EngineConfig::resolvePath("../assets/shaders/fullscreen.vert"),
                            EngineConfig::resolvePath("../assets/shaders/taa.frag"));
    m_motionShader.emplace(EngineConfig::resolvePath("../assets/shaders/motion.vert"),
                           EngineConfig::resolvePath("../assets/shaders/motion.frag"));
  }
  const bool resizeHistory = historyWidth != m_historyWidth || historyHeight != m_historyHeight;
  const bool resizeRender = renderWidth != m_renderWidth || renderHeight != m_renderHeight;
  if (resizeHistory || resizeRender) {
    GLint previous = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
    if (resizeHistory) {
      if (m_hasHistory)
        ++m_historyResets;
      releaseHistoryTargets();
      m_historyWidth = historyWidth;
      m_historyHeight = historyHeight;
      for (int i = 0; i < 2; ++i)
        m_color[i] = createTarget(GL_RGBA16F, GL_RGBA, GL_LINEAR, historyWidth, historyHeight, m_colorFBO[i]);
    }
    if (resizeRender) {
      releaseRenderTargets();
      m_renderWidth = renderWidth;
      m_renderHeight = renderHeight;
      m_motion = createTarget(GL_RG16F, GL_RG, GL_NEAREST, renderWidth, renderHeight, m_motionFBO);
      m_prevDepth = createDepthTarget(renderWidth, renderHeight, m_prevDepthFBO);
      glGenFramebuffers(1, &m_depthReadFBO);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
  }
  if (camera != m_camera) {
    if (m_hasHistory)
      ++m_historyResets;
    m_hasHistory = false;
    m_hasPrevDepth = false;
  }
  m_camera = camera;
  ++m_frame;

  const float scaleX = static_cast<float>(renderWidth) / static_cast<float>(historyWidth);
  const float scaleY = static_cast<float>(renderHeight) / static_cast<float>(historyHeight);
  const int phases = upscaling
                         ? std::clamp(static_cast<int>(std::ceil(static_cast<float>(kMinShifts) / (scaleX * scaleY))),
                                      kMinShifts, kMaxShifts)
                         : kMinShifts;
  const int step = m_frame % phases + 1;
  m_shift = glm::vec2(halton(step, 2), halton(step, 3)) - 0.5f;
  glm::mat4 drawn = projection;
  // A perspective divides by -z, so what this adds to x and y comes out as the same share of the picture at any depth
  drawn[2][0] -= m_shift.x * 2.0f / static_cast<float>(renderWidth);
  drawn[2][1] -= m_shift.y * 2.0f / static_cast<float>(renderHeight);
  m_projection = drawn;
  m_beforeProjection = m_nextBeforeProjection;
  m_nextBeforeProjection = drawn;
  m_viewProjection = projection * view;
  m_drawnViewProjection = drawn * view;
  m_beforeViewProjection = m_nextBefore;
  m_nextBefore = m_viewProjection;
  return drawn;
}

void Taa::beginMotion(GLuint sceneDepth) {
  glBindFramebuffer(GL_FRAMEBUFFER, m_motionFBO);
  glViewport(0, 0, m_renderWidth, m_renderHeight);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  const GLfloat still[4] = {kStill, kStill, 0.0f, 0.0f};
  glClearBufferfv(GL_COLOR, 0, still);
  configureMotionShader(*m_motionShader, sceneDepth, 0.0f, 0.0f);
}

void Taa::configureMotionShader(Shader &shader, GLuint sceneDepth, float nowTime, float beforeTime) const {
  shader.use();
  shader.setTex("depthTexture", sceneDepth, 0);
  shader.setVec4("projInfo", glm::vec4(1.0f / m_projection[0][0], 1.0f / m_projection[1][1], m_projection[2][2],
                                       m_projection[3][2]));
  shader.setMat4("drawnViewProjection", m_drawnViewProjection);
  shader.setMat4("viewProjection", m_viewProjection);
  shader.setMat4("beforeViewProjection", m_beforeViewProjection);
  shader.setFloat("nowTime", nowTime);
  shader.setFloat("beforeTime", beforeTime);
}

JointBuffer &Taa::beforeJoints() {
  if (!m_beforeJoints) {
    m_beforeJoints.emplace(kBeforeJointBufferUnit);
    m_beforeJoints->init();
  }
  return *m_beforeJoints;
}

GLuint Taa::resolve(GLuint sceneColor, GLuint sceneDepth, GLuint emptyVao) {
  const int target = 1 - m_latest;
  GLint polygonMode[2] = {GL_FILL, GL_FILL};
  glGetIntegerv(GL_POLYGON_MODE, polygonMode);
  const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST), cullFace = glIsEnabled(GL_CULL_FACE),
                  blend = glIsEnabled(GL_BLEND);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);

  glBindFramebuffer(GL_FRAMEBUFFER, m_colorFBO[target]);
  glViewport(0, 0, m_historyWidth, m_historyHeight);
  m_resolveShader->use();
  m_resolveShader->setTex("sceneTexture", sceneColor, 0);
  m_resolveShader->setTex("depthTexture", sceneDepth, 1);
  m_resolveShader->setTex("motionTexture", m_motion, 2);
  m_resolveShader->setTex("historyTexture", m_color[m_latest], 3);
  m_resolveShader->setTex("prevDepthTexture", m_prevDepth, 4);
  m_resolveShader->setInt("hasHistory", m_hasHistory ? 1 : 0);
  m_resolveShader->setInt("hasPrevDepth", m_hasPrevDepth ? 1 : 0);
  m_resolveShader->setVec4("projInfo", glm::vec4(1.0f / m_projection[0][0], 1.0f / m_projection[1][1],
                                                 m_projection[2][2], m_projection[3][2]));
  m_resolveShader->setVec4("beforeProjInfo", glm::vec4(1.0f / m_beforeProjection[0][0], 1.0f / m_beforeProjection[1][1],
                                                       m_beforeProjection[2][2], m_beforeProjection[3][2]));
  // In doubles: far from the world's origin the inverse loses too much of what is a difference between frames
  m_resolveShader->setMat4(
      "reproject", glm::mat4(glm::dmat4(m_beforeViewProjection) * glm::inverse(glm::dmat4(m_drawnViewProjection))));
  m_resolveShader->setVec2("shift", m_shift);
  glBindVertexArray(emptyVao);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBindVertexArray(0);

  // Copy this frame's depth for next frame's disocclusion check (direct 24-bit depth blit, no extra shader pass)
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  if (scissor)
    glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, m_depthReadFBO);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sceneDepth, 0);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_prevDepthFBO);
  glBlitFramebuffer(0, 0, m_renderWidth, m_renderHeight, 0, 0, m_renderWidth, m_renderHeight, GL_DEPTH_BUFFER_BIT,
                    GL_NEAREST);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  if (scissor)
    glEnable(GL_SCISSOR_TEST);

  glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));
  if (depthTest)
    glEnable(GL_DEPTH_TEST);
  if (cullFace)
    glEnable(GL_CULL_FACE);
  if (blend)
    glEnable(GL_BLEND);
  m_latest = target;
  m_hasHistory = true;
  m_hasPrevDepth = true;
  return m_color[target];
}

void Taa::releaseHistoryTargets() {
  for (int i = 0; i < 2; ++i) {
    if (m_colorFBO[i])
      glDeleteFramebuffers(1, &m_colorFBO[i]);
    if (m_color[i])
      glDeleteTextures(1, &m_color[i]);
    m_color[i] = m_colorFBO[i] = 0;
  }
  m_historyWidth = m_historyHeight = 0;
  m_hasHistory = false;
}

void Taa::releaseRenderTargets() {
  if (m_motionFBO)
    glDeleteFramebuffers(1, &m_motionFBO);
  if (m_motion)
    glDeleteTextures(1, &m_motion);
  m_motion = m_motionFBO = 0;
  if (m_prevDepthFBO)
    glDeleteFramebuffers(1, &m_prevDepthFBO);
  if (m_depthReadFBO)
    glDeleteFramebuffers(1, &m_depthReadFBO);
  if (m_prevDepth)
    glDeleteTextures(1, &m_prevDepth);
  m_prevDepth = m_prevDepthFBO = m_depthReadFBO = 0;
  m_renderWidth = m_renderHeight = 0;
  m_hasPrevDepth = false;
}

void Taa::releaseTargets() {
  releaseHistoryTargets();
  releaseRenderTargets();
  m_upscaling = false;
}

void Taa::shutdown() {
  releaseTargets();
  if (m_beforeJoints)
    m_beforeJoints->shutdown();
  m_beforeJoints.reset();
  m_motionShader.reset();
  m_resolveShader.reset();
}
