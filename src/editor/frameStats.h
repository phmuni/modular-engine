#pragma once
// The frame times the editor shows (the stats overlay, Settings), averaged so the numbers stay readable.

#include <algorithm>

class FrameStats {
public:
  // One frame: how long it lasted, and how long its work took before the swap (seconds)
  void record(float frameSeconds, float workSeconds) {
    m_elapsed += frameSeconds;
    m_work += workSeconds;
    m_longest = std::max(m_longest, frameSeconds);
    ++m_frames;
    if (m_elapsed < kWindow)
      return;

    const float frames = static_cast<float>(m_frames);
    m_shown = {frames / m_elapsed, m_elapsed * 1000.0f / frames, m_work * 1000.0f / frames, m_longest * 1000.0f};
    m_elapsed = m_work = m_longest = 0.0f;
    m_frames = 0;
  }

  struct Shown {
    float fps = 0.0f;
    float frameMs = 0.0f;
    float workMs = 0.0f;
    float maxMs = 0.0f; // the longest frame
  };
  const Shown &shown() const { return m_shown; }

private:
  static constexpr float kWindow = 0.5f; // seconds each average covers
  float m_elapsed = 0.0f;
  float m_work = 0.0f;
  float m_longest = 0.0f;
  int m_frames = 0;
  Shown m_shown;
};
