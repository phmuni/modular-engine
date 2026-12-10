#pragma once
// How long the GPU takes to draw a frame, for dynamic resolution. Each frame is bracketed with begin() and end(); its
// time comes a few frames later (the CPU never waits for it), with the tag begin() was given.
//
// A pair of timestamp queries where the driver has them. macOS has none, and only one GL_TIME_ELAPSED query may be
// active at a time: there the frame is one such query, unless the profiler is timing its passes with them, and then the
// profiler's own number for the frame is used.

#include <array>
#include <cstdint>
#include <glad/glad.h>
#include <optional>

class GpuFrameTimer {
public:
  struct Result {
    float milliseconds;
    float tag;
  };
  void begin(float tag);
  void end();
  // The newest frame measured since the last call, if any
  std::optional<Result> poll();
  // Frees the queries; needs the context still current
  void shutdown();

private:
  static constexpr int kFrames = 5; // in flight
  struct Frame {
    GLuint queries[2] = {0, 0};
    float tag = 0.0f;
    uint64_t number = 0;
    bool pending = false;
  };
  std::array<Frame, kFrames> m_frames{};
  std::array<std::pair<uint64_t, float>, 8> m_profiled{}; // the profiler's frame numbers and their tags
  bool m_ready = false;
  bool m_timestamps = false;
  int m_open = -1; // the frame being timed
  uint64_t m_number = 0;
  uint64_t m_lastProfiled = 0;
};
