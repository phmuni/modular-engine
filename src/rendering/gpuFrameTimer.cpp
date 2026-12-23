#include "rendering/gpuFrameTimer.h"
#include "gpu/gpu.h"

void GpuFrameTimer::begin(float tag) {
  ++m_number;
  m_frames[m_number % m_frames.size()] = {gpu::markTime(), 0, tag};
}

void GpuFrameTimer::end() {
  Frame &frame = m_frames[m_number % m_frames.size()];
  if (frame.first)
    frame.last = gpu::markTime();
}

std::optional<GpuFrameTimer::Result> GpuFrameTimer::poll() {
  std::optional<Result> result;
  for (size_t i = 1; i <= m_frames.size(); ++i) { // the oldest first
    Frame &frame = m_frames[(m_number + i) % m_frames.size()];
    if (!frame.last)
      continue;
    const double milliseconds = gpu::millisecondsBetween(frame.first, frame.last);
    if (milliseconds < 0.0)
      continue;
    frame.last = 0;
    result = Result{static_cast<float>(milliseconds), frame.tag};
  }
  return result;
}
