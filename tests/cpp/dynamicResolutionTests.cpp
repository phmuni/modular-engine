// Dynamic resolution: the controller against GPUs that behave in known ways (no GPU, so no real time is measured), and
// the engine's settings around it.

#include "engine/engine.h"
#include "rendering/dynamicResolution.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <cmath>
#include <functional>
#include <limits>

namespace {
// Runs `frames` frames on a GPU whose time at a scale is `cost(scale)`, and counts the changes of scale
int run(DynamicResolution &dynamic, int frames, const std::function<float(float)> &cost, float maxScale,
        const DynamicResolutionSettings &settings) {
  int changes = 0;
  for (int i = 0; i < frames; ++i) {
    const float drawn = dynamic.scale();
    if (dynamic.sample(cost(drawn), drawn, maxScale, settings) != drawn)
      ++changes;
  }
  return changes;
}

DynamicResolutionSettings at60() {
  DynamicResolutionSettings settings;
  settings.enabled = true;
  settings.minScale = 0.5f;
  return settings; // 16.67 ms a frame, 15 of them for the GPU
}
// Some time per frame whatever the resolution, and some per pixel
std::function<float(float)> gpuMs(float fixedMs, float fullMs) {
  return [=](float scale) { return fixedMs + fullMs * scale * scale; };
}
} // namespace

TEST_CASE(dynamic_resolution_leaves_a_fast_gpu_alone) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  CHECK_EQ(run(dynamic, 1000, gpuMs(2.0f, 10.0f), 1.0f, at60()), 0);
  CHECK_NEAR(dynamic.scale(), 1.0f, 1e-6f);
}

TEST_CASE(dynamic_resolution_drops_until_the_frame_fits_and_settles) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  const auto cost = gpuMs(3.0f, 20.0f); // 23 ms at full size
  run(dynamic, 200, cost, 1.0f, at60());
  CHECK(cost(dynamic.scale()) <= 15.0f);
  CHECK(dynamic.scale() > 0.65f);                      // and no further than it has to
  CHECK_EQ(run(dynamic, 2000, cost, 1.0f, at60()), 0); // no swinging around the budget
}

TEST_CASE(dynamic_resolution_climbs_back_when_the_load_goes) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  run(dynamic, 300, gpuMs(3.0f, 25.0f), 1.0f, at60());
  CHECK(dynamic.scale() < 0.8f);
  const int climbs = run(dynamic, 2000, gpuMs(2.0f, 6.0f), 1.0f, at60());
  CHECK_NEAR(dynamic.scale(), 1.0f, 1e-6f);
  CHECK(climbs <= 3); // each change of scale costs about a frame
}

TEST_CASE(dynamic_resolution_stays_within_its_limits) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  DynamicResolutionSettings settings = at60();
  settings.minScale = 0.7f;
  run(dynamic, 60, gpuMs(0.0f, 200.0f), 1.0f, settings);
  CHECK_NEAR(dynamic.scale(), 0.7f, 1e-4f);

  // The player's render scale is the ceiling, between two steps too, and choosing another starts over from it
  run(dynamic, 1000, gpuMs(0.0f, 1.0f), 0.83f, settings);
  CHECK_NEAR(dynamic.scale(), 0.83f, 1e-4f);
  run(dynamic, 60, gpuMs(0.0f, 200.0f), 0.83f, settings);
  CHECK_NEAR(dynamic.scale(), 0.7f, 1e-4f);
  run(dynamic, 3000, gpuMs(0.0f, 1.0f), 0.83f, settings);
  CHECK_NEAR(dynamic.scale(), 0.83f, 1e-4f);
  // A render scale below the lowest allowed is left alone
  run(dynamic, 200, gpuMs(0.0f, 200.0f), 0.6f, settings);
  CHECK_NEAR(dynamic.scale(), 0.6f, 1e-4f);
}

TEST_CASE(dynamic_resolution_ignores_one_slow_frame_and_late_results) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  const DynamicResolutionSettings settings = at60();
  for (int i = 0; i < 600; ++i)
    dynamic.sample(i % 20 == 0 ? 80.0f : 8.0f, 1.0f, 1.0f, settings); // a hitch now and then
  CHECK_NEAR(dynamic.scale(), 1.0f, 1e-6f);
  for (int i = 0; i < 600; ++i)
    dynamic.sample(80.0f, 0.7f, 1.0f, settings); // of frames drawn at another scale
  CHECK_NEAR(dynamic.scale(), 1.0f, 1e-6f);
  for (float bad : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
    for (int i = 0; i < 100; ++i)
      dynamic.sample(bad, 1.0f, 1.0f, settings);
  CHECK_NEAR(dynamic.scale(), 1.0f, 1e-6f);
}

TEST_CASE(dynamic_resolution_does_not_blur_a_frame_it_cannot_speed_up) {
  DynamicResolution dynamic;
  dynamic.reset(1.0f);
  const auto cpuBound = gpuMs(25.0f, 0.0f);
  int lowered = 0;
  for (int i = 0; i < 3000; ++i) {
    dynamic.sample(cpuBound(1.0f), dynamic.scale(), 1.0f, at60());
    lowered += dynamic.scale() < 1.0f ? 1 : 0;
  }
  CHECK(lowered < 400); // short tries, far apart
}

TEST_CASE(dynamic_resolution_follows_the_target) {
  DynamicResolution at60Fps, at120Fps;
  at60Fps.reset(1.0f);
  at120Fps.reset(1.0f);
  DynamicResolutionSettings fast = at60();
  fast.targetFps = 120.0f;
  run(at60Fps, 300, gpuMs(0.0f, 12.0f), 1.0f, at60());
  run(at120Fps, 300, gpuMs(0.0f, 12.0f), 1.0f, fast);
  CHECK_NEAR(at60Fps.scale(), 1.0f, 1e-6f);
  CHECK(at120Fps.scale() < 0.85f);
}

TEST_CASE(dynamic_resolution_engine_settings) {
  CHECK(!engine.graphics().dynamicResolution().enabled); // off by default
  DynamicResolutionSettings settings;
  settings.enabled = true;
  settings.targetFps = 5000.0f;
  settings.minScale = 0.1f;
  engine.graphics().setDynamicResolution(settings);
  CHECK_NEAR(engine.graphics().dynamicResolution().targetFps, 240.0f, 1e-6f);
  CHECK_NEAR(engine.graphics().dynamicResolution().minScale, 0.5f, 1e-6f);
  settings.targetFps = settings.minScale = std::numeric_limits<float>::quiet_NaN();
  engine.graphics().setDynamicResolution(settings);
  CHECK_NEAR(engine.graphics().dynamicResolution().targetFps, 60.0f, 1e-6f);
  CHECK(std::isfinite(engine.graphics().dynamicResolution().minScale));

  // This run is deterministic: however slow the GPU is, it draws at the render scale
  settings.targetFps = 240.0f;
  engine.graphics().setDynamicResolution(settings);
  steps.step(60, [&engine]() {
    CHECK_NEAR(engine.graphics().currentRenderScale(), 1.0f, 1e-6f);
    Renderer &renderer = engine.getSystemManager().getSystem<RenderSystem>().getRenderer();
    const glm::ivec2 full = engine.graphics().renderResolution();
    renderer.setDrawScale(0.5f); // what it would do
    CHECK_NEAR(engine.graphics().currentRenderScale(), 0.5f, 1e-6f);
    CHECK_NEAR(engine.graphics().renderScale(), 1.0f, 1e-6f); // the player's own stays
    CHECK_EQ(engine.graphics().renderResolution().x, (full.x + 1) / 2);
    renderer.setDrawScale(1.5f);
    CHECK_NEAR(engine.graphics().currentRenderScale(), 1.0f, 1e-6f); // never above it
    renderer.setDrawScale(0.5f);
    engine.graphics().setDynamicResolution(DynamicResolutionSettings{});
    CHECK_NEAR(engine.graphics().currentRenderScale(), 1.0f, 1e-6f); // off: back to it
  });
}
