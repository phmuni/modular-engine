#pragma once
// Temporal antialiasing: every frame the scene is drawn shifted by a different part of a pixel, and the pictures are
// gathered over the frames, so each pixel ends up the average of many places in it. What smooths is time, so it also
// calms what shimmers (thin things, bright specks, noisy shadows) that MSAA leaves alone.
//
// The picture gathered so far has to be moved to where things are now: by the camera's own motion, worked out from the
// depth, and for what moved by itself (models, animated ones too) by a picture of how far each pixel moved, which only
// those are drawn into (RenderSystem).
//
// It runs on the HDR scene, before bloom, tone mapping and the particles, which are drawn over it without a shift.

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include "rendering/shaderTypes.h"
#include <glm/glm.hpp>

class Taa {
public:
  // The frame starts: what to draw the scene with (`projection` shifted by a part of a pixel). When the render size
  // is below the display size in either axis, TAAU reconstructs at display size and keeps history across render-size
  // changes (dynamic resolution). `camera` is whose view it is; another than the last frame's starts the picture again.
  glm::mat4 begin(const glm::mat4 &view, const glm::mat4 &projection, glm::ivec2 renderSize, glm::ivec2 displaySize,
                  int camera);
  // Whether the last frame was drawn with this too, so that what moved since is known
  bool hasHistory() const { return m_hasHistory; }
  void invalidateHistory() {
    if (m_hasHistory)
      ++m_historyResets;
    m_hasHistory = false;
  }
  // Whether temporal upscaling (reconstructing at display size from a smaller render target) is active this frame
  bool upscaling() const { return m_upscaling; }
  glm::ivec2 historySize() const { return m_historySize; }
  // How many times accumulated history has been dropped (display resize, camera change, or invalidation)
  int historyResets() const { return m_historyResets; }
  // Opens the pass that what moved is drawn into (SurfacePass::Motion). The rest of it stands still, and all of it does
  // in a frame without this pass.
  void beginMotion();
  void endMotion();
  // The cameras of the two frames, for what motion.vert is given
  shaders::MotionData motionData() const;
  // Blends the frame into the picture; returns it (RGBA16F, of historySize). `previousDepth` is the last frame's, none
  // when it is not known.
  gpu::Texture resolve(gpu::Texture scene, gpu::Texture depth, gpu::Texture previousDepth);
  // How many frames were drawn, for patterns that turn
  int frame() const { return m_frame; }
  // Off: forgets the picture and frees what it takes
  // Compiles its shader ahead of the first frame
  void ensureShaders();
  void shutdown();

private:
  glm::ivec2 m_renderSize{0}, m_historySize{0};
  bool m_upscaling = false;
  int m_frame = 0;
  int m_camera = -1;
  bool m_hasHistory = false;
  int m_historyResets = 0;
  gpu::OwnedTexture m_color[2]; // the picture so far, and the one being made
  int m_latest = 0;
  gpu::OwnedTexture m_motion; // at the render size
  bool m_anyMotion = false;   // m_motion has this frame's
  glm::vec2 m_shift{0.0f};    // in render pixels
  glm::mat4 m_viewProjection{1.0f}, m_drawnViewProjection{1.0f}, m_projection{1.0f}, m_beforeViewProjection{1.0f};
  glm::mat4 m_beforeProjection{1.0f}, m_nextBeforeProjection{1.0f};
  glm::mat4 m_nextBefore{1.0f};
  Shader m_resolveShader;
};
