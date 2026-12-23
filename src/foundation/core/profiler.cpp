#include "foundation/core/profiler.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <glad/glad.h>

int64_t Profiler::nowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

Profiler::~Profiler() = default; // the queries belong to the context: shutdown() frees them while it is alive

void Profiler::initGpu() {
  m_gpuTried = true;
  if (!m_wantGpu || !GLAD_GL_VERSION_3_3 || !glQueryCounter || !glGetQueryObjectui64v)
    return;
  GLint bits = 0;
  glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
  m_timestamps = bits > 0;
  for (Slot &slot : m_slots) {
    slot.queries.assign(kMaxQueries, 0);
    glGenQueries(static_cast<GLsizei>(slot.queries.size()), slot.queries.data());
    slot.scopes.reserve(kMaxQueries);
    slot.elapsed = !m_timestamps;
  }
  m_gpuReady = true;
}

void Profiler::shutdown() {
  if (m_gpuReady) {
    for (Slot &slot : m_slots) {
      glDeleteQueries(static_cast<GLsizei>(slot.queries.size()), slot.queries.data());
      slot = Slot();
    }
  }
  m_gpuReady = false;
  m_gpuTried = true; // not again: the context is going
  m_active = false;
  m_enabled = false;
}

int Profiler::findChild(int parent, const char *name) {
  const std::vector<int> &siblings = parent < 0 ? m_roots : m_nodes[static_cast<size_t>(parent)].children;
  for (int index : siblings)
    if (m_nodes[static_cast<size_t>(index)].name == name)
      return index;
  Node node;
  node.name = name;
  node.parent = parent;
  node.depth = parent < 0 ? 0 : m_nodes[static_cast<size_t>(parent)].depth + 1;
  node.path = parent < 0 ? node.name : m_nodes[static_cast<size_t>(parent)].path + "/" + node.name;
  node.gpuRing.fill(-1.0f);
  const int index = static_cast<int>(m_nodes.size());
  m_nodes.push_back(std::move(node));
  (parent < 0 ? m_roots : m_nodes[static_cast<size_t>(parent)].children).push_back(index);
  return index;
}

bool Profiler::startGpuPiece(int node) {
  Slot &slot = m_slots[static_cast<size_t>(m_slot)];
  if (slot.used >= static_cast<int>(slot.queries.size()))
    return false;
  const uint32_t query = slot.queries[static_cast<size_t>(slot.used++)];
  slot.scopes.push_back({node, query, 0});
  glBeginQuery(GL_TIME_ELAPSED, query);
  return true;
}

int Profiler::begin(const char *name, bool gpu, bool idle) {
  const int parent = m_stack.empty() ? -1 : m_stack.back().node;
  const int node = findChild(parent, name);
  Open open;
  open.node = node;
  open.idle = idle;
  if (gpu) {
    m_nodes[static_cast<size_t>(node)].gpuScope = true;
    if (m_slot >= 0 && !m_timestamps) {
      if (!m_gpuOpen.empty())
        glEndQuery(GL_TIME_ELAPSED); // the scope this one is inside waits
      if (startGpuPiece(node)) {
        open.gpuIndex = -2;
        m_gpuOpen.push_back(node);
      } else if (!m_gpuOpen.empty()) {
        startGpuPiece(m_gpuOpen.back());
      }
    } else if (m_slot >= 0) {
      Slot &slot = m_slots[static_cast<size_t>(m_slot)];
      if (slot.used + 2 <= static_cast<int>(slot.queries.size())) {
        GpuScope scope{node, slot.queries[static_cast<size_t>(slot.used)],
                       slot.queries[static_cast<size_t>(slot.used) + 1]};
        slot.used += 2;
        glQueryCounter(scope.first, GL_TIMESTAMP);
        open.gpuIndex = static_cast<int>(slot.scopes.size());
        slot.scopes.push_back(scope);
      }
    }
  }
  open.startNs = nowNs(); // last, so the bookkeeping above is not in the scope
  m_stack.push_back(open);
  return static_cast<int>(m_stack.size()) - 1;
}

void Profiler::end(int token) {
  const int64_t now = nowNs();
  if (token < 0 || token >= static_cast<int>(m_stack.size()))
    return;
  // A scope left out of order (an exception unwound it): the ones above it end with it
  while (static_cast<int>(m_stack.size()) > token + 1)
    m_stack.pop_back();
  const Open open = m_stack.back();
  m_stack.pop_back();
  const double ms = static_cast<double>(now - open.startNs) / 1e6;
  m_nodes[static_cast<size_t>(open.node)].frameCpu += ms;
  if (open.idle)
    m_idleMs += ms;
  if (open.gpuIndex == -2 && m_slot >= 0) {
    glEndQuery(GL_TIME_ELAPSED);
    m_gpuOpen.pop_back();
    if (!m_gpuOpen.empty())
      startGpuPiece(m_gpuOpen.back()); // the scope around this one goes on
  } else if (open.gpuIndex >= 0 && m_slot >= 0)
    glQueryCounter(m_slots[static_cast<size_t>(m_slot)].scopes[static_cast<size_t>(open.gpuIndex)].second,
                   GL_TIMESTAMP);
}

void Profiler::beginFrame() {
  m_active = m_enabled;
  m_slot = -1;
  m_stack.clear();
  m_gpuOpen.clear();
  if (!m_active)
    return;
  if (!m_gpuTried)
    initGpu();
  if (m_gpuReady) {
    collectGpu();
    if (!m_gpuTiming) {
      for (Node &node : m_nodes)
        node.gpuAverage = -1.0; // the rows say n/a instead of showing what the timers last saw
    }
    for (size_t i = 0; m_gpuTiming && i < m_slots.size(); ++i)
      if (!m_slots[i].pending) {
        m_slot = static_cast<int>(i);
        m_slots[i].used = 0;
        m_slots[i].scopes.clear();
        break;
      }
  }
  const size_t ring = m_frame % kWindow;
  for (Node &node : m_nodes) {
    node.frameCpu = 0.0;
    node.frameGpu = -1.0;
    node.cpuRing[ring] = 0.0f;
    node.gpuRing[ring] = -1.0f;
  }
  m_idleMs = 0.0;
  begin("frame", false, false);
}

void Profiler::endFrame() {
  if (!m_active || m_stack.empty())
    return;
  end(0);
  commitFrame();
}

void Profiler::commitFrame() {
  const size_t ring = m_frame % kWindow;
  for (Node &node : m_nodes) {
    node.cpuRing[ring] = static_cast<float>(node.frameCpu);
    if (!node.cpuStarted) {
      node.cpuStarted = true;
      node.cpuAverage = node.frameCpu;
    } else {
      node.cpuAverage += (node.frameCpu - node.cpuAverage) * kSmoothing;
    }
    node.cpuSum += node.frameCpu;
    ++node.cpuFrames;
    node.cpuTotalMax = std::max(node.cpuTotalMax, node.frameCpu);
  }
  ProfileFrame &frame = m_history[m_frame % kHistory];
  frame.cpu = m_roots.empty() ? 0.0f : static_cast<float>(m_nodes[static_cast<size_t>(m_roots[0])].frameCpu - m_idleMs);
  frame.gpu = -1.0f;
  if (m_slot >= 0) {
    Slot &slot = m_slots[static_cast<size_t>(m_slot)];
    slot.frame = m_frame;
    slot.pending = !slot.scopes.empty();
  }
  ++m_frame;
}

// Reads the frames whose last query is in, oldest first; the ones still in flight stay for later
void Profiler::collectGpu() {
  std::array<Slot *, kSlots> order{};
  size_t count = 0;
  for (Slot &slot : m_slots)
    if (slot.pending)
      order[count++] = &slot;
  std::sort(order.begin(), order.begin() + static_cast<long>(count),
            [](const Slot *a, const Slot *b) { return a->frame < b->frame; });
  std::vector<double> sums(m_nodes.size());
  std::vector<char> seen(m_nodes.size());
  for (size_t i = 0; i < count; ++i) {
    Slot &slot = *order[i];
    GLuint available = 0;
    const GpuScope &last = slot.scopes.back();
    glGetQueryObjectuiv(slot.elapsed ? last.first : last.second, GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available)
      continue;
    std::fill(sums.begin(), sums.end(), 0.0);
    std::fill(seen.begin(), seen.end(), 0);
    for (const GpuScope &scope : slot.scopes) {
      GLuint64 begin = 0, finish = 0;
      glGetQueryObjectui64v(scope.first, GL_QUERY_RESULT, &begin);
      if (slot.elapsed) { // the result is the time itself
        finish = begin;
        begin = 0;
      } else {
        glGetQueryObjectui64v(scope.second, GL_QUERY_RESULT, &finish);
      }
      if (finish < begin)
        continue;
      sums[static_cast<size_t>(scope.node)] += static_cast<double>(finish - begin) / 1e6;
      seen[static_cast<size_t>(scope.node)] = 1;
    }
    // Scopes timed in pieces have only their own time: each adds up into the scope around it (children come after
    // their parents in the node list, so one pass from the back is enough)
    if (slot.elapsed)
      for (size_t n = m_nodes.size(); n-- > 0;)
        if (seen[n] && m_nodes[n].parent >= 0) {
          int up = m_nodes[n].parent; // the nearest ancestor that is a GPU scope
          while (up >= 0 && !m_nodes[static_cast<size_t>(up)].gpuScope)
            up = m_nodes[static_cast<size_t>(up)].parent;
          if (up >= 0) {
            sums[static_cast<size_t>(up)] += sums[n];
            seen[static_cast<size_t>(up)] = 1;
          }
        }
    for (size_t n = 0; n < m_nodes.size(); ++n) {
      if (!seen[n])
        continue;
      Node &node = m_nodes[n];
      const double ms = sums[n];
      if (m_frame - slot.frame < static_cast<uint64_t>(kWindow))
        node.gpuRing[slot.frame % kWindow] = static_cast<float>(ms);
      node.gpuAverage = node.gpuAverage < 0.0 ? ms : node.gpuAverage + (ms - node.gpuAverage) * kSmoothing;
      node.gpuSum += ms;
      ++node.gpuFrames;
      node.gpuTotalMax = std::max(node.gpuTotalMax, ms);
      // The graph's GPU line is the frame's render span
      if (node.path == "frame/render") {
        m_lastGpuFrame = slot.frame;
        m_lastGpuMs = static_cast<float>(ms);
      }
      if (node.path == "frame/render" && m_frame - slot.frame < static_cast<uint64_t>(kHistory))
        m_history[slot.frame % kHistory].gpu = static_cast<float>(ms);
    }
    slot.pending = false;
  }
}

void Profiler::collect(std::vector<ProfileEntry> &out, int index, bool total) const {
  const Node &node = m_nodes[static_cast<size_t>(index)];
  ProfileEntry entry;
  entry.name = node.name;
  entry.path = node.path;
  entry.depth = node.depth;
  if (total) {
    entry.cpuMs = node.cpuFrames ? node.cpuSum / static_cast<double>(node.cpuFrames) : 0.0;
    entry.cpuMax = node.cpuTotalMax;
    if (node.gpuFrames) {
      entry.gpuMs = node.gpuSum / static_cast<double>(node.gpuFrames);
      entry.gpuMax = node.gpuTotalMax;
    }
  } else {
    entry.cpuMs = node.cpuAverage;
    float cpuMax = 0.0f, gpuMax = -1.0f;
    for (int i = 0; i < kWindow; ++i) {
      cpuMax = std::max(cpuMax, node.cpuRing[static_cast<size_t>(i)]);
      gpuMax = std::max(gpuMax, node.gpuRing[static_cast<size_t>(i)]);
    }
    entry.cpuMax = cpuMax;
    if (node.gpuAverage >= 0.0) {
      entry.gpuMs = node.gpuAverage;
      entry.gpuMax = std::max(gpuMax, 0.0f);
    }
  }
  out.push_back(std::move(entry));
  for (int child : node.children)
    collect(out, child, total);
}

std::vector<ProfileEntry> Profiler::entries() const {
  std::vector<ProfileEntry> result;
  for (int root : m_roots)
    collect(result, root, false);
  return result;
}

std::vector<ProfileEntry> Profiler::averaged() const {
  std::vector<ProfileEntry> result;
  for (int root : m_roots)
    collect(result, root, true);
  return result;
}

void Profiler::resetTotals() {
  for (Node &node : m_nodes) {
    node.cpuSum = node.gpuSum = node.cpuTotalMax = 0.0;
    node.gpuTotalMax = -1.0;
    node.cpuFrames = node.gpuFrames = 0;
  }
}

std::vector<ProfileFrame> Profiler::history() const {
  std::vector<ProfileFrame> result;
  const uint64_t count = std::min<uint64_t>(m_frame, kHistory);
  result.reserve(count);
  for (uint64_t i = m_frame - count; i < m_frame; ++i)
    result.push_back(m_history[i % kHistory]);
  return result;
}

const ProfileEntry *Profiler::find(const std::vector<ProfileEntry> &list, const std::string &name) {
  for (const ProfileEntry &entry : list)
    if (entry.path == name)
      return &entry;
  for (const ProfileEntry &entry : list)
    if (entry.name == name)
      return &entry;
  return nullptr;
}

std::vector<std::string> Profiler::format(const std::vector<ProfileEntry> &entries) {
  std::vector<std::string> lines;
  char text[160];
  std::snprintf(text, sizeof text, "%-30s %9s %9s %9s %9s", "", "cpu avg", "cpu max", "gpu avg", "gpu max");
  lines.push_back(text);
  for (const ProfileEntry &entry : entries) {
    const std::string name = std::string(static_cast<size_t>(entry.depth) * 2, ' ') + entry.name;
    char gpuAverage[24] = "        -", gpuMax[24] = "        -"; // not a GPU row, or no GPU time
    if (entry.hasGpu()) {
      std::snprintf(gpuAverage, sizeof gpuAverage, "%9.3f", entry.gpuMs);
      std::snprintf(gpuMax, sizeof gpuMax, "%9.3f", entry.gpuMax);
    }
    std::snprintf(text, sizeof text, "%-30s %9.3f %9.3f %9s %9s", name.c_str(), entry.cpuMs, entry.cpuMax, gpuAverage,
                  gpuMax);
    lines.push_back(text);
  }
  return lines;
}
