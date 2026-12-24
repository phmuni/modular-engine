// Screen-space reflections (SSR): defaults and clamping, scene round-trip and type checks, zero impact when off,
// glossy reflection of on-screen emissive geometry, rough surface bypass, off-screen probe/sky fallback, camera-change
// history reset, compatibility with TAA/MSAA/FXAA/FSR/renderScale/SSAO/resize, transparent and unlit exclusion, probe
// capture exclusion, and custom shader texture limit.

#include "components/camera.h"
#include "components/cubemap.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/skybox.h"
#include "describe.h"
#include "engine/engine.h"
#include "engine/playerSettings.h"
#include "picture.h"
#include "rendering/resources/material.h"
#include "systems/app/cameraSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>

namespace {
RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }
ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }

bool allFinite(const Picture &pic) {
  for (const glm::vec3 &p : pic.pixels)
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
      return false;
  return !pic.pixels.empty();
}

bool identicalPictures(const Picture &a, const Picture &b) {
  if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
    return false;
  for (size_t i = 0; i < a.pixels.size(); ++i)
    if (a.pixels[i] != b.pixels[i])
      return false;
  return true;
}

float maxChannelDiff(const Picture &a, const Picture &b) {
  if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
    return 999.0f;
  float worst = 0.0f;
  for (size_t i = 0; i < a.pixels.size(); ++i) {
    const glm::vec3 d = glm::abs(a.pixels[i] - b.pixels[i]);
    worst = std::max({worst, d.x, d.y, d.z});
  }
  return worst;
}

// Average color in a small patch around (x, y) in normalized screen coordinates (top-left origin).
glm::vec3 averagePatch(const Picture &pic, float x, float y, float radius = 0.02f) {
  glm::vec3 sum(0.0f);
  int count = 0;
  for (int j = -3; j <= 3; ++j)
    for (int i = -3; i <= 3; ++i) {
      sum += pic.at(x + radius * static_cast<float>(i) / 3.0f, y + radius * static_cast<float>(j) / 3.0f);
      ++count;
    }
  return sum / static_cast<float>(std::max(count, 1));
}

// Builds a mirror-like (or configurable roughness) floor with a bright red emissive box standing on it, viewed from
// above at an angle so the reflection of the box lands in the lower-middle of the screen.
void buildMirrorBoxScene(Engine &engine, float floorRoughness = 0.05f, float floorMetallic = 1.0f) {
  engine.setWindowSize(640, 360);
  engine.setToggle(Toggle::Bloom, false);
  engine.setToggle(Toggle::Shadows, false);
  engine.graphics().setSkyColor(glm::vec3(0.02f, 0.03f, 0.05f));

  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(glm::vec3(0.0f, 2.2f, 5.5f), glm::vec3(0.0f, 0.2f, 0.0f));
  camera.fov = 55.0f;

  GameEntity floor = engine.create("Floor", Desc("box").at(0, -0.25f, 0).size(20, 0.5f, 20).color(0.95f, 0.95f, 0.95f));
  floor.setRoughness(floorRoughness);
  floor.setMetallic(floorMetallic);

  GameEntity box =
      engine.create("RedBox", Desc("box").at(0, 1.0f, -1.0f).size(1.6f, 2.0f, 1.6f).color(1.0f, 0.05f, 0.05f));
  box.setEmission(glm::vec3(1.0f, 0.04f, 0.04f), 4.0f);
  box.setRoughness(0.9f);
}

// Finds the strongest red-minus-blue response in the floor region below the box (x ~ 0.5, y in [0.58, 0.88]).
float floorReflectionRedness(const Picture &pic) {
  float best = 0.0f;
  for (float y = 0.58f; y <= 0.88f; y += 0.02f) {
    const glm::vec3 c = averagePatch(pic, 0.5f, y, 0.015f);
    best = std::max(best, c.r - std::max(c.g, c.b));
  }
  return best;
}

void writeFile(const std::string &path, const std::string &contents) {
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  std::ofstream out(path, std::ios::binary);
  out << contents;
}

void writeSolidBmp(const std::string &path, uint8_t r, uint8_t g, uint8_t b) {
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  SDL_Surface *surface = SDL_CreateSurface(4, 4, SDL_PIXELFORMAT_RGBA32);
  const SDL_PixelFormatDetails *fmt = SDL_GetPixelFormatDetails(surface->format);
  SDL_FillSurfaceRect(surface, nullptr, SDL_MapRGBA(fmt, nullptr, r, g, b, 255));
  SDL_SaveBMP(surface, path.c_str());
  SDL_DestroySurface(surface);
}

void setSceneSsr(Engine &engine, bool enabled) {
  engine.getComponentManager().forEachComponent<Skybox>([&](Entity, Skybox &sky) { sky.ssrEnabled = enabled; });
}
} // namespace

TEST_CASE(ssr_defaults_and_clamping) {
  CHECK(engine.graphics().ssr());
  CHECK(!engine.editing().ssrDebugView());

  const SsrSettings defaults = engine.graphics().ssrSettings();
  CHECK(defaults.quality == SsrQuality::Medium);
  CHECK_NEAR(defaults.maxDistance, 30.0f, 1e-6f);
  CHECK_NEAR(defaults.thickness, 0.3f, 1e-6f);
  CHECK_NEAR(defaults.maxRoughness, 0.5f, 1e-6f);
  CHECK_NEAR(defaults.intensity, 1.0f, 1e-6f);
  CHECK(defaults.halfResolution);
  CHECK_EQ(ssrStepCount(SsrQuality::Low), 16);
  CHECK_EQ(ssrStepCount(SsrQuality::Medium), 32);
  CHECK_EQ(ssrStepCount(SsrQuality::High), 64);

  const float nan = std::numeric_limits<float>::quiet_NaN();
  SsrSettings bad;
  bad.maxDistance = nan;
  bad.thickness = -5.0f;
  bad.maxRoughness = 99.0f;
  bad.intensity = nan;
  bad.quality = SsrQuality::High;
  bad.halfResolution = false;
  engine.graphics().setSsrSettings(bad);

  const SsrSettings clamped = engine.graphics().ssrSettings();
  CHECK_NEAR(clamped.maxDistance, 30.0f, 1e-6f);
  CHECK_NEAR(clamped.thickness, SsrSettings::kMinThickness, 1e-6f);
  CHECK_NEAR(clamped.maxRoughness, SsrSettings::kMaxMaxRoughness, 1e-6f);
  CHECK_NEAR(clamped.intensity, 1.0f, 1e-6f);
  CHECK(clamped.quality == SsrQuality::High);
  CHECK(!clamped.halfResolution);

  SsrSettings high;
  high.maxDistance = 5000.0f;
  high.thickness = 100.0f;
  high.maxRoughness = -2.0f;
  high.intensity = -1.0f;
  engine.graphics().setSsrSettings(high);
  const SsrSettings clamped2 = engine.graphics().ssrSettings();
  CHECK_NEAR(clamped2.maxDistance, SsrSettings::kMaxMaxDistance, 1e-6f);
  CHECK_NEAR(clamped2.thickness, SsrSettings::kMaxThickness, 1e-6f);
  CHECK_NEAR(clamped2.maxRoughness, 0.0f, 1e-6f);
  CHECK_NEAR(clamped2.intensity, 0.0f, 1e-6f);
}

TEST_CASE(ssr_scene_values_round_trip) {
  const std::string dir = testing::tempDir("ssr_roundtrip");
  const std::string file = dir + "/ssr_scene.json";
  const std::string badFile = dir + "/ssr_bad_types.json";

  engine.graphics().setSkyColor(glm::vec3(0.05f));
  SsrSceneSettings custom;
  custom.maxDistance = 42.0f;
  custom.thickness = 0.45f;
  custom.maxRoughness = 0.35f;
  custom.intensity = 0.8f;
  engine.getComponentManager().forEachComponent<Skybox>([&](Entity, Skybox &sky) {
    sky.ssrEnabled = true;
    sky.ssr = custom;
  });
  CHECK(testing::saveWholeScene(engine, file));

  // Change values in memory, then reload the saved scene
  setSceneSsr(engine, false);
  engine.getComponentManager().forEachComponent<Skybox>([&](Entity, Skybox &sky) { sky.ssr = SsrSceneSettings{}; });
  CHECK(!engine.graphics().ssrActive());

  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "saved SSR scene to load", 300);
  steps.step(1, [&engine, badFile]() {
    CHECK(engine.graphics().ssrActive());
    const SsrSettings loaded = engine.graphics().ssrSettings();
    CHECK_NEAR(loaded.maxDistance, 42.0f, 1e-4f);
    CHECK_NEAR(loaded.thickness, 0.45f, 1e-4f);
    CHECK_NEAR(loaded.maxRoughness, 0.35f, 1e-4f);
    CHECK_NEAR(loaded.intensity, 0.8f, 1e-4f);

    // Write a scene with wrong field types in Skybox.ssr: must warn and keep defaults without crashing
    writeFile(badFile, R"({
      "format": "keep-scene",
      "version": 2,
      "entities": [
        {
          "name": "Sky",
          "components": {
            "Skybox": {
              "color": [0.05, 0.05, 0.05],
              "ssr": {
                "enabled": "yes",
                "quality": 99,
                "maxDistance": "far",
                "thickness": true,
                "maxRoughness": [],
                "intensity": "bright",
                "halfResolution": 42
              }
            }
          }
        }
      ]
    })");
    engine.loadScene(badFile);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "bad-type SSR scene to load", 300);
  steps.step(1, [&engine]() {
    CHECK(!engine.graphics().ssrActive());
    const SsrSettings fallback = engine.graphics().ssrSettings();
    CHECK(fallback.quality == SsrQuality::Medium);
    CHECK_NEAR(fallback.maxDistance, 30.0f, 1e-6f);
    CHECK_NEAR(fallback.thickness, 0.3f, 1e-6f);
    CHECK_NEAR(fallback.maxRoughness, 0.5f, 1e-6f);
    CHECK_NEAR(fallback.intensity, 1.0f, 1e-6f);
    CHECK(fallback.halfResolution);
  });
}

TEST_CASE(ssr_off_changes_nothing) {
  const std::string dir = testing::tempDir("ssr_off");
  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine);
    CHECK(!engine.graphics().ssrActive());
  });
  steps.step(3, [&engine, dir]() {
    CHECK(!renderOf(engine).ssrTexture());
    CHECK(!renderOf(engine).depthPrepass().surface());
    engine.captureScreenshot(dir + "/never_on.bmp");
  });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(3, [&engine]() {
    CHECK(renderOf(engine).ssrTexture());
    CHECK(renderOf(engine).depthPrepass().surface());
    setSceneSsr(engine, false);
  });
  steps.step(3, [&engine, dir]() {
    CHECK(!renderOf(engine).ssrTexture());
    CHECK(!renderOf(engine).depthPrepass().surface());
    engine.captureScreenshot(dir + "/after_off.bmp");
  });
  steps.step(1, [dir]() {
    const Picture a = readPicture(dir + "/never_on.bmp");
    const Picture b = readPicture(dir + "/after_off.bmp");
    CHECK(identicalPictures(a, b));
  });
}

TEST_CASE(ssr_reflects_what_is_on_the_screen) {
  const std::string dir = testing::tempDir("ssr_reflect");
  steps.step(0, [&engine]() { buildMirrorBoxScene(engine, 0.05f, 1.0f); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp");
    const Picture on = readPicture(dir + "/on.bmp");
    CHECK(allFinite(on));
    const float offRed = floorReflectionRedness(off);
    const float onRed = floorReflectionRedness(on);
    CHECK(offRed < 15.0f);
    CHECK(onRed > 60.0f);
  });
}

TEST_CASE(ssr_leaves_rough_surfaces_alone) {
  const std::string dir = testing::tempDir("ssr_rough");
  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine, 0.9f, 1.0f);
    engine.graphics().setSsao(
        false); // with SSR it is found from a depth of another size, which is not what this looks at
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp");
    const Picture on = readPicture(dir + "/on.bmp");
    CHECK(maxChannelDiff(off, on) <= 3.0f);
  });
}

TEST_CASE(ssr_falls_back_to_the_probes) {
  const std::string dir = testing::tempDir("ssr_fallback");
  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    // A zero-intensity light disables the default no-light ambient so the floor reflects only the blue sky IBL
    const Light none = Light::directional(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 0.0f);
    engine.entities().create("NoLight").withTransform(glm::vec3(0.0f, 10.0f, 0.0f)).withLight(none).build();
    engine.graphics().setSkyColor(glm::vec3(0.15f, 0.25f, 0.55f));
    // Look steeply down at the floor so the red box is completely above the viewport
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 3.0f, 4.0f), glm::vec3(0.0f, 0.0f, 3.8f));
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp");
    const Picture on = readPicture(dir + "/on.bmp");
    CHECK(allFinite(on));
    CHECK(maxChannelDiff(off, on) <= 4.0f);
    // The floor still reflects the blue sky/environment, not black or saturated garbage
    const glm::vec3 center = averagePatch(on, 0.5f, 0.5f);
    CHECK(center.b > 40.0f);
    CHECK(center.b > center.r);
    CHECK(center.r < 200.0f);
  });
}

TEST_CASE(ssr_no_history_after_a_camera_change) {
  const std::string dir = testing::tempDir("ssr_cam_change");
  auto camB = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, camB]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    Camera second;
    second.lookAt(glm::vec3(0.0f, 2.2f, 5.5f), glm::vec3(0.0f, 0.2f, 0.0f));
    second.fov = 55.0f;
    *camB = engine.entities().create("CameraB").withTransform(glm::vec3(0.0f)).withComponent<Camera>(second).build();
    setSceneSsr(engine, true);
  });
  // Warm up on TestCamera, then switch to CameraB and capture its very first rendered frame (no SSR history yet)
  steps.step(3, [&engine, camB, dir]() {
    engine.getSystemManager().getSystem<CameraSystem>().setActiveCamera(*camB);
    engine.captureScreenshot(dir + "/first_frame.bmp");
  });
  // Subsequent frames with CameraB rebuild history and show the reflection
  steps.step(2, [&engine, dir]() { engine.captureScreenshot(dir + "/later_frame.bmp"); });
  steps.step(1, [dir]() {
    const Picture first = readPicture(dir + "/first_frame.bmp");
    const Picture later = readPicture(dir + "/later_frame.bmp");
    CHECK(floorReflectionRedness(first) < 15.0f);
    CHECK(floorReflectionRedness(later) > 60.0f);
  });
}

TEST_CASE(ssr_with_the_other_options) {
  const std::string dir = testing::tempDir("ssr_combos");
  struct Config {
    const char *name;
    bool taa;
    int msaa;
    bool fxaa;
    bool fsr;
    float renderScale;
    bool ssao;
    bool halfRes;
    int width;
    int height;
  };
  const Config configs[] = {
      {"msaa0_ssao_off", false, 0, false, false, 1.0f, false, true, 640, 360},
      {"msaa2_taa_half", true, 2, false, false, 1.0f, true, true, 640, 360},
      {"msaa4_fxaa_full", false, 4, true, false, 1.0f, true, false, 640, 360},
      {"fsr_scale05_resize", false, 0, false, true, 0.5f, true, true, 800, 450},
  };

  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    setSceneSsr(engine, true);
  });

  for (const Config &cfg : configs) {
    steps.step(1, [&engine, cfg]() {
      engine.setWindowSize(cfg.width, cfg.height);
      engine.graphics().setTaa(cfg.taa);
      engine.graphics().setMsaa(cfg.msaa);
      engine.graphics().setFxaa(cfg.fxaa);
      engine.graphics().setFsr(cfg.fsr);
      engine.graphics().setRenderScale(cfg.renderScale);
      engine.graphics().setSsao(cfg.ssao);
      SsrSettings ssr = engine.graphics().ssrSettings();
      ssr.halfResolution = cfg.halfRes;
      engine.graphics().setSsrSettings(ssr);
    });
    steps.step(4, [&engine, dir, cfg]() { engine.captureScreenshot(dir + "/" + cfg.name + ".bmp"); });
  }

  steps.step(1, [dir, configs]() {
    for (const Config &cfg : configs) {
      const Picture pic = readPicture(dir + "/" + cfg.name + ".bmp");
      CHECK(allFinite(pic));
      CHECK(floorReflectionRedness(pic) > 40.0f);
    }
  });
}

TEST_CASE(ssr_ignores_unlit) {
  const std::string dir = testing::tempDir("ssr_unlit");
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.02f, 0.02f, 0.04f));

    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 2.2f, 5.5f), glm::vec3(0.0f, 0.2f, 0.0f));
    camera.fov = 55.0f;

    GameEntity unlit =
        engine.create("UnlitFloor", Desc("box").at(0.0f, -0.25f, 0).size(12.0f, 0.5f, 12.0f).color(0.25f, 0.25f, 0.3f));
    unlit.setRoughness(0.05f);
    unlit.setMetallic(1.0f);
    unlit.setUnlit(true);

    GameEntity box =
        engine.create("RedBox", Desc("box").at(0, 1.2f, -1.0f).size(5.0f, 2.0f, 1.2f).color(1.0f, 0.05f, 0.05f));
    box.setEmission(glm::vec3(1.0f, 0.04f, 0.04f), 4.0f);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp");
    const Picture on = readPicture(dir + "/on.bmp");
    CHECK(maxChannelDiff(off, on) <= 2.0f);
  });
}

TEST_CASE(ssr_on_water_and_glass) {
  const std::string dir = testing::tempDir("ssr_trans");
  const std::string noSsrShader = dir + "/no_ssr_blend.glsl";
  auto water = std::make_shared<GameEntity>();
  steps.step(0, [&engine, water, noSsrShader]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.02f, 0.02f, 0.04f));

    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 2.2f, 5.5f), glm::vec3(0.0f, 0.2f, 0.0f));
    camera.fov = 55.0f;

    // Dark rough floor beneath the transparent plane
    GameEntity floor =
        engine.create("DarkFloor", Desc("box").at(0, -0.7f, 0).size(20, 0.4f, 20).color(0.04f, 0.04f, 0.05f));
    floor.setRoughness(0.95f);

    // Transparent glossy plane (alpha 0.5, roughness 0.05)
    *water = engine.create("GlassPlane", Desc("box").at(0, -0.1f, 0).size(12, 0.2f, 12).color(0.9f, 0.9f, 0.95f));
    water->setRoughness(0.05f);
    water->setMetallic(1.0f);
    engine.get<Model>(water->id()).opacity = 0.5f;

    // Bright red emissive box standing at its far edge
    GameEntity box =
        engine.create("RedBox", Desc("box").at(0, 1.0f, -1.0f).size(1.6f, 2.0f, 1.6f).color(1.0f, 0.05f, 0.05f));
    box.setEmission(glm::vec3(1.0f, 0.04f, 0.04f), 4.0f);
    box.setRoughness(0.9f);

    writeFile(noSsrShader, R"(
#pragma blend
#pragma noscreenreflections
void surface(inout Surface s) {
    s.roughness = 0.05;
    s.metallic = 1.0;
    s.alpha = 0.5;
}
)");
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/off.bmp"); });
  steps.step(1, [&engine]() { setSceneSsr(engine, true); });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/on.bmp"); });
  steps.step(1, [water]() { water->setScreenReflections(false); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/flag_off.bmp"); });
  steps.step(1, [water, noSsrShader]() {
    water->setScreenReflections(true);
    water->setShader(noSsrShader);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/pragma_off.bmp"); });
  steps.step(1, [dir]() {
    const Picture off = readPicture(dir + "/off.bmp");
    const Picture on = readPicture(dir + "/on.bmp");
    const Picture flagOff = readPicture(dir + "/flag_off.bmp");
    const Picture pragmaOff = readPicture(dir + "/pragma_off.bmp");
    CHECK(floorReflectionRedness(off) < 15.0f);
    CHECK(floorReflectionRedness(on) > 40.0f);
    CHECK(maxChannelDiff(off, flagOff) <= 3.0f);
    CHECK(floorReflectionRedness(pragmaOff) < 15.0f);
  });
}

TEST_CASE(ssr_no_copy_without_need) {
  auto plane = std::make_shared<GameEntity>();
  auto countBefore = std::make_shared<uint64_t>(0);
  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    setSceneSsr(engine, true);
  });
  // Opaque-only scene: zero opaque copies
  steps.step(3, [&engine, plane, countBefore]() {
    CHECK_EQ(renderOf(engine).opaqueCopyCount(), uint64_t(0));
    // Add a transparent plane with screenReflections = false: still zero copies
    *plane = engine.create("NoSsrGlass", Desc("box").at(0, 0.3f, 1.0f).size(4, 0.1f, 4).color(0.5f, 0.5f, 0.6f));
    plane->setRoughness(0.05f);
    plane->setScreenReflections(false);
    engine.get<Model>(plane->id()).opacity = 0.5f;
    *countBefore = renderOf(engine).opaqueCopyCount();
  });
  steps.step(3, [&engine, plane, countBefore]() {
    CHECK_EQ(renderOf(engine).opaqueCopyCount(), *countBefore);
    // Re-enable screenReflections on the transparent plane: copy now runs
    plane->setScreenReflections(true);
  });
  steps.step(2, [&engine, countBefore]() { CHECK(renderOf(engine).opaqueCopyCount() > *countBefore); });
}

TEST_CASE(refraction_bends_what_is_behind) {
  const std::string dir = testing::tempDir("ssr_refract");
  auto pane = std::make_shared<GameEntity>();
  steps.step(0, [&engine, pane]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.02f, 0.02f, 0.03f));

    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 3.0f, 5.5f), glm::vec3(0.0f, 0.0f, 0.0f));
    camera.fov = 50.0f;

    // Alternating white and dark horizontal stripes on the floor at y = -1.5
    for (int i = -6; i <= 6; ++i) {
      const bool bright = (i & 1) == 0;
      const float c = bright ? 1.0f : 0.02f;
      GameEntity stripe = engine.create(
          "Stripe" + std::to_string(i),
          Desc("box").at(0.0f, -1.5f, static_cast<float>(i) * 0.55f).size(12.0f, 0.1f, 0.52f).color(c, c, c));
      if (bright)
        stripe.setEmission(glm::vec3(1.0f), 1.5f);
      stripe.setRoughness(0.95f);
    }

    // Bright green object IN FRONT of the transparent pane (should never leak into the pane's refracted interior)
    GameEntity blocker =
        engine.create("FrontGreen", Desc("box").at(1.2f, 1.4f, 3.4f).size(0.7f, 0.7f, 0.3f).color(0.0f, 1.0f, 0.0f));
    blocker.setEmission(glm::vec3(0.0f, 1.0f, 0.0f), 4.0f);

    // Transparent horizontal plane at y = 0.0 (depthBehind = 1.5)
    *pane =
        engine.create("RefractPane", Desc("box").at(0.0f, 0.0f, 0.0f).size(8.0f, 0.05f, 8.0f).color(1.0f, 1.0f, 1.0f));
    pane->setRoughness(0.9f);
    engine.get<Model>(pane->id()).opacity = 0.05f;
  });

  // 1) refraction = 0 (SSR off): baseline standard blending, zero opaque copies
  steps.step(3, [&engine, dir]() {
    CHECK_EQ(renderOf(engine).opaqueCopyCount(), uint64_t(0));
    engine.captureScreenshot(dir + "/zero.bmp");
  });
  // 2) refraction = 0.6 at shallow depth (y = -1.2 -> depthBehind ~ 0.3)
  steps.step(1, [pane]() {
    pane->setPosition(glm::vec3(0.0f, -1.2f, 0.0f));
    pane->setRefraction(0.6f);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/shallow.bmp"); });
  // 3) refraction = 0.6 at deeper depth (y = 0.4 -> depthBehind ~ 1.9)
  steps.step(1, [pane]() { pane->setPosition(glm::vec3(0.0f, 0.4f, 0.0f)); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/deep.bmp"); });
  // 4) back to refraction = 0 at y = 0.0: matches baseline
  steps.step(1, [pane]() {
    pane->setPosition(glm::vec3(0.0f, 0.0f, 0.0f));
    pane->setRefraction(0.0f);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/zero_again.bmp"); });

  steps.step(1, [dir]() {
    const Picture zero = readPicture(dir + "/zero.bmp");
    const Picture shallow = readPicture(dir + "/shallow.bmp");
    const Picture deep = readPicture(dir + "/deep.bmp");
    const Picture zeroAgain = readPicture(dir + "/zero_again.bmp");
    CHECK(identicalPictures(zero, zeroAgain));

    // Measure average pixel difference from baseline in the central pane region (away from the green blocker)
    auto meanDiff = [](const Picture &a, const Picture &b) {
      float sum = 0.0f;
      int n = 0;
      for (float y = 0.45f; y <= 0.75f; y += 0.02f)
        for (float x = 0.30f; x <= 0.50f; x += 0.02f) {
          const glm::vec3 d = glm::abs(a.at(x, y) - b.at(x, y));
          sum += (d.r + d.g + d.b) / 3.0f;
          ++n;
        }
      return sum / static_cast<float>(std::max(n, 1));
    };
    const float diffShallow = meanDiff(zero, shallow);
    const float diffDeep = meanDiff(zero, deep);
    CHECK(diffDeep > 12.0f);
    CHECK(diffDeep > diffShallow);

    // Ensure the foreground green box did not leak into the pane pixels beside it
    int greenLeak = 0;
    for (float y = 0.35f; y <= 0.75f; y += 0.02f) {
      const glm::vec3 p = deep.at(0.45f, y);
      if (p.g > p.r + 40.0f && p.g > p.b + 40.0f)
        ++greenLeak;
    }
    CHECK_EQ(greenLeak, 0);
  });
}

// What refracts reads what is behind it instead of blending over it: bending next to nothing, it looks the same
TEST_CASE(refraction_of_almost_nothing_looks_like_blending) {
  const std::string dir = testing::tempDir("ssr_refract_none");
  auto pane = std::make_shared<GameEntity>();
  steps.step(0, [&engine, pane]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 3.0f, 5.5f), glm::vec3(0.0f));
    for (int i = -3; i <= 3; ++i)
      engine.create("Tile" + std::to_string(i), Desc("box")
                                                    .at(static_cast<float>(i) * 1.5f, -1.5f, 0.0f)
                                                    .size(1.5f, 0.1f, 12.0f)
                                                    .color(i & 1 ? 0.9f : 0.1f, 0.4f, 0.2f));
    *pane = engine.create("Pane", Desc("box").at(0, 0, 0).size(4.0f, 0.05f, 4.0f).color(0.2f, 0.5f, 1.0f));
    pane->setRoughness(0.9f);
    engine.get<Model>(pane->id()).opacity = 0.4f;
  });
  for (const int samples : {0, 4}) {
    const std::string name = dir + "/" + std::to_string(samples);
    steps.step(3, [&engine, pane, samples]() {
      engine.graphics().setMsaa(samples);
      pane->setRefraction(0.0f);
    });
    steps.step(3, [&engine, name]() { engine.captureScreenshot(name + "blended.bmp"); });
    steps.step(3, [pane]() { pane->setRefraction(0.0001f); });
    steps.step(3, [&engine, name]() { engine.captureScreenshot(name + "refracted.bmp"); });
    steps.step(1, [name]() {
      const Picture blended = readPicture(name + "blended.bmp"), refracted = readPicture(name + "refracted.bmp");
      for (float y = 0.40f; y <= 0.60f; y += 0.02f)
        for (float x = 0.35f; x <= 0.65f; x += 0.02f) {
          const glm::vec3 off = glm::abs(blended.at(x, y) - refracted.at(x, y));
          CHECK(std::max({off.r, off.g, off.b}) <= 3.0f);
        }
    });
  }
}

// `#pragma refracts` turns the blending off, not the look: over opaque things a shader gives the picture it gives
// without it, also where it does not refract after all, and on a model that is see-through itself
TEST_CASE(refraction_pragma_changes_no_picture) {
  const std::string dir = testing::tempDir("ssr_refract_pragma");
  auto pane = std::make_shared<GameEntity>();
  const auto shader = [dir](bool promises, const char *refraction) {
    const std::string path = dir + "/" + (promises ? "promises" : "plain") + refraction + ".glsl";
    writeFile(path, std::string("#pragma blend\n") + (promises ? "#pragma refracts\n" : "") +
                        "void surface(inout Surface s) {\n  s.albedo = vec3(0.2, 0.5, 1.0);\n  s.alpha = 0.4;\n"
                        "  s.roughness = 0.9;\n  s.refraction = " +
                        refraction + ";\n}\n");
    return path;
  };
  const std::vector<std::string> paths = {shader(false, "0.3"), shader(true, "0.3"), shader(false, "0.0"),
                                          shader(true, "0.0")};
  steps.step(0, [&engine, pane]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 3.0f, 5.5f), glm::vec3(0.0f));
    for (int i = -3; i <= 3; ++i)
      engine.create("Tile" + std::to_string(i), Desc("box")
                                                    .at(static_cast<float>(i) * 1.5f, -1.5f, 0.0f)
                                                    .size(1.5f, 0.1f, 12.0f)
                                                    .color(i & 1 ? 0.9f : 0.1f, 0.4f, 0.2f));
    *pane = engine.create("Pane", Desc("box").at(0, 0, 0).size(4.0f, 0.05f, 4.0f));
  });
  for (const int samples : {0, 4}) {
    const std::string name = dir + "/" + std::to_string(samples) + "_";
    steps.step(0, [&engine, pane, samples]() {
      engine.graphics().setMsaa(samples);
      engine.get<Model>(pane->id()).opacity = samples > 0 ? 0.6f : 1.0f;
    });
    for (size_t i = 0; i < paths.size(); ++i) {
      steps.step(3, [pane, path = paths[i]]() { pane->setShader(path); });
      steps.step(3, [&engine, name, i]() { engine.captureScreenshot(name + std::to_string(i) + ".bmp"); });
    }
    steps.step(1, [name]() {
      const auto farthest = [&name](int a, int b) {
        const Picture one = readPicture(name + std::to_string(a) + ".bmp"),
                      other = readPicture(name + std::to_string(b) + ".bmp");
        float most = 0.0f;
        for (float y = 0.40f; y <= 0.60f; y += 0.02f)
          for (float x = 0.35f; x <= 0.65f; x += 0.02f) {
            const glm::vec3 off = glm::abs(one.at(x, y) - other.at(x, y));
            most = std::max({most, off.r, off.g, off.b});
          }
        return most;
      };
      CHECK(farthest(0, 1) <= 1.0f);
      CHECK(farthest(2, 3) <= 3.0f);
      CHECK(farthest(0, 2) > 10.0f); // and it does refract
    });
  }
}

// What does not read the picture behind it goes on blending: the variant of a masked material, and the standard shader
// in place of a custom one that does not compile, whatever that one promised
TEST_CASE(refraction_what_does_not_read_behind_still_blends) {
  const std::string dir = testing::tempDir("ssr_refract_mask");
  auto pane = std::make_shared<GameEntity>();
  steps.step(0, [&engine, pane]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 3.0f, 5.5f), glm::vec3(0.0f));
    engine.create("Ground", Desc("box").at(0, -1.5f, 0).size(12.0f, 0.1f, 12.0f).color(1.0f, 0.0f, 0.0f));
    *pane = engine.create("Pane", Desc("box").at(0, 0, 0).size(4.0f, 0.05f, 4.0f).color(0.0f, 0.0f, 1.0f));
    pane->setRoughness(0.9f);
    engine.get<Model>(pane->id()).opacity = 0.3f;
    resourcesOf(engine).getMaterial(engine.get<Model>(pane->id()).materialHandles[0]).setAlphaMode(AlphaMode::Mask);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/plain.bmp"); });
  steps.step(3, [pane]() { pane->setRefraction(0.2f); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/refracting.bmp"); });
  steps.step(3, [&engine, pane, dir]() {
    writeFile(dir + "/broken.glsl",
              "#pragma blend\n#pragma refracts\nvoid surface(inout Surface s) { s.albedo = nothing; }\n");
    pane->setRefraction(0.0f);
    resourcesOf(engine).getMaterial(engine.get<Model>(pane->id()).materialHandles[0]).setAlphaMode(AlphaMode::Opaque);
    pane->setShader(dir + "/broken.glsl");
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/broken.bmp"); });
  steps.step(1, [dir]() {
    CHECK_NEAR(averagePatch(readPicture(dir + "/broken.bmp"), 0.5f, 0.5f),
               averagePatch(readPicture(dir + "/plain.bmp"), 0.5f, 0.5f), 3.0f);
    const glm::vec3 plain = averagePatch(readPicture(dir + "/plain.bmp"), 0.5f, 0.5f);
    const glm::vec3 refracting = averagePatch(readPicture(dir + "/refracting.bmp"), 0.5f, 0.5f);
    CHECK(plain.r > 40.0f); // the ground shows through
    CHECK_NEAR(refracting, plain, 3.0f);
  });
}

TEST_CASE(refraction_keeps_the_reflection) {
  const std::string dir = testing::tempDir("ssr_refract_refl");
  auto floor = std::make_shared<GameEntity>();
  steps.step(0, [&engine, floor]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.02f, 0.02f, 0.04f));
    setSceneSsr(engine, true);

    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 2.2f, 5.5f), glm::vec3(0.0f, 0.2f, 0.0f));
    camera.fov = 55.0f;

    // Dark opaque base beneath
    GameEntity base = engine.create("Base", Desc("box").at(0, -1.0f, 0).size(20, 0.4f, 20).color(0.02f, 0.02f, 0.03f));
    base.setRoughness(0.95f);

    // Mirror plane: first opaque, then transparent with alpha 0.2 + refraction 0.2
    *floor = engine.create("Mirror", Desc("box").at(0, -0.1f, 0).size(12, 0.2f, 12).color(0.95f, 0.95f, 0.95f));
    floor->setRoughness(0.05f);
    floor->setMetallic(1.0f);

    GameEntity box =
        engine.create("RedBox", Desc("box").at(0, 1.0f, -1.0f).size(1.6f, 2.0f, 1.6f).color(1.0f, 0.05f, 0.05f));
    box.setEmission(glm::vec3(1.0f, 0.04f, 0.04f), 4.0f);
    box.setRoughness(0.9f);
  });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/opaque.bmp"); });
  steps.step(1, [&engine, floor]() {
    engine.get<Model>(floor->id()).opacity = 0.2f;
    floor->setRefraction(0.2f);
  });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/refractive.bmp"); });
  steps.step(1, [dir]() {
    const Picture opaque = readPicture(dir + "/opaque.bmp");
    const Picture refractive = readPicture(dir + "/refractive.bmp");
    const float opaqueRed = floorReflectionRedness(opaque);
    const float refrRed = floorReflectionRedness(refractive);
    CHECK(opaqueRed > 60.0f);
    // Reflection on the refracting transparent plane must stay strong (not faded down to 0.2x by alpha)
    CHECK(refrRed > opaqueRed * 0.75f);
  });
}

TEST_CASE(water_and_glass_examples_compile) {
  steps.step(0, [&engine]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.graphics().setSkyColor(glm::vec3(0.05f, 0.08f, 0.14f));
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 2.5f, 6.0f), glm::vec3(0.0f, 0.0f, 0.0f));

    GameEntity water = engine.create("Water", Desc("box").at(-1.8f, 0.0f, 0.0f).size(3.0f, 0.1f, 3.0f));
    water.setShader("../examples/assets/shaders/examples/water.glsl");
    GameEntity glass = engine.create("Glass", Desc("box").at(1.8f, 0.6f, 0.0f).size(2.0f, 2.0f, 0.1f));
    glass.setShader("../examples/assets/shaders/examples/glass.glsl");

    const CustomShader *w = resourcesOf(engine).findCustomShader("../examples/assets/shaders/examples/water.glsl");
    const CustomShader *g = resourcesOf(engine).findCustomShader("../examples/assets/shaders/examples/glass.glsl");
    CHECK(w && w->ok && w->code.usesRefraction && w->code.refracts);
    CHECK(g && g->ok && g->code.usesRefraction && g->code.refracts);
  });
  // Draw with SSR off
  steps.step(3, [&engine]() { setSceneSsr(engine, true); });
  // Draw with SSR on
  steps.step(3, []() {}); // nothing goes wrong
}

TEST_CASE(ssr_not_in_probe_captures) {
  auto probe = std::make_shared<Entity>(-1);
  auto offData = std::make_shared<ProbeData>();
  auto onData = std::make_shared<ProbeData>();

  steps.step(0, [&engine, probe]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    Cubemap cm;
    cm.size = glm::vec3(20.0f);
    cm.resolution = 64;
    *probe =
        engine.entities().create("Probe").withTransform(glm::vec3(0.0f, 1.5f, 1.5f)).withComponent<Cubemap>(cm).build();
  });
  steps.step(3, [&engine, probe, offData]() {
    auto captured = renderOf(engine).captureProbe(engine.getSystemManager(), engine.getComponentManager(), *probe);
    CHECK(captured.has_value());
    if (captured)
      *offData = std::move(*captured);
    setSceneSsr(engine, true);
  });
  steps.step(4, [&engine, probe, onData]() {
    auto captured = renderOf(engine).captureProbe(engine.getSystemManager(), engine.getComponentManager(), *probe);
    CHECK(captured.has_value());
    if (captured)
      *onData = std::move(*captured);
  });
  steps.step(1, [offData, onData]() {
    CHECK(!offData->texels.empty());
    CHECK_EQ(offData->texels.size(), onData->texels.size());
    CHECK(offData->texels == onData->texels);
  });
}

// A material's shader reads as many textures as it likes, here twenty, screen reflections on
TEST_CASE(ssr_custom_shader_with_many_textures) {
  const std::string dir = testing::tempDir("ssr_custom_tex");
  static constexpr int kTextures = 20;
  steps.step(0, [&engine, dir]() {
    engine.setWindowSize(640, 360);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    setSceneSsr(engine, true);

    std::string fields, sum;
    for (int i = 0; i < kTextures; ++i) {
      const std::string name = "t" + std::to_string(i);
      fields += "    Texture " + name + ";\n";
      sum += "    s.emission += texture(params." + name + ", s.uv).rgb;\n";
    }
    const std::string shader = dir + "/many_textures.glsl";
    writeFile(shader, "struct Params {\n" + fields +
                          "};\nvoid surface(inout Surface s) {\n    s.albedo = vec3(0.0);\n" + sum + "}\n");
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 0.0f, 0.0f));
    camera.fov = 50.0f;
    GameEntity box = engine.create("Box", Desc("box").at(0.0f, 0.0f, 0.0f).size(1.6f, 1.6f, 0.2f));
    box.setShader(shader);
    // Each gives a little: red the first ten, green the next, blue the last alone
    for (int i = 0; i < kTextures; ++i) {
      const std::string file = dir + "/" + std::to_string(i) + ".bmp";
      if (i == kTextures - 1)
        writeSolidBmp(file, 0, 0, 200);
      else
        writeSolidBmp(file, i < 10 ? 20 : 0, i < 10 ? 0 : 20, 0);
      box.setShaderParam("t" + std::to_string(i), file);
    }
    const CustomShader *custom = resourcesOf(engine).findCustomShader(shader);
    CHECK(custom && custom->ok);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/custom.bmp"); });
  steps.step(1, [dir]() {
    const Picture pic = readPicture(dir + "/custom.bmp");
    CHECK(allFinite(pic));
    const glm::vec3 middle = averagePatch(pic, 0.5f, 0.5f);
    CHECK(middle.r > 80.0f);
    CHECK(middle.g > 80.0f);
    CHECK(middle.b > 80.0f);
  });
}

TEST_CASE(ssr_precedence_and_no_scene_dirty) {
  const std::string dir = testing::tempDir("ssr_precedence");
  const std::string file = dir + "/scene.json";
  engine.graphics().setSkyColor(glm::vec3(0.05f));
  CHECK(testing::saveWholeScene(engine, file));

  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "scene loaded", 300);
  steps.step(1, [&engine]() {
    CHECK(!engine.editing().isSceneDirty());
    // Skybox ssrEnabled=false + player on -> off
    engine.graphics().setSsr(true);
    CHECK(engine.graphics().ssr());
    CHECK(!engine.graphics().ssrActive());
    CHECK(!engine.editing().isSceneDirty());

    // Skybox on + player off -> off
    setSceneSsr(engine, true);
    engine.graphics().setSsr(false);
    CHECK(!engine.graphics().ssr());
    CHECK(!engine.graphics().ssrActive());

    // Both on -> on
    engine.graphics().setSsr(true);
    CHECK(engine.graphics().ssrActive());
  });
}

TEST_CASE(ssr_settings_go_into_the_skybox_the_scene_uses) {
  engine.graphics().setSkyColor(glm::vec3(0.05f)); // makes the scene's Skybox
  const Entity hidden = engine.createEntity();
  engine.getComponentManager().addInPlace<Skybox>(hidden);
  engine.getComponentManager().addInPlace<Hidden>(hidden);

  SsrSettings settings = engine.graphics().ssrSettings();
  settings.maxDistance = 45.0f;
  settings.thickness = -5.0f;
  settings.quality = SsrQuality::High;
  engine.graphics().setSsrSettings(settings);

  const SsrSettings now = engine.graphics().ssrSettings();
  CHECK_NEAR(now.maxDistance, 45.0f, 1e-6f);
  CHECK_NEAR(now.thickness, SsrSettings::kMinThickness, 1e-6f);
  CHECK(now.quality == SsrQuality::High);
  CHECK(!engine.graphics().ssrActive()); // the settings do not turn it on
  CHECK_NEAR(engine.getComponentManager().get<Skybox>(hidden).ssr.maxDistance, 30.0f, 1e-6f);
}

// The quality and the half resolution are the player's: no scene changes them, and choosing them changes no scene
TEST_CASE(ssr_quality_is_the_players_in_every_scene) {
  const std::string dir = testing::tempDir("ssr_player");
  const auto level = [&dir](const char *name, const char *ssr) {
    const std::string path = dir + "/" + name + ".json";
    writeFile(path, std::string(R"({"format":"keep-scene","version":3,"entities":[{"name":")") + name +
                        R"(","components":{"Transform":{},"Skybox":{"ssr":)" + ssr + "}}}]}");
    return path;
  };
  const std::string first = level("First", R"({"enabled":true,"maxDistance":45})");
  // Scenes used to keep them: what an old file says of them is not read
  const std::string second = level("Second", R"({"enabled":true,"quality":"low","halfResolution":true})");
  const auto loaded = [&engine](const char *name) {
    return [&engine, name]() { return !engine.isLoadingScene() && engine.find(name).id() != -1; };
  };
  engine.loadScene(first);
  steps.until(loaded("First"), "the first level", 300);
  steps.step(1, [&engine, second]() {
    CHECK(!engine.editing().isSceneDirty());
    CHECK(engine.settings().set("ssrQuality", std::string("high")));
    CHECK(engine.settings().set("ssrHalfResolution", false));
    CHECK(engine.graphics().ssrSettings().quality == SsrQuality::High);
    CHECK_NEAR(engine.graphics().ssrSettings().maxDistance, 45.0f, 1e-4f);
    CHECK(!engine.editing().isSceneDirty());
    engine.loadScene(second);
  });
  steps.until(loaded("Second"), "the second level", 300);
  steps.step(1, [&engine]() {
    const SsrSettings now = engine.graphics().ssrSettings();
    CHECK(now.quality == SsrQuality::High);
    CHECK(!now.halfResolution);
    CHECK_NEAR(now.maxDistance, 30.0f, 1e-4f); // the first level's went away with it
  });
}

// The Game layer's Skybox stays for every scene: the place gets its own, as with the fog
TEST_CASE(ssr_settings_leave_the_game_layers_skybox_alone) {
  const std::string dir = testing::tempDir("ssr_game_layer");
  writeFile(dir + "/game.json", R"({"format":"keep-scene","version":3,"entities":[
    {"name":"GameSky","components":{"Transform":{},"Skybox":{"ssr":{"enabled":true,"maxDistance":20}}}}]})");
  writeFile(dir + "/level.json", R"({"format":"keep-scene","version":3,"entities":[
    {"name":"Prop","components":{"Transform":{}}}]})");
  CHECK(engine.loadGameLayer(dir + "/game.json"));
  engine.loadScene(dir + "/level.json");
  steps.until([&engine]() { return !engine.isLoadingScene() && engine.find("Prop").id() != -1; }, "the level", 300);
  steps.step(1, [&engine]() {
    CHECK_NEAR(engine.graphics().ssrSettings().maxDistance, 20.0f, 1e-4f);
    const auto skies = [&engine]() {
      int count = 0;
      engine.getComponentManager().forEachComponent<Skybox>([&](Entity, Skybox &) { count++; });
      return count;
    };
    const int before = skies();
    SsrSettings settings = engine.graphics().ssrSettings();
    settings.quality = SsrQuality::Low;
    engine.graphics().setSsrSettings(settings);
    CHECK_EQ(skies(), before); // the player's choice makes no Skybox
    settings.maxDistance = 80.0f;
    engine.graphics().setSsrSettings(settings);
    CHECK_NEAR(engine.graphics().ssrSettings().maxDistance, 80.0f, 1e-4f);
    CHECK(engine.graphics().ssrActive()); // the place's copy asks for them as the Game layer's does
    const Entity gameSky = engine.find("GameSky").id();
    CHECK_NEAR(engine.getComponentManager().get<Skybox>(gameSky).ssr.maxDistance, 20.0f, 1e-4f);
  });
}

// A value over its limit, which only C++ code or a file can leave there, reads back within it: that is no change
TEST_CASE(ssr_quality_leaves_a_skybox_with_values_out_of_limits_alone) {
  steps.step(0, [&engine]() {
    const Entity sky = engine.create("LooseSky", Desc()).id();
    engine.getComponentManager().addInPlace<Skybox>(sky).ssr.maxDistance = 500.0f;
    SsrSettings settings = engine.graphics().ssrSettings();
    CHECK_NEAR(settings.maxDistance, 200.0f, 1e-4f);
    settings.quality = SsrQuality::Low;
    engine.graphics().setSsrSettings(settings);
    CHECK(engine.graphics().ssrSettings().quality == SsrQuality::Low);
    CHECK_NEAR(engine.getComponentManager().get<Skybox>(sky).ssr.maxDistance, 500.0f, 1e-4f);
  });
}

TEST_CASE(ssr_stays_off_in_a_scene_without_a_skybox) {
  steps.step(0, [&engine]() {
    std::vector<Entity> skies;
    engine.getComponentManager().forEachComponent<Skybox>([&](Entity entity, Skybox &) { skies.push_back(entity); });
    for (Entity sky : skies)
      engine.getComponentManager().addInPlace<Hidden>(sky);
    engine.graphics().setSsr(true); // the player allows it, but no scene asked for it
    CHECK(engine.graphics().ssr());
    CHECK(!engine.graphics().ssrActive());
  });
  steps.step(3, [&engine]() { CHECK(!renderOf(engine).ssrHasHistory()); });
}

TEST_CASE(ssr_history_invalidated_on_camera_teleport) {
  steps.step(0, [&engine]() {
    buildMirrorBoxScene(engine, 0.05f, 1.0f);
    setSceneSsr(engine, true);
  });
  steps.step(3, [&engine]() {
    CHECK(renderOf(engine).ssrHasHistory());
    const Entity cam = engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
    CHECK(cam != -1);
    CHECK(engine.entity(cam).teleport(glm::vec3(10.0f, 3.0f, 10.0f)));
    CHECK(!renderOf(engine).ssrHasHistory());
  });
}

TEST_CASE(ssr_refraction_without_ssao_or_ssr_survives_resize) {
  const std::string dir = testing::tempDir("ssr_refract_resize");
  steps.step(0, [&engine]() {
    engine.setWindowSize(320, 180);
    engine.graphics().setSsao(false);
    engine.graphics().setSsr(false);
    engine.setToggle(Toggle::Bloom, false);
    engine.setToggle(Toggle::Shadows, false);
    engine.graphics().setSkyColor(glm::vec3(0.1f, 0.2f, 0.3f));

    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f, 1.0f, 5.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    engine.create("Backdrop", Desc("box").at(0, 1.0f, -2.0f).size(4, 3, 0.5f).color(0.9f, 0.2f, 0.2f));
    GameEntity glass = engine.create("Glass", Desc("box").at(0, 1.0f, 1.0f).size(2, 2, 0.2f).color(0.9f, 0.95f, 1.0f));
    engine.get<Model>(glass.id()).opacity = 0.5f;
    glass.setRefraction(0.25f);
  });
  steps.step(2, [&engine]() { engine.setWindowSize(480, 270); });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/resized.bmp"); });
  steps.step(1, [dir]() {
    const Picture pic = readPicture(dir + "/resized.bmp");
    CHECK(allFinite(pic));
  });
}
