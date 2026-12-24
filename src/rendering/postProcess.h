#pragma once
// HDR rendering and its post-processing. Lit geometry renders into a floating-point target, so lighting can go past
// 1.0. beginDisplay tone maps it into a display target, where particles draw in display space (their colors and
// additive blending were tuned there), hidden behind the scene's depth; finish adds the bloom of the HDR scene onto the
// screen.
//
// A frame:
//   the scene's pass (multisampled when MSAA is on: resolved as it ends) -> what is laid over it (fog, TAA) ->
//   the display's pass (tone mapping, then particles) -> [FXAA] -> [FSR: EASU, RCAS] ->
//   composite with the bloom of the HDR scene, onto the screen.
// The bloom is added after the upscale, at screen size: it is soft light that the sharpening should not touch.

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include <glm/glm.hpp>
#include <vector>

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

  // Compiles what every frame draws with
  void init();
  void shutdown();

  // (Re)creates the targets: the scene and its depth at `size` (the render size), and the final pass onto the screen at
  // `displaySize`, which is only different when the render scale is not 1. Cheap when neither size nor the sample count
  // has changed. `samples` is the MSAA sample count (0 or 1 for none), or the next count the GPU has; samples() tells
  // what was used.
  void resize(glm::ivec2 size, glm::ivec2 displaySize, int samples);
  // Where the final pass draws on the screen: the lower-left corner of the display's rectangle, in pixels. 0, 0 for the
  // whole window.
  void setOutputOrigin(glm::ivec2 origin) { m_outputOrigin = origin; }
  // The MSAA sample count in use (0: the scene renders single-sampled)
  int samples() const { return m_samples; }

  // --- The scene's pass ---

  // What the frame does with the scene besides drawing it once: what is not asked for is not kept
  struct SceneUse {
    bool readsDepth = false;         // something after it reads the depth (sceneDepth), or draws behind it
    bool interrupted = false;        // interruptScene() will be called
    bool keepsPreviousDepth = false; // previousSceneDepth() has the last frame's depth
  };
  // Opens it, cleared to `clearColor` (linear)
  void beginScene(const glm::vec3 &clearColor, const SceneUse &use);
  // Closes it, and goes on where it was. In between and after, what it returns is the color of what was drawn so far.
  gpu::Texture interruptScene();
  void resumeScene();
  void endScene();
  // The formats and samples it draws with, for pipelines made ahead
  gpu::PipelineDesc sceneFormats() const;

  // The HDR scene (RGBA16F), or what is shown in its place, and its depth (nearest). Single-sampled: with MSAA, what
  // the samples were resolved to. The color is the last frame's until the scene's pass ends. None before resize().
  gpu::Texture sceneColor() const { return m_shown ? m_shown : m_sceneColor.get(); }
  gpu::Texture sceneDepth() const { return m_sceneDepth; }
  gpu::Texture previousSceneDepth() const { return m_previousDepth; } // none: not kept, or of another size
  // Incremented whenever the scene color target is recreated (resize, MSAA change), so temporal passes drop history
  uint32_t sceneColorGeneration() const { return m_sceneGeneration; }
  // What to show in place of the HDR scene (RGBA16F), optionally at display size (TAAU), until the next beginScene
  void replaceScene(gpu::Texture color) { m_shown = color; }

  // --- What is shown ---

  // Opens the pass over the tone mapped scene, for what is drawn on top of it. With nothing to (Settings::drawnOver) it
  // may not be needed: false then, no pass is open, and finish does the tone mapping.
  bool beginDisplay(const Settings &settings);
  void endDisplay();
  // The display target's size: the render size, or the display's when TAAU replaced the scene
  glm::ivec2 displayTargetSize() const;
  // Bloom of the HDR scene and the display image's filters (FXAA, FSR), composed onto `screen`. `staysOpen`: the caller
  // ends that pass (gpu::endPass), after drawing more over it.
  void finish(const Settings &settings, const gpu::Target &screen, bool staysOpen = false);

private:
  glm::ivec2 m_size{0};
  glm::ivec2 m_displaySize{0}; // the screen's pixels, which the final pass fills
  glm::ivec2 m_outputOrigin{0};
  int m_samples = 0;
  uint32_t m_sceneGeneration = 0;
  SceneUse m_use;

  gpu::OwnedTexture m_sceneColor, m_sceneDepth;     // what the scene is drawn into, or resolved to
  gpu::OwnedTexture m_previousDepth;                // takes turns with m_sceneDepth
  gpu::OwnedTexture m_sceneSoFar;                   // as it was when interrupted; takes turns with m_sceneColor
  gpu::OwnedTexture m_samplesColor, m_samplesDepth; // with MSAA, what it is drawn into
  gpu::Texture m_shown;                             // see replaceScene

  // Made when first needed
  gpu::OwnedTexture m_display;      // 8-bit, display values, of the size of what is shown
  gpu::OwnedTexture m_displayDepth; // when that is not the scene's
  gpu::OwnedTexture m_fxaa, m_upscaled, m_sharpened;
  std::vector<gpu::OwnedTexture> m_bloomDown, m_bloomUp; // half size, quarter size...

  Shader m_tonemap, m_composite, m_bloomDownsample, m_bloomUpsample, m_fxaaShader, m_easu, m_rcas;

  glm::ivec2 shownSize() const;
  void beginScenePass(gpu::Load load, const glm::vec3 &clearColor, bool last);
  bool fsrUpscales(const Settings &settings) const;
  bool straightToScreen(const Settings &settings) const;
  void drawTonemap(const Settings &settings, gpu::Texture bloom) const;
  gpu::Texture drawBloom(const Settings &settings);
};
