// Per-area sky IBL cache, two-slot sky blending, panorama blending, and probe captures inside area skies.

#include "components/cubemap.h"
#include "components/skybox.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "picture.h"
#include "rendering/cubemaps.h"
#include "systems/app/stateSystem.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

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
    R"({"format":"keep-scene","version":3,"entities":[{"name":"Camera","components":{"Transform":{"position":[0,2,7]},"Camera":{"active":true,"position":[0,2,7]}}}]})";
} // namespace

TEST_CASE(area_sky_lights_a_metal_ball_inside_the_area) {
  const std::string dir = testing::tempDir("area_sky_metal_ball");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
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
    SceneWorld world =
        makeSingleAreaWorld(areaFile, glm::vec3(-5.0f, -5.0f, -5.0f), glm::vec3(5.0f, 10.0f, 10.0f), 10.0f, kRedSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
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
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);

  auto frameStart = std::make_shared<std::chrono::steady_clock::time_point>();
  auto decodeFrameMs = std::make_shared<double>(0.0);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -5.0f));
    // Load the area first without a sky so area loading / shader compilation does not pollute the decode frame timing
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 2.0f, std::string());
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.step(4, [&engine, mainFile, areaFile, frameStart] {
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 2.0f, kRedSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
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
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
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
    CHECK(engine.editing().setSceneWorld(mainFile, world));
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
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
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
  steps.step(3, [&engine, shotPlain] { engine.captureScreenshot(shotPlain, 0.0f, false); });
  steps.step(2, [&engine, mainFile, areaFile] {
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f, -5.0f, -5.0f), glm::vec3(5.0f, 10.0f, 10.0f),
                                           4.0f, std::string());
    world.areas[0].environment.overrideSkyColor = true;
    world.areas[0].environment.skyColor = glm::vec3(0.2f, 0.3f, 0.4f);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.step(3, [&engine, shotArea] { engine.captureScreenshot(shotArea, 0.0f, false); });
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

namespace {
float halfToFloat(uint16_t h) {
  const int exponent = (h >> 10) & 0x1F;
  const float sign = (h & 0x8000) ? -1.0f : 1.0f;
  const float mantissa = static_cast<float>(h & 0x3FF);
  if (exponent == 0)
    return sign * std::ldexp(mantissa, -24);
  if (exponent == 31)
    return sign * 65504.0f;
  return sign * std::ldexp(1.0f + mantissa / 1024.0f, exponent - 15);
}

glm::vec3 probeLevel0Average(const ProbeData &data) {
  const size_t level0Texels = static_cast<size_t>(Ibl::kPrefilterSize) * Ibl::kPrefilterSize * 6;
  glm::vec3 sum(0.0f);
  for (size_t i = 0; i < level0Texels; ++i) {
    sum.x += halfToFloat(data.texels[i * 3 + 0]);
    sum.y += halfToFloat(data.texels[i * 3 + 1]);
    sum.z += halfToFloat(data.texels[i * 3 + 2]);
  }
  return sum / static_cast<float>(level0Texels);
}
} // namespace

TEST_CASE(area_sky_panorama_blends_behind_the_scene) {
  const std::string dir = testing::tempDir("area_sky_panorama");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotIn = dir + "/pano_in.bmp";
  const std::string shotOut = dir + "/pano_out.bmp";
  const std::string shotColorIn = dir + "/color_in.bmp";
  const std::string shotColorOut = dir + "/color_out.bmp";

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    // Look up at the open sky (upper hemisphere of the panorama)
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 10.0f, -10.0f));
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 4.0f, kRedSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.until([&engine] { return renderOf(engine).areaSkyReady(kRedSky); }, "area sky ready", 300);
  steps.step(40, [&engine, shotIn] { engine.captureScreenshot(shotIn, 0.0f, false); });
  steps.step(2, [&engine, shotIn] {
    const glm::vec3 inside = centerOf(shotIn);
    CHECK(inside.x > inside.z * 2.0f);
    engine.camera().lookAt(glm::vec3(20.0f, 2.0f, 0.0f), glm::vec3(20.0f, 10.0f, -10.0f));
  });
  steps.step(3, [&engine, shotOut] { engine.captureScreenshot(shotOut, 0.0f, false); });
  steps.step(2, [&engine, shotOut] {
    const glm::vec3 outside = centerOf(shotOut);
    CHECK(outside.z > outside.x * 1.3f);

    // Scene with color-only sky (no image, bright green) and area with red image
    Skybox &sky = engine.get<Skybox>(engine.find("Sky").id());
    sky.path.clear();
    sky.color = glm::vec3(0.1f, 0.8f, 0.1f);
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 10.0f, -10.0f));
  });
  steps.step(3, [&engine, shotColorIn] { engine.captureScreenshot(shotColorIn, 0.0f, false); });
  steps.step(2, [&engine, shotColorIn] {
    const glm::vec3 inside = centerOf(shotColorIn);
    CHECK(inside.x > inside.y * 1.5f);
    engine.camera().lookAt(glm::vec3(20.0f, 2.0f, 0.0f), glm::vec3(20.0f, 10.0f, -10.0f));
  });
  steps.step(3, [&engine, shotColorOut] { engine.captureScreenshot(shotColorOut, 0.0f, false); });
  steps.step(2, [shotColorOut] {
    const glm::vec3 outside = centerOf(shotColorOut);
    CHECK(outside.y > outside.x * 2.0f);
  });
}

TEST_CASE(area_sky_probe_inside_captures_the_area_sky) {
  const std::string dir = testing::tempDir("area_sky_probe");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string bakedPath = dir + "/probe_in.probe";

  auto probeIn = std::make_shared<Entity>(-1);
  auto probeOut = std::make_shared<Entity>(-1);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile, probeIn, probeOut] {
    engine.entities().create("Sky").withSkybox(kBlueSky, 1.0f).build();
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 4.0f, kRedSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));

    Cubemap c;
    c.resolution = 64;
    c.size = glm::vec3(6.0f);
    *probeIn = engine.entities()
                   .create("ProbeIn")
                   .withTransform(glm::vec3(0.0f, 2.0f, 0.0f))
                   .withComponent<Cubemap>(c)
                   .build();
    *probeOut = engine.entities()
                    .create("ProbeOut")
                    .withTransform(glm::vec3(20.0f, 2.0f, 0.0f))
                    .withComponent<Cubemap>(c)
                    .build();
  });
  steps.until(
      [&engine, probeIn, probeOut] {
        const Cubemaps &cm = renderOf(engine).cubemaps();
        return cm.data(*probeIn) != nullptr && cm.data(*probeOut) != nullptr;
      },
      "both probes captured", 300);
  steps.step(1, [&engine, probeIn, probeOut, bakedPath, mainFile, areaFile] {
    const ProbeData *inData = renderOf(engine).cubemaps().data(*probeIn);
    const ProbeData *outData = renderOf(engine).cubemaps().data(*probeOut);
    CHECK(inData != nullptr && outData != nullptr);
    const glm::vec3 avgIn = probeLevel0Average(*inData);
    const glm::vec3 avgOut = probeLevel0Average(*outData);
    CHECK(avgIn.x > avgIn.z);
    CHECK(avgOut.z > avgOut.x);

    // Save baked file for ProbeIn and attach it; not stale yet
    CHECK(writeProbeFile(bakedPath, *inData));
    engine.get<Cubemap>(*probeIn).bakedPath = bakedPath;
  });
  steps.step(2, [&engine, probeIn, mainFile, areaFile] {
    CHECK(!renderOf(engine).cubemaps().isStale(*probeIn));
    // Change the area's sky path: ProbeIn's baked file must now be reported stale
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 4.0f, kBlueSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.step(2, [&engine, probeIn] { CHECK(renderOf(engine).cubemaps().isStale(*probeIn)); });
}

TEST_CASE(area_sun_casts_shadows_in_a_scene_without_a_sun) {
  const std::string dir = testing::tempDir("area_sun_shadows");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotShadows = dir + "/shadows_on.bmp";
  const std::string shotNoShadows = dir + "/shadows_off.bmp";

  auto makeWorld = [areaFile](bool shadows) {
    SceneWorld world;
    SceneArea area;
    area.scene = areaFile;
    area.load = AreaLoadMode::Always;
    area.hasBounds = true;
    area.min = glm::vec3(-30.0f, -5.0f, -30.0f);
    area.max = glm::vec3(30.0f, 20.0f, 30.0f);
    area.environment.enabled = true;
    area.environment.blendDistance = 2.0f;
    area.environment.overrideSun = true;
    area.environment.sunColor = glm::vec3(1.0f, 1.0f, 1.0f);
    area.environment.sunIntensity = 3.0f;
    area.environment.sunDirection = glm::vec3(0.0f, -1.0f, 0.0f);
    area.environment.sunShadows = shadows;
    world.areas.push_back(std::move(area));
    return world;
  };

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, makeWorld] {
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.create("Floor", Desc("box").at(0.0f, 0.0f, -10.0f).size(40.0f, 0.5f, 40.0f));
    // Roof covers the left half (x < 0) of the floor
    engine.create("Roof", Desc("box").at(-10.0f, 6.0f, -10.0f).size(20.0f, 0.5f, 40.0f));
    engine.camera().lookAt(glm::vec3(0.0f, 5.0f, 6.0f), glm::vec3(0.0f, 0.0f, -10.0f));
    CHECK(engine.editing().setSceneWorld(mainFile, makeWorld(true)));
  });
  steps.step(4, [&engine, shotShadows] { engine.captureScreenshot(shotShadows, 0.0f, false); });
  steps.step(2, [&engine, mainFile, makeWorld, shotShadows] {
    const Picture pic = readPicture(shotShadows);
    const float open = pic.brightness(0.8f, 0.7f);
    const float shaded = pic.brightness(0.2f, 0.7f);
    CHECK(open > 30.0f);
    CHECK(open > shaded * 2.0f);
    CHECK(engine.editing().setSceneWorld(mainFile, makeWorld(false)));
  });
  steps.step(4, [&engine, shotNoShadows] { engine.captureScreenshot(shotNoShadows, 0.0f, false); });
  steps.step(2, [shotNoShadows] {
    const Picture pic = readPicture(shotNoShadows);
    const float open = pic.brightness(0.8f, 0.7f);
    const float shaded = pic.brightness(0.2f, 0.7f);
    CHECK(open > 30.0f);
    CHECK(std::abs(open - shaded) < 15.0f);
  });
}

TEST_CASE(area_sun_lights_a_scene_with_no_lights) {
  const std::string dir = testing::tempDir("area_sun_no_lights");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotLit = dir + "/lit.bmp";
  const std::string shotAway = dir + "/away.bmp";

  auto makeWorld = [areaFile](const glm::vec3 &minB, const glm::vec3 &maxB) {
    SceneWorld world;
    SceneArea area;
    area.scene = areaFile;
    area.load = AreaLoadMode::Always;
    area.hasBounds = true;
    area.min = minB;
    area.max = maxB;
    area.environment.enabled = true;
    area.environment.blendDistance = 2.0f;
    area.environment.overrideSun = true;
    area.environment.sunColor = glm::vec3(1.0f, 1.0f, 1.0f);
    area.environment.sunIntensity = 5.0f;
    area.environment.sunDirection = glm::vec3(0.0f, -1.0f, 0.0f);
    world.areas.push_back(std::move(area));
    return world;
  };

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, makeWorld] {
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.create("Floor", Desc("box").at(0.0f, 0.0f, -10.0f).size(40.0f, 0.5f, 40.0f));
    engine.camera().lookAt(glm::vec3(0.0f, 5.0f, 6.0f), glm::vec3(0.0f, 0.0f, -10.0f));
    CHECK(engine.editing().setSceneWorld(mainFile,
                                         makeWorld(glm::vec3(-30.0f, -5.0f, -30.0f), glm::vec3(30.0f, 20.0f, 30.0f))));
  });
  steps.step(4, [&engine, shotLit] { engine.captureScreenshot(shotLit, 0.0f, false); });
  steps.step(2, [&engine, mainFile, makeWorld] {
    CHECK(engine.editing().setSceneWorld(mainFile,
                                         makeWorld(glm::vec3(100.0f, 0.0f, 100.0f), glm::vec3(110.0f, 10.0f, 110.0f))));
  });
  steps.step(4, [&engine, shotAway] { engine.captureScreenshot(shotAway, 0.0f, false); });
  steps.step(2, [shotLit, shotAway] {
    const Picture lit = readPicture(shotLit);
    const Picture away = readPicture(shotAway);
    CHECK(lit.brightness(0.5f, 0.7f) > away.brightness(0.5f, 0.7f) + 10.0f);
  });
}

// In a scene with no lights, the plain ambient fades out as the area's sun fades in: at the outer edge of the blend
// zone (weight near 0) the picture is the one without the area, not a jump to the lit path.
TEST_CASE(area_sun_fades_in_over_the_no_lights_ambient) {
  const std::string dir = testing::tempDir("area_sun_no_lights_edge");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  const std::string shotEdge = dir + "/edge.bmp";
  const std::string shotAway = dir + "/away.bmp";

  auto makeWorld = [areaFile](const glm::vec3 &minB, const glm::vec3 &maxB) {
    SceneWorld world;
    SceneArea area;
    area.scene = areaFile;
    area.load = AreaLoadMode::Always;
    area.hasBounds = true;
    area.min = minB;
    area.max = maxB;
    area.environment.enabled = true;
    area.environment.blendDistance = 2.0f;
    area.environment.overrideSun = true;
    area.environment.sunColor = glm::vec3(1.0f, 1.0f, 1.0f);
    area.environment.sunIntensity = 5.0f;
    area.environment.sunDirection = glm::vec3(0.0f, -1.0f, 0.0f);
    world.areas.push_back(std::move(area));
    return world;
  };

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, makeWorld] {
    engine.graphics().setSkyColor(glm::vec3(0.0f));
    engine.create("Floor", Desc("box").at(0.0f, 0.0f, -10.0f).size(40.0f, 0.5f, 40.0f));
    engine.camera().lookAt(glm::vec3(0.0f, 5.0f, 6.0f), glm::vec3(0.0f, 0.0f, -10.0f));
    // The camera (the blend point) is 1.95 m from the box: inside the 2 m blend zone, at a weight near 0
    CHECK(engine.editing().setSceneWorld(mainFile,
                                         makeWorld(glm::vec3(-60.0f, -5.0f, -30.0f), glm::vec3(-1.95f, 20.0f, 30.0f))));
  });
  steps.step(4, [&engine, shotEdge] { engine.captureScreenshot(shotEdge, 0.0f, false); });
  steps.step(2, [&engine, mainFile, makeWorld] {
    CHECK(engine.editing().setSceneWorld(mainFile,
                                         makeWorld(glm::vec3(100.0f, 0.0f, 100.0f), glm::vec3(110.0f, 10.0f, 110.0f))));
  });
  steps.step(4, [&engine, shotAway] { engine.captureScreenshot(shotAway, 0.0f, false); });
  steps.step(2, [shotEdge, shotAway] {
    const Picture edge = readPicture(shotEdge);
    const Picture away = readPicture(shotAway);
    CHECK_NEAR(edge.brightness(0.5f, 0.7f), away.brightness(0.5f, 0.7f), 3.0f);
  });
}

// A scene opened inside an area with a sky starts with that sky: one ready right after the load skips the appear fade
TEST_CASE(area_sky_shows_at_once_when_ready_with_the_scene_load) {
  const std::string dir = testing::tempDir("area_sky_at_load");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(
      dir, "main.json",
      std::string(R"({"format":"keep-scene","version":3,"areas":[{"scene":")") + areaFile +
          R"(","load":"always","bounds":{"min":[-50,-5,-50],"max":[50,20,50]},"environment":{"blendDistance":10,)" +
          R"("sky":{"path":")" + kRedSky + R"("}}}],"entities":[)" +
          R"({"name":"Sky","components":{"Skybox":{"path":")" + kBlueSky + R"("}}},)" +
          R"({"name":"Camera","components":{"Transform":{"position":[0,2,7]},"Camera":{"active":true,"position":[0,2,7]}}}]})");
  const std::string shot = dir + "/start.bmp";

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && renderOf(engine).areaSkyReady(kRedSky); },
              "scene loaded and area sky ready", 300);
  steps.step(2, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
  steps.step(2, [shot] {
    const glm::vec3 sky = centerOf(shot);
    CHECK(sky.x > sky.z * 2.0f); // the area's red sky, not the scene's blue fading out
  });
}

namespace {
// A world of `count` area skies, each a copy of the red sky (so each is its own cache entry). With `overlap` every
// area covers the origin, where the tests put the camera; without it they sit far from it, one after another.
SceneWorld manyAreaSkies(const std::string &dir, int count, bool overlap, std::vector<std::string> &skies) {
  SceneWorld world;
  const std::string red = EngineConfig::resolveAsset(kRedSky);
  for (int i = 0; i < count; ++i) {
    const std::string sky = dir + "/sky_" + std::to_string(i) + ".hdr";
    std::filesystem::copy_file(red, sky, std::filesystem::copy_options::overwrite_existing);
    skies.push_back(sky);
    SceneArea area;
    area.scene = writeFile(dir, "area_" + std::to_string(i) + ".json",
                           R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
    area.load = AreaLoadMode::Always;
    area.hasBounds = true;
    const glm::vec3 center = overlap ? glm::vec3(0.0f) : glm::vec3(1000.0f + 100.0f * i, 0.0f, 0.0f);
    area.min = center - glm::vec3(10.0f);
    area.max = center + glm::vec3(10.0f);
    area.environment.enabled = true;
    area.environment.blendDistance = 2.0f;
    area.environment.priority = i;
    area.environment.overrideSky = true;
    area.environment.skyPath = sky;
    world.areas.push_back(std::move(area));
  }
  return world;
}

int readySkies(Engine &engine, const std::vector<std::string> &skies) {
  int ready = 0;
  for (const std::string &sky : skies)
    ready += renderOf(engine).areaSkyReady(sky) ? 1 : 0;
  return ready;
}
} // namespace

TEST_CASE(area_sky_rebuilds_its_lighting_when_gamma_changes) {
  const std::string dir = testing::tempDir("area_sky_gamma");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile] {
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -5.0f));
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 2.0f, kRedSky);
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.until([&engine] { return renderOf(engine).areaSkyReady(kRedSky); }, "area sky ready", 300);
  steps.step(2, [&engine] {
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 1);
    const bool gamma = engine.getSystemManager().getSystem<StateSystem>().isToggled(Toggle::GammaCorrect);
    engine.setToggle(Toggle::GammaCorrect, !gamma);
  });
  // The old maps stay in use while the new ones are made: the sky never drops out
  steps.until(
      [&engine] {
        CHECK(renderOf(engine).areaSkyReady(kRedSky));
        return renderOf(engine).areaSkyBuildCount() == 2;
      },
      "area sky rebuilt", 300);
  steps.step(20, [&engine] {
    CHECK(renderOf(engine).areaSkyReady(kRedSky));
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 2); // once, not every frame
  });
}

TEST_CASE(area_sky_decodes_at_most_two_images_at_once) {
  const std::string dir = testing::tempDir("area_sky_decode_cap");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  auto skies = std::make_shared<std::vector<std::string>>();

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, dir, skies] {
    CHECK(engine.editing().setSceneWorld(mainFile, manyAreaSkies(dir, 6, false, *skies)));
  });
  steps.until([&engine, skies] { return readySkies(engine, *skies) == 6; }, "every area sky ready", 600);
  steps.step(1, [&engine] {
    CHECK(renderOf(engine).areaSkyPeakDecodes() >= 1);
    CHECK(renderOf(engine).areaSkyPeakDecodes() <= 2);
    CHECK_EQ(renderOf(engine).areaSkyDecodesInFlight(), 0);
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 6);
  });
}

TEST_CASE(area_sky_near_the_focus_is_never_evicted) {
  const std::string dir = testing::tempDir("area_sky_in_use");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);
  auto skies = std::make_shared<std::vector<std::string>>();

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, dir, skies] {
    engine.camera().lookAt(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -5.0f));
    // More skies around the camera than the cache keeps (8)
    CHECK(engine.editing().setSceneWorld(mainFile, manyAreaSkies(dir, 10, true, *skies)));
  });
  steps.until([&engine, skies] { return readySkies(engine, *skies) == 10; }, "every area sky ready", 600);
  steps.step(30, [&engine, skies] {
    CHECK_EQ(readySkies(engine, *skies), 10);
    CHECK_EQ(renderOf(engine).areaSkyBuildCount(), 10); // none evicted and built again
  });
}

// Each of two skies that are blended is seen turned by its own rotation
TEST_CASE(area_sky_panoramas_are_turned_apart) {
  const std::string dir = testing::tempDir("area_sky_turned");
  // White in the quarter around -Z (the middle of the picture), black elsewhere
  std::string ppm = "P6\n64 32\n255\n";
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      ppm.append(3, x >= 24 && x < 40 ? '\xff' : '\0');
  const std::string picture = writeFile(dir, "quarter.ppm", ppm);
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", kMainSceneJson);

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile, picture] {
    engine.entities().create("Sky").withSkybox(picture, 1.0f).build();
    engine.get<Skybox>(engine.find("Sky").id()).rotation = 90.0f;
    // Halfway through the area's edge, both are seen
    SceneWorld world = makeSingleAreaWorld(areaFile, glm::vec3(-5.0f), glm::vec3(5.0f), 4.0f, picture);
    world.areas[0].environment.skyRotation = 180.0f;
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.until([&engine, picture] { return renderOf(engine).areaSkyReady(picture); }, "area sky ready", 300);
  // Looking to -Z, +X, +Z and -X: a quarter turn puts the white at +X, and half a turn at +Z
  for (int where = 0; where < 2; ++where) // outside, the scene's own alone; at the edge, both
    for (int side = 0; side < 4; ++side) {
      const std::string shot = dir + "/" + std::to_string(where) + std::to_string(side) + ".bmp";
      steps.step(where == 1 && side == 0 ? 2 : 1, [&engine, where, side] {
        const glm::vec3 at(where == 0 ? 20.0f : 7.0f, 0.0f, 0.0f);
        const float turn = glm::radians(90.0f * static_cast<float>(side));
        engine.camera().lookAt(at, at + glm::vec3(std::sin(turn), 0.0f, -std::cos(turn)));
      });
      steps.step(where == 1 && side == 0 ? 40 : 3, [&engine, shot] { engine.captureScreenshot(shot, 0.0f, false); });
      steps.step(2, [shot, where, side] {
        const float light = centerOf(shot).x;
        printf("[sky] %s, side %d: %.0f\n", where == 0 ? "outside" : "at the edge", side, light);
        if (side == 1 || (where == 1 && side == 2))
          CHECK(light > 60.0f);
        else
          CHECK(light < 5.0f);
      });
    }
}
