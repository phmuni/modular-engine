// Per-area sky IBL cache, two-slot sky blending, panorama blending, and probe captures inside area skies.

#include "components/skybox.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "picture.h"
#include "systems/renderSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {
const char *const kBlueSky = "../tests/fixtures/sky/sky_blue.hdr";
const char *const kRedSky = "../tests/fixtures/sky/sky_red.hdr";

const RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }

std::string writeFile(const std::string &dir, const std::string &name, const std::string &content) {
  const std::string path = dir + "/" + name;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  std::ofstream out(path);
  out << content;
  return path;
}

glm::vec3 centerOf(const std::string &bmpPath) {
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return glm::vec3(-1.0f);
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  glm::vec3 color(-1.0f);
  if (rgba) {
    const uint8_t *row = static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2) * rgba->pitch;
    const uint8_t *pixel = row + (rgba->w / 2) * 4;
    color = glm::vec3(pixel[0], pixel[1], pixel[2]);
    SDL_DestroySurface(rgba);
  }
  return color;
}

GameEntity makeMetalBall(Engine &engine, const glm::vec3 &pos = glm::vec3(0, 2, 0)) {
  const Light none = Light::directional(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 0.0f);
  engine.entities().create("NoLight").withTransform(glm::vec3(0.0f, 10.0f, 0.0f)).withLight(none).build();
  GameEntity ball = engine.create("Ball", Desc("sphere").at(pos.x, pos.y, pos.z).size(4));
  ball.setMetallic(1.0f);
  ball.setRoughness(0.3f);
  return ball;
}

SceneWorld makeSingleAreaWorld(const std::string &areaFile, const glm::vec3 &minB, const glm::vec3 &maxB,
                               float blendDist, const std::string &skyPath) {
  SceneWorld world;
  SceneArea area;
  area.scene = areaFile;
  area.load = AreaLoadMode::Always;
  area.hasBounds = true;
  area.min = minB;
  area.max = maxB;
  area.environment.enabled = true;
  area.environment.blendDistance = blendDist;
  if (!skyPath.empty()) {
    area.environment.overrideSky = true;
    area.environment.skyPath = skyPath;
  }
  world.areas.push_back(std::move(area));
  return world;
}
const char *const kMainSceneJson =
    R"({"format":"modular-engine-scene","version":3,"entities":[{"name":"Camera","components":{"Transform":{"position":[0,2,7]},"Camera":{"active":true,"position":[0,2,7]}}}]})";
} // namespace

TEST_CASE(area_sky_lights_a_metal_ball_inside_the_area) {
  const std::string dir = testing::tempDir("area_sky_metal_ball");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotIn = dir + "/in.bmp";
  const std::string shotOut = dir + "/out.bmp";
  const std::string shotMid = dir + "/mid.bmp";

  auto ballEntity = std::make_shared<Entity>(-1);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile, ballEntity] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    *ballEntity = makeMetalBall(engine, glm::vec3(0.0f, 2.0f, 0.0f)).id();
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 7.0f), glm::vec3(0.0f, 2.0f, 0.0f));
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f, -5.0f, -5.0f), glm::vec3(5.0f, 10.0f, 10.0f),
                                           10.0f, kRedSky);
    CHECK(engine.setSceneWorld(mainFile, world));
  });
  steps.until([&engine] { return renderOf(engine).areaSkyReady(kRedSky); }, "area sky ready", 300);
  // Wait for the 0.5 s appear fade (30+ frames at 1/60 s)
  steps.step(40, [&engine, shotIn] { engine.captureScreenshot(shotIn, 0.0f, false); });
  steps.step(2, [&engine, shotIn, ballEntity] {
    const glm::vec3 inside = centerOf(shotIn);
    CHECK(inside.x > inside.z * 2.0f);
    // Move outside past the blend distance (max.z = 10, blendDistance = 10 -> z = 25)
    engine.get<Transform>(*ballEntity).position = glm::vec3(0.0f, 2.0f, 18.0f);
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 25.0f), glm::vec3(0.0f, 2.0f, 18.0f));
  });
  steps.step(3, [&engine, shotOut] { engine.captureScreenshot(shotOut, 0.0f, false); });
  steps.step(2, [&engine, shotOut, ballEntity] {
    const glm::vec3 outside = centerOf(shotOut);
    CHECK(outside.z > outside.x * 1.3f);
    // Half way through the blend zone (z = 15, distance 5 outside max.z = 10 -> smoothstep(0.5) = 0.5)
    engine.get<Transform>(*ballEntity).position = glm::vec3(0.0f, 2.0f, 8.0f);
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 15.0f), glm::vec3(0.0f, 2.0f, 8.0f));
  });
  steps.step(3, [&engine, shotMid] { engine.captureScreenshot(shotMid, 0.0f, false); });
  steps.step(2, [shotMid] {
    const glm::vec3 mid = centerOf(shotMid);
    CHECK(mid.x > 30.0f);
    CHECK(mid.z > 30.0f);
  });
}

TEST_CASE(area_sky_is_prepared_once_and_off_the_main_thread) {
  const std::string dir = testing::tempDir("area_sky_once");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);

  auto frameStart = std::make_shared<std::chrono::steady_clock::time_point>();
  auto decodeFrameMs = std::make_shared<double>(0.0);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -5.0f));
  });
  // Warm up shaders before measuring the frame that starts decoding the area sky
  steps.step(3, [&engine, mainFile, areaFile, frameStart] {
    SceneWorld world =
        makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 2.0f, kRedSky);
    CHECK(engine.setSceneWorld(mainFile, world));
    CHECK(!renderOf(engine).areaSkyReady(kRedSky));
    *frameStart = std::chrono::steady_clock::now();
  });
  steps.step(1, [frameStart, decodeFrameMs] {
    *decodeFrameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - *frameStart).count();
  });
  steps.until([&engine] { return renderOf(engine).areaSkyReady(kRedSky); }, "area sky ready", 300);
  steps.step(2, [&engine, decodeFrameMs] {
    CHECK(*decodeFrameMs < 20.0);
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 1);
    // Leave the area
    engine.camera().lookAt(glm::vec3(50.0f, 2.0f, 0.0f), glm::vec3(50.0f, 2.0f, -5.0f));
  });
  steps.step(5, [&engine] {
    // Re-enter the area
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -5.0f));
  });
  steps.step(5, [&engine] {
    CHECK(renderOf(engine).areaSkyReady(kRedSky));
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 1);
  });
}

TEST_CASE(area_sky_missing_image_keeps_the_scene_sky) {
  const std::string dir = testing::tempDir("area_sky_missing");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string missingPath = "textures/this_area_sky_does_not_exist.hdr";
  const std::string shot = dir + "/missing.bmp";

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile, missingPath] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    makeMetalBall(engine, glm::vec3(0.0f, 2.0f, 0.0f));
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 7.0f), glm::vec3(0.0f, 2.0f, 0.0f));
    SceneWorld world =
        makeSingleAreaWorld(areaFile, glm::vec3(-5.0f, -5.0f, -5.0f), glm::vec3(5.0f, 10.0f, 10.0f), 4.0f, missingPath);
    CHECK(engine.setSceneWorld(mainFile, world));
  });
  steps.until([&engine, missingPath] { return renderOf(engine).areaSkyState(missingPath) == AreaSkyState::Failed; },
              "missing area sky failed", 300);
  steps.step(3, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [&engine, shot] {
    CHECK_EQ(renderOf(engine).areaSkyCount(AreaSkyState::Failed), 1);
    const glm::vec3 c = centerOf(shot);
    CHECK(c.z > c.x * 1.3f);
  });
}

TEST_CASE(area_sky_none_costs_nothing) {
  const std::string dir = testing::tempDir("area_sky_none");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotPlain = dir + "/plain.bmp";
  const std::string shotArea = dir + "/area.bmp";

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    makeMetalBall(engine, glm::vec3(0.0f, 2.0f, 0.0f));
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 7.0f), glm::vec3(0.0f, 2.0f, 0.0f));
  });
  steps.step(3, [&engine, shotPlain] {
    CHECK_EQ(renderOf(engine).cubemaps().totalLayerCount(), 4);
    engine.captureScreenshot(shotPlain, 0.0f, false);
  });
  steps.step(2, [&engine, mainFile, areaFile] {
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f, -5.0f, -5.0f), glm::vec3(5.0f, 10.0f, 10.0f),
                                           4.0f, std::string());
    world.areas[0].environment.overrideSkyColor = true;
    world.areas[0].environment.skyColor = glm::vec3(0.2f, 0.3f, 0.4f);
    CHECK(engine.setSceneWorld(mainFile, world));
  });
  steps.step(3, [&engine, shotArea] {
    CHECK_EQ(renderOf(engine).cubemaps().totalLayerCount(), 4);
    engine.captureScreenshot(shotArea, 0.0f, false);
  });
  steps.step(2, [shotPlain, shotArea] {
    const Picture a = readPicture(shotPlain);
    const Picture b = readPicture(shotArea);
    CHECK(!a.pixels.empty() && !b.pixels.empty());
    CHECK_EQ(a.width, b.width);
    CHECK_EQ(a.height, b.height);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
      const glm::vec3 d = glm::abs(a.pixels[i] - b.pixels[i]);
      maxDiff = std::max({maxDiff, d.x, d.y, d.z});
    }
    CHECK(maxDiff <= 1.0f);
  });
}
