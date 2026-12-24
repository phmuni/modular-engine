// The numbers of Settings > Performance and the stats overlay: averages that stay the same for half a second.

#include "describe.h"
#include "editor/editorUISystem.h"
#include "editor/frameStats.h"
#include "engine/engine.h"
#include "systems/render/renderSystem.h"
#include "testing.h"

using Count = FrameStats::Count;

TEST_CASE(frame_stats_show_averages_of_half_a_second) {
  FrameStats stats;
  FrameStats::Counts counts;
  // 100 frames a second whose draw calls go 10, 30, 10, 30...
  auto frame = [&](int i) {
    counts[Count::DrawCalls] = i % 2 == 0 ? 10.0 : 30.0;
    counts[Count::OcclusionMs] = 0.25;
    return stats.record(0.01f, 0.004f, counts);
  };
  for (int i = 0; i < 40; ++i)
    frame(i);
  CHECK_EQ(stats.shown().counts[Count::DrawCalls], 0.0); // half a second has not gone by
  int changes = 0, told = 0;
  double before = 0.0;
  for (int i = 40; i < 240; ++i) {
    told += frame(i) ? 1 : 0;
    changes += stats.shown().counts[Count::DrawCalls] != before ? 1 : 0;
    before = stats.shown().counts[Count::DrawCalls];
  }
  CHECK(changes >= 1 && changes <= 5); // in 2 seconds of frames that all differ
  CHECK(told >= 3 && told <= 5);
  CHECK_NEAR(before, 20.0, 0.5);
  CHECK_NEAR(stats.shown().counts[Count::OcclusionMs], 0.25, 1e-9);
  CHECK_NEAR(stats.shown().fps, 100.0f, 0.5f);

  // Nothing of one half second is left in the next
  for (int i = 0; i < 120; ++i)
    stats.record(0.01f, 0.004f, FrameStats::Counts());
  CHECK_EQ(stats.shown().counts[Count::DrawCalls], 0.0);
}

// The engine's own frames reach it
TEST_CASE(frame_stats_count_what_the_scene_draws) {
  engine.create("Box", Desc("box").at(0, 2, 0));
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  steps.until([&editor]() { return editor.frameStats().counts[Count::MeshesDrawn] >= 1.0; }, "a half second of frames",
              2000);
  steps.step(0, [&engine, &editor]() {
    const FrameStats::Counts &counts = editor.frameStats().counts;
    CHECK(counts[Count::DrawCalls] >= 1.0);
    CHECK(counts[Count::Triangles] >= 12.0);
    const RenderStats &last = engine.getSystemManager().getSystem<RenderSystem>().getRenderer().getLastFrameStats();
    CHECK_NEAR(counts[Count::Triangles], static_cast<double>(last.triangles), 0.5 * last.triangles);
  });
}
