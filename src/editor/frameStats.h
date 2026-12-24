#pragma once
// The numbers of a frame the editor shows (the stats overlay, Settings > Performance): averages of half a second, as
// the frame's own change too fast to be read.

#include <algorithm>
#include <array>
#include <cstddef>

class FrameStats {
public:
  // What is counted, or timed, in each frame
  enum class Count : size_t {
    DrawCalls,
    MeshesDrawn,
    Culled,
    Occluded,
    Triangles,
    ShadowTriangles,
    PointShadowUpdates,
    Occluders,
    OccluderTriangles,
    OccluderCoverage,
    OcclusionTested,
    OcclusionMs,
    Lights,
    DirectionalLights,
    LightBuildMs,
    Particles,
    kCount
  };
  class Counts {
  public:
    double &operator[](Count count) { return m_values[static_cast<size_t>(count)]; }
    double operator[](Count count) const { return m_values[static_cast<size_t>(count)]; }

  private:
    std::array<double, static_cast<size_t>(Count::kCount)> m_values{};
  };

  // One frame: how long it lasted, how long its work took before the swap (seconds), and its counts. Whether shown()
  // has new averages.
  bool record(float frameSeconds, float workSeconds, const Counts &counts) {
    m_elapsed += frameSeconds;
    m_work += workSeconds;
    m_longest = std::max(m_longest, frameSeconds);
    ++m_frames;
    for (size_t i = 0; i < static_cast<size_t>(Count::kCount); ++i)
      m_sums[static_cast<Count>(i)] += counts[static_cast<Count>(i)];
    if (m_elapsed < kWindow)
      return false;

    const float frames = static_cast<float>(m_frames);
    m_shown = {frames / m_elapsed, m_elapsed * 1000.0f / frames, m_work * 1000.0f / frames, m_longest * 1000.0f, {}};
    for (size_t i = 0; i < static_cast<size_t>(Count::kCount); ++i)
      m_shown.counts[static_cast<Count>(i)] = m_sums[static_cast<Count>(i)] / m_frames;
    m_elapsed = m_work = m_longest = 0.0f;
    m_frames = 0;
    m_sums = {};
    return true;
  }

  struct Shown {
    float fps = 0.0f;
    float frameMs = 0.0f;
    float workMs = 0.0f;
    float maxMs = 0.0f; // the longest frame
    Counts counts;
  };
  const Shown &shown() const { return m_shown; }

private:
  static constexpr float kWindow = 0.5f; // seconds each average covers
  float m_elapsed = 0.0f;
  float m_work = 0.0f;
  float m_longest = 0.0f;
  int m_frames = 0;
  Counts m_sums;
  Shown m_shown;
};
