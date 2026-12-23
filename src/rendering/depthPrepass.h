#pragma once
// Depth prepass target: a single-sample depth texture shared by SSAO, SSR and refraction, at the render size, or at the
// AO's (see ssao.h) when only that reads it.
//
// When SSR is off, only the depth texture is allocated (no color attachment), keeping the prepass identical to before.
// When SSR is on, a second attachment (RGBA16F at GL_COLOR_ATTACHMENT1) is added for view-space normals (octahedral-
// encoded in RG), roughness (B), and whether the surface may receive SSR (A: 1 for opaque lit surfaces, 0 for unlit).

#include <glad/glad.h>

class DepthPrepass {
public:
  // Binds the prepass framebuffer (creating or resizing targets to width x height) and clears it.
  // When `withSurface` is false, any existing surface attachment is released so no extra texture exists while SSR is
  // off.
  void begin(int width, int height, bool withSurface);
  // Releases the optional surface color attachment without disturbing the depth texture.
  void releaseSurface();
  void shutdown();

  GLuint depthTexture() const { return m_depth; }
  GLuint surfaceTexture() const { return m_surface; }
  int width() const { return m_width; }
  int height() const { return m_height; }

private:
  int m_width = 0;
  int m_height = 0;
  GLuint m_fbo = 0;
  GLuint m_depth = 0;
  GLuint m_surface = 0;

  void attachSurface();
};
