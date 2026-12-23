#pragma once
// Screen-space reflections (SSR): traces each glossy opaque pixel's reflection ray through the prepass depth buffer
// and reads the reflected radiance from the previous frame's resolved HDR color (reprojected by the camera's motion).
// Runs after the depth prepass and before the lit passes, so the lit shader can blend SSR into environmentLight().

#include "components/ssrSettings.h"
#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include <cstdint>
#include <glm/glm.hpp>

class Ssr {
public:
  struct Inputs {
    gpu::Texture depth, surface; // the prepass', at the render size
    gpu::Texture previousColor;  // the last frame's HDR scene (or TAA's gathered picture)
    uint32_t sceneGeneration = 0;
    int camera = -1;
    int frame = 0; // TAA frame counter when TAA is on, 0 otherwise
    float nearPlane = 0.1f;
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};           // drawn projection (jittered when TAA is on)
    glm::mat4 unjitteredProjection{1.0f}; // unjittered projection for previous-frame reprojection
  };

  // Traces SSR (at half or full resolution) and brings it to the render size with a depth-aware upsample.
  void compute(const Inputs &inputs, const SsrSettings &settings);
  // Draws the SSR result alone (rgb * confidence) in the open pass.
  void drawDebug();
  // Drops temporal history so the next frame produces confidence 0 (probe fallback) before rebuilding.
  void invalidateHistory() { m_hasHistory = false; }
  bool hasHistory() const { return m_hasHistory; }
  // The upsampled SSR result at the render size (RGBA16F: rgb radiance, a confidence), none before the first compute
  gpu::Texture texture() const { return m_final; }
  // Copies the opaque scene's color, for transparent surfaces to reflect and refract while they are drawn into it.
  // Outside a pass.
  gpu::Texture copyOpaqueColor(gpu::Texture scene);
  void releaseOpaqueCopy() { m_opaqueCopy.reset(); }
  // For a frame without reflections: frees what they take, and forgets the last ones
  void releaseReflections() {
    m_raw.reset();
    m_rawDepth.reset();
    m_final.reset();
    m_hasHistory = false;
  }
  // Compiles its shaders ahead of the first compute
  void ensureShaders();
  void shutdown() { *this = Ssr(); }

private:
  bool m_hasHistory = false;
  int m_camera = -1;
  uint32_t m_sceneGeneration = 0;
  glm::mat4 m_prevViewProjection{1.0f};
  gpu::OwnedTexture m_raw;      // RGBA16F, as traced
  gpu::OwnedTexture m_rawDepth; // the view depth and roughness of each of its pixels
  gpu::OwnedTexture m_final;    // RGBA16F, upsampled to the render size
  gpu::OwnedTexture m_opaqueCopy;
  Shader m_trace, m_upsample, m_debug;
};
