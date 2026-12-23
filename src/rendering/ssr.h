#pragma once
// Screen-space reflections (SSR): traces each glossy opaque pixel's reflection ray through the prepass depth buffer
// and reads the reflected radiance from the previous frame's resolved HDR color (reprojected by the camera's motion).
// Runs after the depth prepass and before the lit passes, so the lit shader can blend SSR into environmentLight().

#include "components/ssrSettings.h"
#include "rendering/resources/shader.h"
#include <cstdint>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <optional>

class Ssr {
public:
  struct Inputs {
    GLuint depthTexture = 0;     // full-res prepass depth
    GLuint surfaceTexture = 0;   // full-res prepass surface (RG oct normal, B roughness, A valid)
    GLuint prevColorTexture = 0; // previous frame's resolved HDR scene color (or TAA's gathered picture)
    uint32_t sceneGeneration = 0;
    int width = 0;
    int height = 0;
    int camera = -1;
    int frame = 0; // TAA frame counter when TAA is on, 0 otherwise
    float nearPlane = 0.1f;
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};           // drawn projection (jittered when TAA is on)
    glm::mat4 unjitteredProjection{1.0f}; // unjittered projection for previous-frame reprojection
  };

  // Traces SSR (at half or full resolution) and brings it to the render size with a depth-aware upsample.
  void compute(const Inputs &inputs, const SsrSettings &settings);
  // Draws the SSR result alone (rgb * confidence) into the bound framebuffer.
  void drawDebug();
  // Drops temporal history so the next frame produces confidence 0 (probe fallback) before rebuilding.
  void invalidateHistory() { m_hasHistory = false; }
  bool hasHistory() const { return m_hasHistory; }
  // The upsampled SSR result at the render size (RGBA16F: rgb radiance, a confidence), or 0 while off/uninitialized.
  GLuint texture() const { return m_final; }
  bool hasResources() const { return m_final != 0 || m_raw != 0; }
  // Copies the current HDR scene color (resolving MSAA if needed) into a single-sample RGBA16F texture at render size
  // for transparent SSR and refraction. Allocated lazily on first call.
  GLuint copyOpaqueColor(GLuint readFBO, int width, int height);
  GLuint opaqueColorTexture() const { return m_opaqueCopy; }
  void releaseOpaqueCopy();
  void shutdown();

private:
  int m_width = 0;
  int m_height = 0;
  bool m_rawHalf = true;
  bool m_hasHistory = false;
  bool m_shadersFailed = false;
  int m_camera = -1;
  uint32_t m_sceneGeneration = 0;
  glm::mat4 m_prevViewProjection{1.0f};

  GLuint m_raw = 0;      // RGBA16F raw trace output
  GLuint m_rawDepth = 0; // R32F view-space depth at each raw pixel
  GLuint m_rawFBO = 0;
  GLuint m_final = 0; // RGBA16F upsampled output at render size
  GLuint m_finalFBO = 0;
  GLuint m_opaqueCopy = 0; // RGBA16F copy of the opaque + sky + decal HDR scene for transparent SSR/refraction
  GLuint m_opaqueCopyFBO = 0;
  int m_opaqueCopyWidth = 0;
  int m_opaqueCopyHeight = 0;
  GLuint m_vao = 0;

  std::optional<Shader> m_traceShader;
  std::optional<Shader> m_upsampleShader;
  std::optional<Shader> m_debugShader;

  void ensureResources();
  void resizeTargets(int width, int height, bool half);
  void releaseTargets();
};
