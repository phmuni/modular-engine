// Frame profiler: CPU time per engine stage and GPU time per render pass, as a tree.
//
// CPU: PROFILE_SCOPE("name") times the block with the steady clock; scopes nest, and a name under another name is its
// own entry (a tree), so "opaque" under "render" and "opaque" under a probe capture are two rows.
// GPU: PROFILE_GPU("name") does the same and also marks the moments the GPU starts and finishes the block's work, with
// the clock it is given (setGpuClock). The GPU only tells the time between passes, so a scope inside a pass has a CPU
// time alone. The times are read a few frames later, so the CPU never waits for the GPU.
//
// A GPU number is the time from the scope's first command to its last one. Passes that the GPU runs while it waits for
// the CPU to submit the next one therefore include that wait (the frame's own "render" row shows the whole span).
//
// Off by default: a scope then costs one load and one branch. The engine turns it on while the editor's Profiler
// panel or the F5 overlay shows it, or when asked (Engine::setProfiling, --profile).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct ProfileEntry {
  std::string name;    // the scope's own name
  std::string path;    // names from the top, "frame/render/opaque"
  int depth = 0;       // 0 for the top of the tree
  double cpuMs = 0.0;  // moving average over recent frames (see Profiler::entries)
  double cpuMax = 0.0; // worst of the last kWindow frames
  double gpuMs = -1.0; // < 0: no GPU time (not a GPU scope, or it was inside a pass)
  double gpuMax = -1.0;
  bool hasGpu() const { return gpuMs >= 0.0; }
};

// One frame in the graph: work on the CPU (without the wait in the swap) and the GPU span of the render; gpu < 0
// while the result is not in yet or there is none
struct ProfileFrame {
  float cpu = 0.0f;
  float gpu = -1.0f;
};

class Profiler {
public:
  static constexpr int kWindow = 120;        // frames the maximum looks back over
  static constexpr int kHistory = 512;       // frames kept for the graph
  static constexpr int kSlots = 4;           // frames whose GPU times are still to come
  static constexpr double kSmoothing = 0.08; // weight of the newest frame in the moving average

  // How the GPU tells the time (gpu.h's markTime and millisecondsBetween, which are above this layer)
  struct GpuClock {
    uint32_t (*mark)() = nullptr;                                 // 0: no mark now
    double (*between)(uint32_t first, uint32_t second) = nullptr; // milliseconds, below 0 while not known
    explicit operator bool() const { return mark && between; }
  };

  Profiler() = default;
  Profiler(const Profiler &) = delete;
  Profiler &operator=(const Profiler &) = delete;

  // The one the engine's scopes record into
  static Profiler &global();

  // Takes effect at the next beginFrame(); turning it off drops nothing already recorded
  void setEnabled(bool enabled) { m_enabled = enabled; }
  bool enabled() const { return m_enabled; }
  // GPU times on or off (CPU scopes keep recording). Takes effect at the next beginFrame().
  void setGpuTiming(bool enabled) { m_gpuTiming = enabled; }
  bool gpuTiming() const { return m_gpuTiming; }
  // Recording this frame (enabled at its beginFrame)
  bool active() const { return m_active; }

  // A frame: the top of the tree is the "frame" entry that beginFrame opens and endFrame closes and commits
  void beginFrame();
  void endFrame();
  // Without one, scopes have a CPU time alone. Given an empty one it forgets the GPU, which is about to go.
  void setGpuClock(GpuClock clock);
  bool gpuSupported() const { return static_cast<bool>(m_clock); }

  // The tree in drawing order. cpuMs/gpuMs are moving averages, the maxima cover the last kWindow frames.
  std::vector<ProfileEntry> entries() const;
  // The same with plain means (and the maximum) over the frames since resetTotals(), for a benchmark
  std::vector<ProfileEntry> averaged() const;
  void resetTotals();
  // The last kHistory frames, oldest first
  std::vector<ProfileFrame> history() const;
  // Frames committed so far
  uint64_t frames() const { return m_frame; }
  // The entry with that path ("frame/render") or, failing that, the first with that name
  static const ProfileEntry *find(const std::vector<ProfileEntry> &list, const std::string &name);

  // A table of entries as text lines, indented by depth, for the log
  static std::vector<std::string> format(const std::vector<ProfileEntry> &entries);

  // Used by ProfileScope
  int begin(const char *name, bool gpu, bool idle);
  void end(int token);

private:
  struct Node {
    std::string name;
    std::string path;
    int depth = 0;
    int parent = -1;
    std::vector<int> children;
    bool gpuScope = false;
    double frameCpu = 0.0; // this frame so far
    double frameGpu = -1.0;
    double cpuAverage = 0.0, gpuAverage = -1.0;
    bool cpuStarted = false;
    std::array<float, kWindow> cpuRing{}; // by frame number
    std::array<float, kWindow> gpuRing{}; // < 0: none
    double cpuSum = 0.0, gpuSum = 0.0, cpuTotalMax = 0.0, gpuTotalMax = -1.0;
    uint64_t cpuFrames = 0, gpuFrames = 0;
  };
  struct Open { // a running scope
    int node = -1;
    int64_t startNs = 0;
    int gpuIndex = -1; // into the slot's scopes, -1 for none
    bool idle = false;
  };
  struct GpuScope {
    int node = -1;
    uint32_t first = 0, last = 0; // the clock's marks
  };
  struct Slot {
    uint64_t frame = 0;
    bool pending = false;
    std::vector<GpuScope> scopes;
  };

  int findChild(int parent, const char *name);
  void commitFrame();
  void collectGpu();
  void collect(std::vector<ProfileEntry> &out, int node, bool total) const;
  static int64_t nowNs();

  GpuClock m_clock;
  bool m_enabled = false;
  bool m_gpuTiming = true;
  bool m_active = false;
  std::vector<Node> m_nodes;
  std::vector<int> m_roots;
  std::vector<Open> m_stack;
  uint64_t m_frame = 0;
  double m_idleMs = 0.0;
  std::array<ProfileFrame, kHistory> m_history{};
  std::array<Slot, kSlots> m_slots;
  int m_slot = -1; // the slot this frame's GPU scopes go into, -1: they are not timed
};

inline Profiler g_profiler;
inline Profiler &Profiler::global() { return g_profiler; }

// Times the block it lives in. `idle` marks time spent waiting (the buffer swap): it counts in the tree but not in the
// frame's work.
class ProfileScope {
public:
  explicit ProfileScope(const char *name, bool gpu = false, bool idle = false, Profiler &profiler = Profiler::global())
      : m_profiler(profiler) {
    if (profiler.active())
      m_token = profiler.begin(name, gpu, idle);
  }
  ~ProfileScope() {
    if (m_token >= 0)
      m_profiler.end(m_token);
  }
  ProfileScope(const ProfileScope &) = delete;
  ProfileScope &operator=(const ProfileScope &) = delete;

private:
  Profiler &m_profiler;
  int m_token = -1;
};

#define PROFILE_CONCAT_(a, b) a##b
#define PROFILE_CONCAT(a, b) PROFILE_CONCAT_(a, b)
#define PROFILE_SCOPE(name) ProfileScope PROFILE_CONCAT(profileScope_, __LINE__)(name)
#define PROFILE_GPU(name) ProfileScope PROFILE_CONCAT(profileScope_, __LINE__)(name, true)
#define PROFILE_IDLE(name) ProfileScope PROFILE_CONCAT(profileScope_, __LINE__)(name, false, true)
