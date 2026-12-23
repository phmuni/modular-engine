// Ambient occlusion through the C++ API: its defaults and limits, and the scene's own radius and intensity, which the
// Skybox keeps and a scene file carries (the Lua side is tests/lua/ssao.lua).

#include "components/camera.h"
#include "components/skybox.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>

TEST_CASE(ssao_defaults_and_clamping) {
  CHECK(engine.graphics().ssao());
  SsaoSettings settings = engine.graphics().ssaoSettings();
  CHECK_NEAR(settings.radius, 0.5f, 1e-6f);
  CHECK_NEAR(settings.intensity, 1.0f, 1e-6f);
  CHECK(settings.quality == SsaoQuality::Medium);
  CHECK(settings.halfResolution);
  CHECK(!engine.editing().ssaoDebugView());

  settings.radius = 99.0f;
  settings.intensity = -3.0f;
  settings.quality = SsaoQuality::High;
  engine.graphics().setSsaoSettings(settings);
  CHECK_NEAR(engine.graphics().ssaoSettings().radius, SsaoSettings::kMaxRadius, 1e-6f);
  CHECK_NEAR(engine.graphics().ssaoSettings().intensity, 0.0f, 1e-6f);
  CHECK(engine.graphics().ssaoSettings().quality == SsaoQuality::High);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::Low), 8);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::Medium), 16);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::High), 32);

  engine.graphics().setSsao(false);
  CHECK(!engine.graphics().ssao());
  steps.step(2, [&engine]() {
    engine.graphics().setSsao(true);
    CHECK(engine.graphics().ssao());
  });
  steps.step(2, [&engine]() { CHECK(engine.graphics().ssao()); });
}

TEST_CASE(ssao_scene_values_round_trip) {
  const std::string file = testing::tempDir("ssao") + "/ssao_scene.json";
  engine.graphics().setSkyColor(glm::vec3(0.1f)); // makes the scene's Skybox
  GameEntity sky = engine.find("Sky");
  CHECK(sky.valid());

  SsaoSettings settings;
  settings.radius = 1.5f;
  settings.intensity = 2.0f;
  engine.graphics().setSsaoSettings(settings); // lands in the scene's Skybox
  CHECK_NEAR(engine.get<Skybox>(sky.id()).ssaoRadius, 1.5f, 1e-6f);
  CHECK(testing::saveWholeScene(engine, file));

  settings.radius = 0.2f;
  settings.intensity = 0.5f;
  engine.graphics().setSsaoSettings(settings);
  CHECK_NEAR(engine.graphics().ssaoSettings().radius, 0.2f, 1e-6f);

  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    CHECK_NEAR(engine.graphics().ssaoSettings().radius, 1.5f, 1e-6f);
    CHECK_NEAR(engine.graphics().ssaoSettings().intensity, 2.0f, 1e-6f);
  });
}

// Both ways to compute it: a corner darkens, and ground with nothing over it does not
TEST_CASE(ssao_and_gtao_darken_corners_only) {
  const std::string dir = testing::tempDir("ssao_methods");
  CHECK(engine.graphics().ssaoSettings().method == AoMethod::Ssao);
  CHECK(aoMethodFromName("GTAO") == AoMethod::Gtao);
  CHECK(!aoMethodFromName("hbao"));
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 4.0f, 6.0f), glm::vec3(0.0f, 0.5f, 0.0f));
    camera.fov = 60.0f;
    engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40));
    engine.create("Wall", Desc("box").at(0, 2, -0.5f).size(40, 4, 1));
  });
  struct Shot {
    const char *name;
    bool on;
    AoMethod method;
    SsaoQuality quality;
    bool half;
  };
  const Shot shots[] = {{"off", false, AoMethod::Ssao, SsaoQuality::Medium, true},
                        {"ssao", true, AoMethod::Ssao, SsaoQuality::Medium, true},
                        {"gtao", true, AoMethod::Gtao, SsaoQuality::Medium, true},
                        {"gtao_low", true, AoMethod::Gtao, SsaoQuality::Low, true},
                        {"gtao_high", true, AoMethod::Gtao, SsaoQuality::High, false}};
  for (const Shot &shot : shots) {
    steps.step(2, [&engine, shot]() {
      engine.graphics().setSsao(shot.on);
      SsaoSettings settings;
      settings.radius = 1.0f;
      settings.method = shot.method;
      settings.quality = shot.quality;
      settings.halfResolution = shot.half;
      engine.graphics().setSsaoSettings(settings);
      CHECK(engine.graphics().ssaoSettings().method == shot.method);
    });
    steps.step(3, [&engine, dir, shot]() { engine.captureScreenshot(dir + "/" + shot.name + ".bmp"); });
  }
  steps.step(2, [dir, shots]() {
    const Picture off = readPicture(dir + "/off.bmp");
    // Where the floor meets the wall: the darkest the column under the middle gets, against no AO
    auto darkest = [&off](const Picture &picture) {
      float least = 1.0f;
      for (float y = 0.3f; y < 0.8f; y += 0.005f)
        least = std::min(least, picture.brightness(0.5f, y, 0.002f) / std::max(off.brightness(0.5f, y, 0.002f), 1.0f));
      return least;
    };
    for (size_t i = 1; i < 5; ++i) {
      const Picture picture = readPicture(dir + "/" + shots[i].name + ".bmp");
      CHECK(darkest(picture) < 0.9f);
      CHECK_NEAR(picture.brightness(0.5f, 0.95f), off.brightness(0.5f, 0.95f), 4.0f);
      CHECK_NEAR(picture.brightness(0.1f, 0.9f), off.brightness(0.1f, 0.9f), 4.0f);
    }
  });
}

// The depth it is found from is drawn at its own size, and whole only when something else reads it: the picture is
// about the same either way, and in front of a wall a box keeps the wall's occlusion off itself (no halo along its
// edges)
TEST_CASE(ssao_from_a_depth_of_its_own_size) {
  const std::string dir = testing::tempDir("ssao_size");
  steps.step(0, [&engine]() {
    engine.setWindowSize(641, 361); // odd, so that half of it is not exact
    engine.setToggle(Toggle::Bloom, false);
    engine.graphics().setMsaa(0);
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 2.0f, 6.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    camera.fov = 60.0f;
    engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40));
    engine.create("Wall", Desc("box").at(0, 2, -3.5f).size(40, 8, 1));
    engine.create("Box", Desc("box").at(0, 1, 1).size(1, 2, 1));
  });
  auto render = [&engine]() -> RenderSystem & { return engine.getSystemManager().getSystem<RenderSystem>(); };
  auto renderWidth = [&engine]() { return engine.graphics().renderResolution().x; };
  steps.step(3, [&engine, render, renderWidth, dir]() {
    CHECK_EQ(gpu::descOf(render().depthPrepass().depth()).width, renderWidth() / 2);
    engine.captureScreenshot(dir + "/half.bmp");
  });
  steps.step(1, [&engine]() {
    // Hidden by the wall, but refraction reads the whole depth
    GameEntity glass = engine.create("Glass", Desc("box").at(0, 1.0f, -20.0f).size(1, 1, 1));
    engine.get<Model>(glass.id()).opacity = 0.5f;
    engine.get<Model>(glass.id()).occludable = false;
    glass.setRefraction(0.25f);
  });
  steps.step(3, [&engine, render, renderWidth, dir]() {
    CHECK_EQ(gpu::descOf(render().depthPrepass().depth()).width, renderWidth());
    engine.captureScreenshot(dir + "/whole.bmp");
  });
  steps.step(1, [&engine]() {
    engine.find("Glass").destroy();
    engine.setWindowSize(480, 270);
  });
  steps.step(3, [&engine, render, renderWidth]() {
    CHECK_EQ(gpu::descOf(render().depthPrepass().depth()).width, renderWidth() / 2);
    engine.setWindowSize(641, 361);
    SsaoSettings settings;
    settings.halfResolution = false;
    engine.graphics().setSsaoSettings(settings);
  });
  steps.step(3, [&engine, render, renderWidth, dir]() {
    CHECK_EQ(gpu::descOf(render().depthPrepass().depth()).width, renderWidth());
    engine.captureScreenshot(dir + "/full.bmp");
  });
  steps.step(1, [&engine]() { engine.graphics().setSsao(false); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [dir]() {
    const Picture half = readPicture(dir + "/half.bmp"), whole = readPicture(dir + "/whole.bmp");
    const Picture full = readPicture(dir + "/full.bmp"), off = readPicture(dir + "/off.bmp");
    auto compare = [](const Picture &a,
                      const Picture &b) { // the average difference, and how much of the picture is over 12 levels apart
      glm::vec2 result(0.0f);
      for (size_t i = 0; i < a.pixels.size(); ++i) {
        const glm::vec3 apart = glm::abs(a.pixels[i] - b.pixels[i]);
        const float most = std::max({apart.x, apart.y, apart.z});
        result += glm::vec2(most, most > 12.0f ? 1.0f : 0.0f) / static_cast<float>(a.pixels.size());
      }
      return result;
    };
    const glm::vec2 any = compare(half, off), one = compare(half, whole), two = compare(half, full);
    printf("[ssao] apart from none %.3f, %.3f%%; from a whole depth %.3f, %.3f%%; from full resolution %.3f, %.3f%%\n",
           any.x, any.y * 100.0f, one.x, one.y * 100.0f, two.x, two.y * 100.0f);
    CHECK(any.y > 0.005f);
    // Single pixels at the edges depend on the GPU: how many, not by how much
    CHECK(one.x < any.x * 0.5f);
    CHECK(one.y < any.y * 0.5f);
    CHECK(two.x < any.x * 0.5f);
    CHECK(two.y < any.y * 0.5f);
  });
}
