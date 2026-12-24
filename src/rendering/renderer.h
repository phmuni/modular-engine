#pragma once
// What the passes of a frame share: the sizes they draw at, the shadow maps, the scene's targets with their
// post-processing, and drawing a mesh, counted.

#include "foundation/config.h"
#include "gpu/owned.h"
#include "rendering/graphicsSettings.h"
#include "rendering/postProcess.h"
#include "rendering/shaderTypes.h"
#include "rendering/viewRect.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <utility>
#include <vector>

class Mesh;

// Counters for the current frame, reset by beginFrame()
struct RenderStats {
  int drawCalls = 0;
  int meshesDrawn = 0; // mesh or submesh instances, shadow pass included
  int triangles = 0;   // triangles sent to the GPU (each instance counts), every pass included
  int particles = 0;
  int occlusionCulled = 0; // models hidden behind others and so not drawn by the camera's passes (see RenderSystem)
};

class Renderer {
public:
  // After gpu::start(). Before it, the settings below only wait for the targets to be made.
  void init();
  void shutdown();

  void beginFrame();
  // Shows the frame
  void endFrame();
  // The window's picture, for a pass that draws over what the frame has put there (the first one, over black)
  gpu::Target screenTarget();
  // The pass that put the scene on the window can be left open for the game's UI, which comes next, to go on in: ending
  // it writes the whole window out, and the next pass reads it all back. keepScreenPass() leaves the open pass,
  // takeScreenPass() hands it over (false when there is none), and endScreenPass() ends it if nobody took it.
  void keepScreenPass() { m_screenPassKept = true; }
  bool takeScreenPass() { return std::exchange(m_screenPassKept, false); }
  void endScreenPass();

  // The scene's targets, and the passes between them and the screen
  PostProcess &postProcess() { return m_postProcess; }
  const PostProcess &postProcess() const { return m_postProcess; }

  // --- Counted drawing, in the open pass ---

  // `instances` of a range of a mesh's indices with the shader in use. `draw` has all but the mesh's own addresses.
  // `edges`: the sides of its triangles, for a shader used with gpu::Topology::Lines.
  void drawMesh(const Mesh &mesh, uint32_t firstIndex, uint32_t indexCount, shaders::Draw draw, int instances = 1,
                bool edges = false);
  // Counts a draw made straight through gpu.h
  void countDraw(int meshes = 0, int triangles = 0);
  void countParticles(int count) { m_stats.particles += count; }
  void setOcclusionCulled(int count) { m_stats.occlusionCulled = count; }
  const RenderStats &getStats() const { return m_stats; }
  // The whole of the frame before (what getStats holds is the frame being drawn, which is empty until it starts)
  const RenderStats &getLastFrameStats() const { return m_lastStats; }

  // --- Shadow maps ---

  // Each opens a pass that draws depth alone: one of the sun's cascades, or a face (0-5: +X, -X, +Y, -Y, +Z, -Z) of a
  // point shadow slot. gpu::endPass() ends it.
  void beginSunShadow(int cascade);
  void beginPointShadow(int slot, int face);
  // An array of EngineConfig::SHADOW_CASCADES layers
  gpu::Texture sunShadows() const { return m_sunShadows; }
  // The slots' cube array; none before a light has cast a shadow
  gpu::Texture pointShadows() const { return m_pointShadows; }

  // --- The screen ---

  // Saves what the frame has drawn on the screen as a BMP; call before endFrame()
  bool saveScreenshot(const std::string &path);
  // The window's pixels as they are now (RGBA, opaque, rows from the top): what saveScreenshot writes
  std::vector<uint8_t> readScreen(int &width, int &height);

  // --- Sizes ---

  // The window's size in pixels (with its pixel density)
  void setScreenSize(glm::ivec2 size);
  glm::ivec2 screenSize() const { return m_screenSize; }
  // Draws the game into a part of the window (the editor's Game panel) instead of all of it: the scene's targets, the
  // render scale and FSR follow that rectangle's size. Cheap when nothing changed. clearViewRect() goes back to the
  // whole window.
  void setViewRect(const ViewRect &rect);
  void clearViewRect() { setViewRect(ViewRect()); }
  // The part of the window the game is drawn in, in pixels (the whole window when not active)
  ViewRect viewRect() const;
  // The size of the picture the game is drawn at: the view's, or the window's
  glm::ivec2 viewSize() const { return m_view.active ? glm::ivec2(m_view.width, m_view.height) : m_screenSize; }
  // The fraction of the screen's pixels the 3D scene is drawn at before it is stretched onto the screen, within
  // kMinRenderScale to kMaxRenderScale: below 1 trades sharpness for speed, above 1 supersamples. The editor and the
  // game UI always draw at the screen's own size.
  static constexpr float kMinRenderScale = 0.5f;
  static constexpr float kMaxRenderScale = 2.0f;
  void setRenderScale(float scale);
  float getRenderScale() const { return m_renderScale; }
  // The scale the scene is drawn at now, up to the render scale (dynamic resolution's). setRenderScale resets it.
  void setDrawScale(float scale);
  float getDrawScale() const { return m_drawScale; }
  // The 3D scene's own size: the view's times the draw scale
  glm::ivec2 renderSize() const { return m_renderSize; }

  // --- Antialiasing and upscaling (see graphicsSettings.h) ---

  // The sample count is 0 (off), 2, 4 or 8, or the next one the GPU has: changing it remakes the scene targets.
  // getMsaa() is what is in use.
  void setMsaa(int samples);
  int getMsaa() const { return m_antialiasing.msaa; }
  void setFxaa(bool enabled) { m_antialiasing.fxaa = enabled; }
  bool getFxaa() const { return m_antialiasing.fxaa; }
  void setFsr(bool enabled) { m_antialiasing.fsr = enabled; }
  bool getFsr() const { return m_antialiasing.fsr; }
  void setFsrSharpness(float stops);
  float getFsrSharpness() const { return m_antialiasing.fsrSharpness; }
  // The filters' settings for PostProcess
  void applyAntialiasing(PostProcess::Settings &settings) const;

private:
  RenderStats m_stats, m_lastStats;
  gpu::OwnedTexture m_sunShadows;
  gpu::OwnedTexture m_pointShadows; // a cube per slot: layer slot * 6 + face
  glm::ivec2 m_screenSize{1280, 720};
  ViewRect m_view;
  float m_renderScale = 1.0f;
  float m_drawScale = 1.0f; // below m_renderScale while dynamic resolution lowers it
  glm::ivec2 m_renderSize{1280, 720};
  bool m_ready = false;       // between init and shutdown
  bool m_screenDrawn = false; // this frame has drawn onto the screen
  bool m_screenPassKept = false;
  AntialiasingSettings m_antialiasing;
  PostProcess m_postProcess;

  void updateTargets();
};
