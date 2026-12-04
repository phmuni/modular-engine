// The frame profiler: scopes nest and sum, averages follow a known sleep, a disabled profiler records nothing and costs
// next to nothing, the GPU rows appear for the main passes, the table's text, and the switches around it.

#include "describe.h"
#include "foundation/core/engine.h"
#include "foundation/core/profiler.h"
#include "testing.h"
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace {
void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

const ProfileEntry *rowAt(const std::vector<ProfileEntry> &rows, const std::string &path) {
  for (const ProfileEntry &row : rows)
    if (row.path == path)
      return &row;
  return nullptr;
}
} // namespace

TEST_CASE(profiler_scopes_nest_and_a_child_is_within_its_parent) {
  Profiler profiler(false); // no GL in this one
  profiler.setEnabled(true);
  for (int frame = 0; frame < 3; ++frame) {
    profiler.beginFrame();
    {
      ProfileScope parent("parent", false, false, profiler);
      sleepMs(2);
      {
        ProfileScope child("child", false, false, profiler);
        sleepMs(3);
      }
      {
        ProfileScope second("second", false, false, profiler);
        sleepMs(1);
      }
    }
    profiler.endFrame();
  }
  CHECK_EQ(profiler.frames(), 3u);
  const std::vector<ProfileEntry> rows = profiler.entries();
  // A tree in drawing order: frame, parent, child, second
  CHECK_EQ(rows.size(), 4u);
  const ProfileEntry *frame = rowAt(rows, "frame");
  const ProfileEntry *parent = rowAt(rows, "frame/parent");
  const ProfileEntry *child = rowAt(rows, "frame/parent/child");
  const ProfileEntry *second = rowAt(rows, "frame/parent/second");
  CHECK(frame && parent && child && second);
  if (!(frame && parent && child && second))
    return;
  CHECK_EQ(frame->depth, 0);
  CHECK_EQ(parent->depth, 1);
  CHECK_EQ(child->depth, 2);
  CHECK(rows[2].name == "child" && rows[3].name == "second");
  CHECK(child->cpuMs <= parent->cpuMs);
  CHECK(second->cpuMs <= parent->cpuMs);
  CHECK(parent->cpuMs <= frame->cpuMs + 1e-6);
  // The children add up to no more than the parent, and the parent held a sleep of its own
  CHECK(child->cpuMs + second->cpuMs <= parent->cpuMs);
  CHECK(parent->cpuMs >= child->cpuMs + second->cpuMs + 1.5);
  CHECK(child->cpuMs >= 2.9);
  CHECK(!child->hasGpu());
  CHECK(child->cpuMax >= child->cpuMs - 1e-6);
}

TEST_CASE(profiler_the_same_name_in_a_scope_adds_up_and_two_parents_make_two_rows) {
  Profiler profiler(false);
  profiler.setEnabled(true);
  profiler.beginFrame();
  for (int i = 0; i < 3; ++i) {
    ProfileScope pass("pass", false, false, profiler);
    sleepMs(2);
  }
  {
    ProfileScope other("other", false, false, profiler);
    ProfileScope pass("pass", false, false, profiler);
  }
  profiler.endFrame();
  const std::vector<ProfileEntry> rows = profiler.entries();
  const ProfileEntry *pass = rowAt(rows, "frame/pass");
  CHECK(pass != nullptr);
  CHECK(rowAt(rows, "frame/other/pass") != nullptr);
  if (pass)
    CHECK(pass->cpuMs >= 5.9); // three sleeps of 2 ms, one row
}

TEST_CASE(profiler_average_converges_on_a_known_sleep) {
  Profiler profiler(false);
  profiler.setEnabled(true);
  for (int frame = 0; frame < 40; ++frame) {
    profiler.beginFrame();
    {
      ProfileScope work("work", false, false, profiler);
      sleepMs(5);
    }
    profiler.endFrame();
  }
  const std::vector<ProfileEntry> rows = profiler.entries();
  const ProfileEntry *work = rowAt(rows, "frame/work");
  CHECK(work != nullptr);
  if (!work)
    return;
  CHECK(work->cpuMs >= 4.9);
  CHECK(work->cpuMs < 8.0); // a sleep runs over, never under
  CHECK(work->cpuMax >= work->cpuMs - 1e-6);
  // The plain mean over the same frames agrees, and resetting starts it again
  const std::vector<ProfileEntry> means = profiler.averaged();
  const ProfileEntry *mean = rowAt(means, "frame/work");
  CHECK(mean && mean->cpuMs >= 4.9 && mean->cpuMs < 8.0);
  profiler.resetTotals();
  const std::vector<ProfileEntry> cleared = profiler.averaged();
  CHECK_NEAR(static_cast<float>(rowAt(cleared, "frame/work")->cpuMs), 0.0f, 1e-6f);
  // History: one point per frame, work on the CPU
  const std::vector<ProfileFrame> history = profiler.history();
  CHECK_EQ(history.size(), 40u);
  CHECK(history.back().cpu >= 4.9f);
  CHECK(history.back().gpu < 0.0f);
}

TEST_CASE(profiler_idle_time_is_in_the_tree_but_not_in_the_work) {
  Profiler profiler(false);
  profiler.setEnabled(true);
  profiler.beginFrame();
  {
    ProfileScope work("work", false, false, profiler);
    sleepMs(2);
  }
  {
    ProfileScope swap("swap", false, true, profiler);
    sleepMs(8);
  }
  profiler.endFrame();
  const std::vector<ProfileEntry> rows = profiler.entries();
  const ProfileEntry *frame = rowAt(rows, "frame");
  CHECK(frame && frame->cpuMs >= 9.9);
  const std::vector<ProfileFrame> history = profiler.history();
  CHECK_EQ(history.size(), 1u);
  CHECK(history[0].cpu >= 1.9f && history[0].cpu < 7.0f); // the 8 ms wait is not work
}

TEST_CASE(profiler_disabled_records_nothing_and_costs_next_to_nothing) {
  Profiler profiler(false);
  CHECK(!profiler.enabled());
  profiler.beginFrame();
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 1000000; ++i) {
    ProfileScope scope("never", false, false, profiler);
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  profiler.endFrame();
  CHECK_EQ(profiler.frames(), 0u);
  CHECK(profiler.entries().empty());
  CHECK(profiler.history().empty());
  // A million scopes in far less than the time one enabled scope-pair costs a thousand times over
  CHECK(ms < 25.0);
  // The engine's own scopes, with the engine's profiler off, recorded nothing either
  CHECK(!engine.isProfiling());
}

TEST_CASE(profiler_a_scope_left_out_of_order_does_not_break_the_next_frame) {
  Profiler profiler(false);
  profiler.setEnabled(true);
  profiler.beginFrame();
  ProfileScope outer("outer", false, false, profiler);
  {
    ProfileScope inner("inner", false, false, profiler);
  }
  profiler.endFrame(); // closes the frame with "outer" still open
  profiler.beginFrame();
  {
    ProfileScope again("again", false, false, profiler);
  }
  profiler.endFrame();
  const std::vector<ProfileEntry> rows = profiler.entries();
  CHECK(rowAt(rows, "frame/again") != nullptr);
}

TEST_CASE(profiler_table_text_lists_each_row_indented_with_a_dash_for_no_gpu) {
  std::vector<ProfileEntry> rows(3);
  rows[0].name = "frame";
  rows[0].cpuMs = 4.5;
  rows[0].cpuMax = 6.0;
  rows[1].name = "render";
  rows[1].depth = 1;
  rows[1].cpuMs = 1.25;
  rows[1].cpuMax = 2.0;
  rows[1].gpuMs = 2.5;
  rows[1].gpuMax = 3.0;
  rows[2].name = "opaque";
  rows[2].depth = 2;
  const std::vector<std::string> lines = Profiler::format(rows);
  CHECK_EQ(lines.size(), 4u); // a header, then a line per row
  CHECK(lines[0].find("cpu avg") != std::string::npos && lines[0].find("gpu max") != std::string::npos);
  CHECK(lines[1].find("frame") != std::string::npos && lines[1].find("4.500") != std::string::npos);
  CHECK(lines[1].find(" -") != std::string::npos);
  CHECK(lines[2].find("  render") != std::string::npos && lines[2].find("2.500") != std::string::npos);
  CHECK(lines[2].find(" -") == std::string::npos);
  CHECK(lines[3].find("    opaque") != std::string::npos);
}

TEST_CASE(profiler_command_line_has_the_profile_option) {
  const char *arguments[] = {"engine", "--benchmark", "2", "--profile"};
  const Engine::CommandLine parsed = Engine::parseCommandLine(4, const_cast<char **>(arguments));
  CHECK(parsed.profile && parsed.profileGpu);
  const char *cpuOnly[] = {"engine", "--benchmark", "--profile-cpu"};
  const Engine::CommandLine cpu = Engine::parseCommandLine(3, const_cast<char **>(cpuOnly));
  CHECK(cpu.profile && !cpu.profileGpu);
  CHECK_NEAR(parsed.benchmarkSeconds, 2.0f, 1e-6f);
  CHECK(parsed.arguments.empty());
  const char *without[] = {"engine", "--benchmark"};
  CHECK(!Engine::parseCommandLine(2, const_cast<char **>(without)).profile);
  CHECK(std::string(Engine::commandLineHelp()).find("--profile") != std::string::npos);
}

TEST_CASE(profiler_engine_frames_have_the_stages_and_the_main_gpu_passes) {
  engine.setSsao(true);
  engine.setProfiling(true);
  CHECK(engine.isProfiling());
  steps.step(24, []() {}); // the GPU's numbers come a few frames after the frames they time
  steps.step(1, [&engine]() {
    const std::vector<ProfileEntry> rows = engine.profile();
    for (const char *path : {"frame", "frame/update", "frame/update/physics", "frame/update/scripts", "frame/render",
                             "frame/render/scene", "frame/render/scene/opaque", "frame/render/scene/sky",
                             "frame/render/post", "frame/render/post/composite", "frame/render/game ui",
                             "frame/render/editor draw", "frame/swap"}) {
      const ProfileEntry *row = rowAt(rows, path);
      CHECK(row != nullptr);
      if (!row)
        continue;
      CHECK(row->cpuMs >= 0.0);
    }
    const ProfileEntry *frame = rowAt(rows, "frame");
    const ProfileEntry *render = rowAt(rows, "frame/render");
    const ProfileEntry *update = rowAt(rows, "frame/update");
    if (frame && render && update)
      CHECK(render->cpuMs + update->cpuMs <= frame->cpuMs + 1e-6);
    // The GPU rows, unless the driver cannot time (then the table says n/a, which is allowed)
    if (Profiler::global().gpuSupported()) {
      for (const char *path : {"frame/render", "frame/render/scene", "frame/render/scene/opaque",
                               "frame/render/scene/sky", "frame/render/post", "frame/render/post/composite",
                               "frame/render/game ui", "frame/render/ssao/depth prepass", "frame/render/ssao/ao"}) {
        const ProfileEntry *row = rowAt(rows, path);
        CHECK(row && row->hasGpu());
        if (row && row->hasGpu())
          CHECK(row->gpuMs >= 0.0 && row->gpuMax >= row->gpuMs - 1e-6);
      }
      const ProfileEntry *scene = rowAt(rows, "frame/render/scene");
      const ProfileEntry *opaque = rowAt(rows, "frame/render/scene/opaque");
      const ProfileEntry *sky = rowAt(rows, "frame/render/scene/sky");
      // A pass holds the passes inside it
      if (scene && opaque && sky && scene->hasGpu() && opaque->hasGpu() && sky->hasGpu())
        CHECK(opaque->gpuMs + sky->gpuMs <= scene->gpuMs + 0.05);
      CHECK(Profiler::global().history().size() > 5u);
    }
  });
  steps.step(1, [&engine]() {
    engine.setProfiling(false);
    CHECK(!engine.isProfiling());
  });
}

TEST_CASE(profiler_panel_toggle_turns_recording_on_without_the_api) {
  CHECK(!engine.isProfiling());
  engine.setState(Toggle::ShowStats, true); // the F5 overlay records too
  steps.step(4, []() {});
  steps.step(1, [&engine]() {
    const std::vector<ProfileEntry> rows = engine.profile();
    CHECK(rowAt(rows, "frame/render") != nullptr);
    CHECK(Toggle::ShowProfiler != Toggle::ShowStats);
    CHECK(toggleFromName("showProfiler").has_value());
  });
}
