#include "rendering/gpuFrameTimer.h"
#include "foundation/core/profiler.h"

void GpuFrameTimer::begin(float tag) {
  m_open = -1;
  ++m_number;
  if (!m_ready) {
    GLint bits = 0;
    glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    m_timestamps = bits > 0;
    for (Frame &frame : m_frames)
      glGenQueries(2, frame.queries);
    m_ready = true;
  }
  const Profiler &profiler = Profiler::global();
  if (!m_timestamps && profiler.usesElapsedQueries()) {
    m_profiled[profiler.frames() % m_profiled.size()] = {profiler.frames(), tag};
    return;
  }
  for (size_t i = 0; i < m_frames.size(); ++i) {
    Frame &frame = m_frames[i];
    if (frame.pending)
      continue;
    frame.tag = tag;
    frame.number = m_number;
    if (m_timestamps)
      glQueryCounter(frame.queries[0], GL_TIMESTAMP);
    else
      glBeginQuery(GL_TIME_ELAPSED, frame.queries[0]);
    m_open = static_cast<int>(i);
    return;
  }
}

void GpuFrameTimer::end() {
  if (m_open < 0)
    return;
  Frame &frame = m_frames[static_cast<size_t>(m_open)];
  if (m_timestamps)
    glQueryCounter(frame.queries[1], GL_TIMESTAMP);
  else
    glEndQuery(GL_TIME_ELAPSED);
  frame.pending = true;
  m_open = -1;
}

std::optional<GpuFrameTimer::Result> GpuFrameTimer::poll() {
  std::optional<Result> result;
  uint64_t newest = 0;
  for (Frame &frame : m_frames) {
    if (!frame.pending)
      continue;
    GLuint available = 0;
    glGetQueryObjectuiv(frame.queries[m_timestamps ? 1 : 0], GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available)
      continue;
    frame.pending = false;
    GLuint64 first = 0, second = 0;
    glGetQueryObjectui64v(frame.queries[0], GL_QUERY_RESULT, &first);
    if (m_timestamps)
      glGetQueryObjectui64v(frame.queries[1], GL_QUERY_RESULT, &second);
    else {
      second = first;
      first = 0;
    }
    if (second > first && frame.number >= newest) {
      newest = frame.number;
      result = Result{static_cast<float>(static_cast<double>(second - first) / 1e6), frame.tag};
    }
  }
  if (!result && !m_timestamps) {
    const auto [number, milliseconds] = Profiler::global().lastGpuFrame();
    const auto &[profiled, tag] = m_profiled[number % m_profiled.size()];
    if (milliseconds > 0.0f && number != m_lastProfiled && profiled == number) {
      m_lastProfiled = number;
      result = Result{milliseconds, tag};
    }
  }
  return result;
}

void GpuFrameTimer::shutdown() {
  if (m_ready)
    for (Frame &frame : m_frames)
      glDeleteQueries(2, frame.queries);
  *this = GpuFrameTimer();
}
