// Ambient occlusion through the C++ API: its defaults and limits, and the scene's own radius and intensity, which the
// Skybox keeps and a scene file carries (the Lua side is tests/lua/ssao.lua).

#include "components/camera.h"
#include "components/skybox.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "picture.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>

TEST_CASE(ssao_defaults_and_clamping) {
  CHECK(engine.ssao());
  SsaoSettings settings = engine.ssaoSettings();
  CHECK_NEAR(settings.radius, 0.5f, 1e-6f);
  CHECK_NEAR(settings.intensity, 1.0f, 1e-6f);
  CHECK(settings.quality == SsaoQuality::Medium);
  CHECK(settings.halfResolution);
  CHECK(!engine.ssaoDebugView());

  settings.radius = 99.0f;
  settings.intensity = -3.0f;
  settings.quality = SsaoQuality::High;
  engine.setSsaoSettings(settings);
  CHECK_NEAR(engine.ssaoSettings().radius, SsaoSettings::kMaxRadius, 1e-6f);
  CHECK_NEAR(engine.ssaoSettings().intensity, 0.0f, 1e-6f);
  CHECK(engine.ssaoSettings().quality == SsaoQuality::High);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::Low), 8);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::Medium), 16);
  CHECK_EQ(ssaoSampleCount(SsaoQuality::High), 32);

  engine.setSsao(false);
  CHECK(!engine.ssao());
  steps.step(2, [&engine]() {
    engine.setSsao(true);
    CHECK(engine.ssao());
  });
  steps.step(2, [&engine]() { CHECK(engine.ssao()); });
}

TEST_CASE(ssao_scene_values_round_trip) {
  const std::string file = testing::tempDir("ssao") + "/ssao_scene.json";
  engine.setSkyColor(glm::vec3(0.1f)); // makes the scene's Skybox
  GameEntity sky = engine.find("Sky");
  CHECK(sky.valid());

  SsaoSettings settings;
  settings.radius = 1.5f;
  settings.intensity = 2.0f;
  engine.setSsaoSettings(settings); // lands in the scene's Skybox
  CHECK_NEAR(engine.get<Skybox>(sky.id()).ssaoRadius, 1.5f, 1e-6f);
  CHECK(testing::saveWholeScene(engine, file));

  settings.radius = 0.2f;
  settings.intensity = 0.5f;
  engine.setSsaoSettings(settings);
  CHECK_NEAR(engine.ssaoSettings().radius, 0.2f, 1e-6f);

  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    CHECK_NEAR(engine.ssaoSettings().radius, 1.5f, 1e-6f);
    CHECK_NEAR(engine.ssaoSettings().intensity, 2.0f, 1e-6f);
  });
}

// Both ways to compute it: a corner darkens, and ground with nothing over it does not
TEST_CASE(ssao_and_gtao_darken_corners_only) {
  const std::string dir = testing::tempDir("ssao_methods");
  CHECK(engine.ssaoSettings().method == AoMethod::Ssao);
  CHECK(aoMethodFromName("GTAO") == AoMethod::Gtao);
  CHECK(!aoMethodFromName("hbao"));
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.setState(Toggle::Bloom, false);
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
      engine.setSsao(shot.on);
      SsaoSettings settings;
      settings.radius = 1.0f;
      settings.method = shot.method;
      settings.quality = shot.quality;
      settings.halfResolution = shot.half;
      engine.setSsaoSettings(settings);
      CHECK(engine.ssaoSettings().method == shot.method);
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
