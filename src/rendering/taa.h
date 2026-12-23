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

#include "rendering/jointBuffer.h"
#include "rendering/resources/shader.h"
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <optional>

class Taa {
public:
  // The frame starts: what to draw the scene with (`projection` shifted by a part of a pixel). When the render size
  // is below the display size in either axis, TAAU reconstructs at display size and keeps history across render-size
  // changes (dynamic resolution). `camera` is whose view it is; another than the last frame's starts the picture again.
  glm::mat4 begin(const glm::mat4 &view, const glm::mat4 &projection, int renderWidth, int renderHeight,
                  int displayWidth, int displayHeight, int camera);
  // Whether the last frame was drawn with this too, so that what moved since is known
  bool hasHistory() const { return m_hasHistory; }
  void invalidateHistory() {
    if (m_hasHistory)
      ++m_historyResets;
    m_hasHistory = false;
    m_hasPrevDepth = false;
  }
  // Whether temporal upscaling (reconstructing at display size from a smaller render target) is active this frame
  bool upscaling() const { return m_upscaling; }
  int historyWidth() const { return m_historyWidth; }
  int historyHeight() const { return m_historyHeight; }
  glm::ivec2 historySize() const { return {m_historyWidth, m_historyHeight}; }
  // How many times accumulated history has been dropped (display resize, camera change, or invalidation)
  int historyResets() const { return m_historyResets; }
  // Binds the target and the program of what moves; then draw each model that moved, instanced, with the attributes
  // motion.vert takes
  void beginMotion(GLuint sceneDepth);
  // Switches back to the plain motion program after a custom vertex() motion draw
  void useMotionShader() const { m_motionShader->use(); }
  // Binds a custom vertex() motion program and sets the shared motion uniforms and frame times
  void configureMotionShader(Shader &shader, GLuint sceneDepth, float nowTime, float beforeTime) const;
  // The joints of the last frame, for the models that move by them
  JointBuffer &beforeJoints();
  // Blends the frame into the picture; returns it (RGBA16F, historyWidth x historyHeight)
  GLuint resolve(GLuint sceneColor, GLuint sceneDepth, GLuint emptyVao);
  // How many frames were drawn, for patterns that turn
  int frame() const { return m_frame; }
  // Off: forgets the picture and frees what it takes
  void shutdown();

private:
  int m_renderWidth = 0, m_renderHeight = 0;
  int m_historyWidth = 0, m_historyHeight = 0;
  bool m_upscaling = false;
  int m_frame = 0;
  int m_camera = -1;
  bool m_hasHistory = false;
  bool m_hasPrevDepth = false;
  int m_historyResets = 0;
  GLuint m_color[2] = {}, m_colorFBO[2] = {}; // the picture so far, and the one being made (history size)
  int m_latest = 0;
  GLuint m_motion = 0, m_motionFBO = 0;                           // render size
  GLuint m_prevDepth = 0, m_prevDepthFBO = 0, m_depthReadFBO = 0; // last frame's scene depth (render size)
  glm::vec2 m_shift{0.0f};                                        // in render pixels
  glm::mat4 m_viewProjection{1.0f}, m_drawnViewProjection{1.0f}, m_projection{1.0f}, m_beforeViewProjection{1.0f};
  glm::mat4 m_beforeProjection{1.0f}, m_nextBeforeProjection{1.0f};
  glm::mat4 m_nextBefore{1.0f};
  std::optional<Shader> m_motionShader, m_resolveShader;
  std::optional<JointBuffer> m_beforeJoints;

  void releaseHistoryTargets();
  void releaseRenderTargets();
  void releaseTargets();
};
