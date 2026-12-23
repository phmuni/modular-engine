#pragma once
// Dynamic resolution: picks the render scale the scene is drawn at from how long the GPU takes, so a heavy moment costs
// sharpness instead of frame rate. The logic alone (no GPU): Engine feeds it each frame's GPU time (see
// gpuFrameTimer.h) and gives the renderer the scale it answers.
//
// It moves in steps of kStep, because each change makes the scene's targets again, and judges the median of kWindow
// frames, so one slow frame (a load, a shader compiling) does nothing. Over the budget it drops at once, by how far
// over it is (GPU time taken as proportional to the pixels); it climbs back after kRaiseWait frames, at once to the
// highest step predicted to fit, so it does not swing around the budget and a recovery is few changes (making the
// targets again costs about a frame each time). The time that does not depend on the resolution (shadows, the editor's
// panels) makes a drop fall short and a climb overcautious, never the opposite. When dropping does not make the frame
// any faster (the GPU is waiting for the CPU, or the cost is elsewhere) the scale goes back to where it was and is left
// there for kGiveUpFrames: a blurry picture would buy nothing.

#include "rendering/graphicsSettings.h"
#include <vector>

class DynamicResolution {
public:
  static constexpr float kStep = 0.05f;
  static constexpr float kHeadroom = 0.9f; // the share of the frame the GPU may take
  static constexpr int kWindow = 12;
  static constexpr int kRaiseWait = 60;
  static constexpr int kGiveUpFrames = 600;

  // What is drawn at now. Call reset() with the player's scale (the highest it may use) to start from it.
  float scale() const { return m_scale; }
  void reset(float maxScale);
  // A frame's GPU time, and the scale it was drawn at: results come a few frames late, and those of another scale say
  // nothing of this one. `maxScale` is the player's render scale. Returns the scale to draw at from now on.
  float sample(float milliseconds, float drawnScale, float maxScale, const DynamicResolutionSettings &settings);

private:
  float m_scale = 1.0f;
  float m_max = 1.0f;
  std::vector<float> m_window;
  int m_sinceChange = 0;
  int m_giveUp = 0;        // frames left of not trying to drop
  float m_dropFrom = 0.0f; // the scale and time a run of drops started at; 0: not in one
  float m_dropMs = 0.0f;

  void change(float scale);
};
