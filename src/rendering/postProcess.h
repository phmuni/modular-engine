#pragma once
// HDR rendering and its post-processing. Lit geometry renders into a floating-point target, so lighting can go past
// 1.0. resolveToDisplay tone maps it into a display target that shares its depth, where particles draw in display
// space (their colors and additive blending were tuned there); finish adds the bloom of the HDR scene onto the screen.
//
// Pipeline of a frame:
//   scene (multisampled when MSAA is on) -> resolve (glBlitFramebuffer: color into sceneColor, depth into sceneDepth)
//   -> tone map into the display target -> particles (display space) -> [FXAA] -> [FSR: EASU, RCAS] ->
//   composite with the bloom of the resolved HDR scene, onto the screen.
// The bloom is added after the upscale, at screen size: it is soft light that the sharpening should not touch.

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <vector>

class Shader;

class PostProcess {
public:
  struct Settings {
    bool bloom = true;
    float bloomStrength = 0.06f;
    float bloomThreshold = 1.0f;
    bool gammaCorrect = true; // tone map and encode for display; off for the old, non-linear look
    bool fxaa = false;
    bool drawnOver = true; // something (particles) draws over the tone mapped image, hidden behind the scene's depth
    bool fsr = false;      // EASU + RCAS instead of the linear stretch, when the render size is below the screen's
    float fsrSharpness = 0.2f; // RCAS, in stops (0 sharpest)
    float sharpening = 0.0f;   // of the tone mapped image, 0 to 1; not when FSR upscales, which sharpens by itself
  };
  // The fullscreen shaders finish() runs; the filters are only used when their setting is on
  struct Shaders {
    Shader *bloomDownsample = nullptr;
    Shader *bloomUpsample = nullptr;
    Shader *composite = nullptr;
    Shader *tonemap = nullptr;
    Shader *fxaa = nullptr;
    Shader *easu = nullptr;
    Shader *rcas = nullptr;
  };

  // (Re)creates the targets: the scene, depth and bloom at width x height (the render size), and the final pass onto
  // the screen at displayWidth x displayHeight, which is only different when the render scale is not 1. Cheap when
  // neither size nor the sample count has changed. `samples` is the MSAA sample count (0 or 1 for none), clamped to
  // what the GPU offers; samples() tells what was used.
  void resize(int width, int height, int displayWidth, int displayHeight, int samples);
  // Where the final pass draws on the screen (framebuffer 0): the lower-left corner of the displayWidth x
  // displayHeight rectangle, in pixels. 0, 0 for the whole window.
  void setOutputOrigin(int x, int y) {
    m_outputX = x;
    m_outputY = y;
  }
  // The most samples the GPU's multisampled color and depth buffers take (0 if none); needs a current context
  static int maxSamples();
  // The MSAA sample count in use (0: the scene renders single-sampled)
  int samples() const { return m_samples; }
  // Binds the HDR target and clears it to `clearColor` (linear); the lit passes draw into it
  void beginScene(const glm::vec3 &clearColor);
  // Resolves MSAA (when on), then tone maps the HDR scene into the display target and binds it, depth included, for
  // the passes that follow; with nothing to draw over it (Settings::drawnOver) finish does that instead, and the depth
  // is not resolved
  void resolveToDisplay(Shader &tonemap, const Settings &settings);
  // Only the first part of that: what passes over the HDR scene (fog, temporal antialiasing) call before it
  void resolveSamples(bool depth);
  // The HDR scene's color alone, resolved, to draw over it what reads its depth (sceneDepthTexture)
  GLuint sceneColorFramebuffer();
  // What to show in place of the HDR scene (RGBA16F), optionally at display size (TAAU), until the next beginScene
  void replaceScene(GLuint color, int width = 0, int height = 0) {
    m_shown = color;
    m_shownWidth = width > 0 ? width : m_width;
    m_shownHeight = height > 0 ? height : m_height;
  }
  GLuint emptyVao() const { return m_emptyVAO; }
  // The framebuffer the scene draws into (0 before resize): passes that bind their own targets come back to it
  // (the multisampled one while MSAA is on)
  GLuint sceneFramebuffer() const { return m_renderFBO ? m_renderFBO : m_sceneFBO; }
  // The single-sample, resolved HDR scene color (RGBA16F) and depth (DEPTH_COMPONENT24, GL_NEAREST, no compare mode),
  // valid from resolveToDisplay() on (with MSAA the depth only under Settings::drawnOver), at the render size. Passes
  // that sample the scene or its depth (SSAO...) read these, never the multisampled buffers. 0 before resize().
  GLuint sceneColorTexture() const { return m_shown ? m_shown : m_sceneColor; }
  GLuint sceneDepthTexture() const { return m_sceneDepth; }
  // Incremented whenever the scene color target is recreated (resize, MSAA change), so temporal passes drop history
  uint32_t sceneColorGeneration() const { return m_sceneGeneration; }
  // Bloom of the HDR scene and the display image's filters (FXAA, FSR), composed onto the screen (framebuffer 0)
  void finish(const Shaders &shaders, const Settings &settings);
  // Binds the display target (render size, or display size when TAAU replaced the scene), where the tone mapped image
  // is
  void bindDisplay() {
    if (m_usedUpscaledDisplay) {
      glBindFramebuffer(GL_FRAMEBUFFER, m_upscaledDisplayFBO);
      glViewport(0, 0, m_displayWidth, m_displayHeight);
    } else {
      glBindFramebuffer(GL_FRAMEBUFFER, m_displayFBO);
      glViewport(0, 0, m_width, m_height);
    }
  }
  void shutdown();

private:
  struct BloomLevel {
    GLuint texture = 0;
    int width = 0;
    int height = 0;
  };

  int m_width = 0;
  int m_height = 0;
  int m_displayWidth = 0; // the screen's pixels, which the final pass fills
  int m_displayHeight = 0;
  int m_outputX = 0; // where the final pass draws on the screen, from its lower-left corner
  int m_outputY = 0;
  int m_samples = 0;
  uint32_t m_sceneGeneration = 0;
  // Single-sample scene: the target itself without MSAA, the resolve target with it
  GLuint m_sceneFBO = 0;
  GLuint m_sceneColor = 0;
  GLuint m_shown = 0; // see replaceScene
  int m_shownWidth = 0, m_shownHeight = 0;
  GLuint m_sceneColorFBO = 0;                            // with no depth; made when first asked for
  bool m_resolvedColor = false, m_resolvedDepth = false; // this frame's samples were
  GLuint m_sceneDepth = 0;                               // a texture, so later passes can sample it
  // With MSAA: the multisampled buffers the lit passes draw into
  GLuint m_renderFBO = 0;
  GLuint m_renderColor = 0;
  GLuint m_renderDepth = 0;
  GLuint m_displayFBO = 0;
  GLuint m_displayColor = 0; // 8-bit, display values; shares m_sceneDepth
  // Display-sized target used lazily when TAAU replaced the scene and particles/FXAA/debug need a display target
  GLuint m_upscaledDisplayFBO = 0;
  GLuint m_upscaledDisplayColor = 0;
  GLuint m_upscaledDisplayDepth = 0;
  int m_upscaledDisplayWidth = 0, m_upscaledDisplayHeight = 0;
  bool m_usedUpscaledDisplay = false;
  // Filters' targets, made when first needed: FXAA at the scene size, EASU and RCAS at the screen's
  struct FilterTarget {
    GLuint fbo = 0;
    GLuint texture = 0;
    int width = 0;
    int height = 0;
  };
  FilterTarget m_fxaaTarget, m_upscaleTarget, m_sharpenTarget;
  GLuint m_bloomFBO = 0;
  std::vector<BloomLevel> m_bloom; // half size, quarter size...
  int m_bloomWidth = 0, m_bloomHeight = 0;
  GLuint m_emptyVAO = 0; // the fullscreen triangle has no vertex data, but core OpenGL needs a VAO

  int sceneWidth() const { return m_shown ? m_shownWidth : m_width; }
  int sceneHeight() const { return m_shown ? m_shownHeight : m_height; }
  bool sceneIsDisplaySized() const {
    return m_shown && m_shownWidth == m_displayWidth && m_shownHeight == m_displayHeight &&
           (m_width != m_displayWidth || m_height != m_displayHeight);
  }
  void release();
  void releaseScreenTargets();
  void ensureBloomLevels(int width, int height);
  void releaseBloomLevels();
  void ensureUpscaledDisplayTarget();
  void releaseUpscaledDisplayTarget();
  void ensureFilterTarget(FilterTarget &target, int width, int height);
  static void releaseFilterTarget(FilterTarget &target);
  bool createMultisampleTargets(int samples);
  void resolveMultisample(bool depth);
  bool fsrUpscales(const Settings &settings) const;
  void setTonemap(Shader &tonemap, const Settings &settings);
  bool straightToScreen(const Settings &settings) const;
  void drawFullscreen();

  // Fullscreen passes run without depth, culling or blending and filled even in wireframe mode
  struct SavedState {
    GLint polygonMode = GL_FILL;
    GLboolean depthTest, cullFace, blend;
  };
  SavedState beginFullscreenPasses();
  void endFullscreenPasses(const SavedState &state);
};
