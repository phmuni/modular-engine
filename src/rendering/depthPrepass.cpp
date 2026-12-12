// Depth prepass target (see depthPrepass.h).

#include "rendering/depthPrepass.h"
#include "foundation/core/logger.h"
#include <algorithm>

namespace {
GLuint createTexture(GLenum internalFormat, GLenum format, GLenum type, int width, int height) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, type, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return texture;
}
} // namespace

void DepthPrepass::attachSurface() {
  if (m_surface || !m_fbo)
    return;
  m_surface = createTexture(GL_RGBA16F, GL_RGBA, GL_FLOAT, m_width, m_height);
  glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_surface, 0);
  const GLenum buffers[] = {GL_NONE, GL_COLOR_ATTACHMENT1};
  glDrawBuffers(2, buffers);
  glReadBuffer(GL_NONE);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    LOG_E("[DepthPrepass] The prepass target with surface attachment is incomplete");
}

void DepthPrepass::releaseSurface() {
  if (!m_surface)
    return;
  if (m_fbo) {
    GLint previous = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
  }
  glDeleteTextures(1, &m_surface);
  m_surface = 0;
}

void DepthPrepass::begin(int width, int height, bool withSurface) {
  width = std::max(width, 1);
  height = std::max(height, 1);
  if (width != m_width || height != m_height || !m_depth) {
    shutdown();
    m_width = width;
    m_height = height;
    m_depth = createTexture(GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, width, height);
    glGenFramebuffers(1, &m_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_depth, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      LOG_E("[DepthPrepass] The depth target is incomplete");
  }
  if (withSurface)
    attachSurface();
  else
    releaseSurface();

  glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
  glViewport(0, 0, m_width, m_height);
  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_TRUE);
  glDepthFunc(GL_LESS);
  glClear(GL_DEPTH_BUFFER_BIT);
  if (withSurface) {
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const GLfloat zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glClearBufferfv(GL_COLOR, 1, zero);
  }
}

void DepthPrepass::shutdown() {
  if (m_fbo)
    glDeleteFramebuffers(1, &m_fbo);
  if (m_depth)
    glDeleteTextures(1, &m_depth);
  if (m_surface)
    glDeleteTextures(1, &m_surface);
  m_fbo = m_depth = m_surface = 0;
  m_width = m_height = 0;
}
