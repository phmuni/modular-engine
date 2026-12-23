#pragma once
// The editor's Profiler panel: a graph of the last frames' CPU and GPU times and a table of the stages of the frame,
// frozen on request.

#include "foundation/profiler.h"
#include <vector>

class Engine;

class ProfilerPanel {
public:
  void draw(Engine &engine, float uiScale);
  void hidden() { m_wasOpen = false; } // not drawn this frame

private:
  bool m_frozen = false;
  bool m_wasOpen = false;           // last frame, to bring the panel forward when it opens
  int m_focusFrames = 0;            // frames left of bringing it forward
  std::vector<ProfileEntry> m_rows; // what it shows: the live profile, or the frozen copy
  std::vector<ProfileFrame> m_frames;
};
