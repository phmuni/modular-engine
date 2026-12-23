#pragma once
// How long the GPU takes to draw a frame, for dynamic resolution. Each frame is bracketed with begin() and end(); its
// time comes a few frames later (the CPU never waits for it), with the tag begin() was given.

#include <array>
#include <cstdint>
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

private:
  struct Frame {
    uint32_t first = 0, last = 0; // gpu::markTime's; last 0: nothing to wait for
    float tag = 0.0f;
  };
  std::array<Frame, 5> m_frames{}; // the last ones, by number
  uint64_t m_number = 0;           // of the frame being timed
};
