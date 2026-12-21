#pragma once
// Screen-space ambient occlusion: how much each visible point is shut in by the geometry around it, which
// darkens the ambient and indirect light (never a direct light or emission) in creases, under objects and where they
// meet the floor.
//
// The scene's opaque geometry is drawn into a shared single-sample depth prepass target (DepthPrepass, see
// RenderSystem), so the AO needs nothing from the scene target and works whatever that target's sample count is.
// The AO is then computed from that depth (normals rebuilt from it) at half or full resolution, and blurred at that
// size by a depth-aware blur. The lit shader, which knows its own depth, brings it to the render size as it reads it.
// At half resolution no pass is of the full size, the depth prepass included (unless something else needs it whole):
// on a tile-based GPU a full-size pass costs a good part of a millisecond whatever it draws.
//
// There are two ways to compute it (AoMethod): SSAO, which counts how many points around are behind something, and GTAO,
// which measures how high the geometry around rises. Everything else is the same for both.

#include "rendering/resources/shader.h"
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <optional>
#include <string_view>

enum class SsaoQuality { Low, Medium, High };

// How many samples around each point a quality takes (the kernel the shader runs)
int ssaoSampleCount(SsaoQuality quality);
const char *ssaoQualityName(SsaoQuality quality);
// "low", "medium" or "high" (any case); nothing for another word
std::optional<SsaoQuality> ssaoQualityFromName(std::string_view name);

enum class AoMethod { Ssao, Gtao };
const char *aoMethodName(AoMethod method);
// "ssao" or "gtao" (any case); nothing for another word
std::optional<AoMethod> aoMethodFromName(std::string_view name);

struct SsaoSettings {
  float radius = 0.5f;    // how far from a point (world units) geometry can shade it
  float intensity = 1.0f; // the AO's power: 0 turns it off, 1 is the plain occlusion, more is darker
  SsaoQuality quality = SsaoQuality::Medium;
  AoMethod method = AoMethod::Ssao;
  bool halfResolution = true; // found, and its depth drawn, at half the render size: far cheaper

  static constexpr float kMinRadius = 0.05f;
  static constexpr float kMaxRadius = 10.0f;
  static constexpr float kMaxIntensity = 4.0f;
  // The same settings within their limits
  SsaoSettings clamped() const;
};

class Ssao {
public:
  // The size the AO is computed at for a render size: what the depth prepass may be drawn at, when it is only for it
  static glm::ivec2 sizeFor(int renderWidth, int renderHeight, const SsaoSettings &settings);
  // The AO for a width x height render, from the depth drawn into DepthPrepass (at that size, or at sizeFor's) by the
  // camera whose projection this is.
  // `frame` turns GTAO's pattern, for an image gathered over several frames (TAA); 0 keeps it still
  void compute(GLuint depthTexture, int depthWidth, int width, int height, const glm::mat4 &projection,
               const SsaoSettings &settings, int frame = 0);
  // Shows the AO alone (white where nothing occludes) in the bound target
  void drawDebug();
  // The AO (1 for unoccluded) in red and the distance along the view it was found at in green, at sizeFor's size
  // (0 before the first compute)
  GLuint texture() const { return m_final; }
  void shutdown();

private:
  int m_width = 0;
  int m_height = 0;
  GLuint m_raw = 0; // before the blur
  GLuint m_rawFBO = 0;
  GLuint m_final = 0;
  GLuint m_finalFBO = 0;
  GLuint m_noise = 0;
  GLuint m_vao = 0;
  std::optional<Shader> m_aoShader, m_gtaoShader, m_blurShader, m_debugShader;
  int m_kernelSamples = 0;
  glm::vec3 m_kernel[32];

  void ensureResources();
  void resizeTargets(int width, int height);
  void releaseTargets();
  void buildKernel(int samples);
};
