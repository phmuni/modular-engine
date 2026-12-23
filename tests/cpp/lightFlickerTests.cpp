// Lights that flicker (Light::flicker, Light::dimmer): the brightness itself, and what was baked of them following it,
// on the lightmaps and the light probes, each light by its own.

#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/lightFlicker.h"
#include "systems/render/lightSystem.h"
#include "systems/render/lightmaps.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <vector>

namespace {
RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }

// What a screenshot shows at a spot given as shares of its width and height: the sum of the three colors
float shown(const std::string &path, float x, float y) {
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + path);
    return -1.0f;
  }
  float sum = 0.0f;
  const int cx = static_cast<int>(x * rgba->w), cy = static_cast<int>(y * rgba->h);
  for (int dy = -2; dy <= 2; ++dy)
    for (int dx = -2; dx <= 2; ++dx) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + (cy + dy) * rgba->pitch + (cx + dx) * 4;
      sum += static_cast<float>(p[0] + p[1] + p[2]);
    }
  SDL_DestroySurface(rgba);
  return sum / 25.0f;
}

void wall(Engine &engine, const char *name, const glm::vec3 &at, const glm::vec3 &size) {
  GameEntity made =
      engine.create(name, Desc("box").at(at.x, at.y, at.z).size(size.x, size.y, size.z).color(0.8f, 0.8f, 0.8f));
  engine.get<Model>(made.id()).staticMode = StaticMode::Yes;
}
Entity lamp(Engine &engine, const char *name, const glm::vec3 &at, LightMode mode, LightFlicker flicker) {
  Light light = Light::point(glm::vec3(1.0f), 4.0f);
  light.range = 12.0f;
  light.mode = mode;
  light.flicker = flicker;
  return engine.entities().create(name).withTransform(at).withLight(light).build();
}
Light &lightOf(Engine &engine, const char *name) { return engine.get<Light>(engine.find(name).id()); }
Entity makeLightmap(Engine &engine, const std::string &file) {
  Entity entity = engine.entities().create("Lightmap").withComponent<Lightmap>().build();
  Lightmap &lightmap = engine.get<Lightmap>(entity);
  lightmap.texelsPerUnit = 3.0f;
  lightmap.samples = 64;
  lightmap.bounces = 2;
  lightmap.bakedPath = file;
  return entity;
}
using Values = std::shared_ptr<std::vector<glm::vec2>>; // what each shot shows at the left and at the right
void shoot(Engine &engine, testing::Steps &steps, const std::string &dir, const std::string &name, float y,
           const Values &values) {
  steps.step(3, [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp", 0.0f, false); });
  steps.step(2, [dir, name, y, values]() {
    const std::string path = dir + "/" + name + ".bmp";
    values->push_back({shown(path, 0.25f, y), shown(path, 0.75f, y)});
  });
}
} // namespace

TEST_CASE(light_flicker_brightness) {
  steps.step(0, []() {
    Light light;
    CHECK_NEAR(lightBrightness(light, 1, 5.0f), 1.0f, 1e-6f);
    light.dimmer = 0.25f;
    CHECK_NEAR(lightBrightness(light, 1, 5.0f), 0.25f, 1e-6f);
    light.flicker = LightFlicker::Script; // the dimmer alone
    CHECK_NEAR(lightBrightness(light, 1, 5.0f), 0.25f, 1e-6f);
    light.dimmer = 1.0f;
    light.flickerAmount = 0.5f;
    for (LightFlicker flicker : {LightFlicker::Torch, LightFlicker::Pulse, LightFlicker::Faulty}) {
      light.flicker = flicker;
      float least = 10.0f, most = -10.0f;
      bool apart = false;
      for (int i = 0; i < 2000; ++i) {
        const float time = static_cast<float>(i) / 60.0f;
        const float value = lightBrightness(light, 7, time);
        CHECK_EQ(value, lightBrightness(light, 7, time));
        apart = apart || std::abs(value - lightBrightness(light, 9, time)) > 0.1f; // each light by its own
        least = std::min(least, value);
        most = std::max(most, value);
      }
      CHECK(least >= 0.5f - 1e-5f && least < 0.6f);
      CHECK(most <= 1.0f + 1e-5f && most > 0.9f);
      CHECK(apart);
    }
    // A flame has no jumps
    light.flicker = LightFlicker::Torch;
    for (int i = 0; i < 600; ++i)
      CHECK(std::abs(lightBrightness(light, 7, i / 60.0f) - lightBrightness(light, 7, (i + 1) / 60.0f)) < 0.15f);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    light.dimmer = light.flickerSpeed = light.flickerAmount = nan;
    CHECK(std::isfinite(lightBrightness(light, 7, 1.0f)));
    light = Light();
    light.dimmer = -3.0f;
    CHECK_EQ(lightBrightness(light, 7, 1.0f), 0.0f);
  });
}

// In real time: dimmed, and off (which frees its place among the lights)
TEST_CASE(light_dimmer_in_real_time) {
  steps.step(
      0, [&engine]() { lamp(engine, "Lamp", glm::vec3(0.0f, 3.0f, 0.0f), LightMode::Realtime, LightFlicker::None); });
  steps.step(2, [&engine]() {
    auto &lights = engine.getSystemManager().getSystem<LightSystem>();
    CHECK_EQ(lights.visibleLightCount(), 1);
    CHECK_NEAR(lights.clusterLights()[0].radiance.x / glm::pi<float>(), 4.0f, 1e-4f);
    lightOf(engine, "Lamp").dimmer = 0.5f;
  });
  steps.step(2, [&engine]() {
    CHECK_NEAR(engine.getSystemManager().getSystem<LightSystem>().clusterLights()[0].radiance.x / glm::pi<float>(),
               2.0f, 1e-4f);
    lightOf(engine, "Lamp").dimmer = 0.0f;
  });
  steps.step(2, [&engine]() { CHECK_EQ(engine.getSystemManager().getSystem<LightSystem>().visibleLightCount(), 0); });
}

namespace {
// Two lamps over a floor, one at each side: putting one out takes its own light, all of it or only what it bounces
void twoLamps(Engine &engine, testing::Steps &steps, LightMode mode, const std::string &dir) {
  const Values values = std::make_shared<std::vector<glm::vec2>>();
  steps.step(0, [&engine, dir, mode]() {
    wall(engine, "Floor", {0, -0.2f, 0}, {24, 0.4f, 14});
    wall(engine, "Back", {0, 4, -6}, {24, 8, 0.4f});
    lamp(engine, "Left", {-6, 2.5f, -2}, mode, LightFlicker::Script);
    lamp(engine, "Right", {6, 2.5f, -2}, mode, LightFlicker::Script);
    const Entity map = makeLightmap(engine, dir + "/room.lightmap");
    CHECK_EQ(engine.bakeLighting(), 1);
    const LightmapData *data = renderOf(engine).lightmaps().data(map);
    CHECK(data && data->flickerLayers >= 1);
  });
  shoot(engine, steps, dir, "both", 0.75f, values); // 0
  steps.step(0, [&engine]() { lightOf(engine, "Left").dimmer = 0.0f; });
  shoot(engine, steps, dir, "right", 0.75f, values); // 1
  steps.step(0, [&engine]() { lightOf(engine, "Left").dimmer = 0.4f; });
  shoot(engine, steps, dir, "dim", 0.75f, values); // 2
  steps.step(0, [&engine]() {
    lightOf(engine, "Left").dimmer = 1.0f;
    engine.entity(engine.find("Right").id()).destroy(); // gone: as if put out
  });
  shoot(engine, steps, dir, "left", 0.75f, values); // 3
  steps.step(0, [&engine, dir, mode]() {            // the same with steady lights
    lamp(engine, "Right", {6, 2.5f, -2}, mode, LightFlicker::None);
    lightOf(engine, "Left").flicker = LightFlicker::None;
    CHECK(engine.isLightingStale(engine.find("Lightmap").id()));
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK_EQ(renderOf(engine).lightmaps().data(engine.find("Lightmap").id())->flickerLayers, 0);
  });
  shoot(engine, steps, dir, "steady", 0.75f, values); // 4
  steps.step(0, [&engine]() { lightOf(engine, "Left").dimmer = 0.0f; });
  shoot(engine, steps, dir, "kept", 0.75f, values); // 5: what a steady light baked stays when it is put out
  steps.step(0, [values, mode]() {
    CHECK_EQ(values->size(), size_t(6));
    if (values->size() < 6)
      return;
    const auto &v = *values;
    for (size_t i = 0; i < v.size(); ++i)
      printf("[flicker] shot %zu: left %.0f, right %.0f\n", i, v[i].x, v[i].y);
    CHECK(v[0].x > 50.0f && v[0].y > 50.0f); // lit: about 60, a level more or less by the GPU
    CHECK_NEAR(v[0], v[4], 6.0f);            // all on, it is what the steady bake shows
    CHECK(v[1].x < v[0].x * 0.6f && v[1].y > v[0].y * 0.8f);
    CHECK(v[2].x > v[1].x + 5.0f && v[2].x < v[0].x - 5.0f);
    CHECK(v[3].y < v[0].y * 0.6f && v[3].x > v[0].x * 0.8f);
    CHECK(v[5].x > v[1].x + (mode == LightMode::Baked ? 40.0f : 4.0f));
  });
}
} // namespace

TEST_CASE(light_flicker_takes_baked_lights_with_it) {
  twoLamps(engine, steps, LightMode::Baked, testing::tempDir("flicker_baked"));
}
TEST_CASE(light_flicker_takes_the_bounce_of_mixed_lights_with_it) {
  twoLamps(engine, steps, LightMode::Mixed, testing::tempDir("flicker_mixed"));
}

// What moves has it from the light probes; and the file holds it
TEST_CASE(light_flicker_on_the_light_probes) {
  const std::string dir = testing::tempDir("flicker_probes"), file = dir + "/room.lightprobes";
  const Values values = std::make_shared<std::vector<glm::vec2>>();
  steps.step(0, [&engine, dir, file]() {
    wall(engine, "Floor", {0, -0.2f, 0}, {20, 0.4f, 20});
    lamp(engine, "Lamp", {0, 5, 4}, LightMode::Baked, LightFlicker::Script);
    makeLightmap(engine, dir + "/room.lightmap");
    for (float x : {-3.2f, 3.2f})
      engine.create("Ball", Desc("sphere").at(x, 2, 0).size(3).color(1, 1, 1)).setRoughness(1.0f);
    Entity volume = engine.entities()
                        .create("Volume")
                        .withTransform(glm::vec3(0.0f, 3.0f, 0.0f))
                        .withComponent<LightProbeVolume>()
                        .build();
    LightProbeVolume &component = engine.get<LightProbeVolume>(volume);
    component.size = glm::vec3(18.0f, 7.0f, 18.0f);
    component.spacing = 2.0f;
    component.bakedPath = file;
    CHECK_EQ(engine.bakeLighting(), 2);
    CHECK_EQ(renderOf(engine).lightProbes().data(volume)->flickers.size(), size_t(1));
  });
  shoot(engine, steps, dir, "on", 0.5f, values);
  steps.step(0, [&engine]() { lightOf(engine, "Lamp").dimmer = 0.0f; });
  shoot(engine, steps, dir, "off", 0.5f, values);
  steps.step(0, [values, file]() {
    CHECK_EQ(values->size(), size_t(2));
    if (values->size() == 2) {
      printf("[flicker probes] on %.0f %.0f, off %.0f %.0f\n", (*values)[0].x, (*values)[0].y, (*values)[1].x,
             (*values)[1].y);
      CHECK((*values)[0].x > 30.0f && (*values)[0].y > 30.0f);
      CHECK((*values)[1].x < 12.0f && (*values)[1].y < 12.0f);
    }
    LightProbeData data;
    std::string why;
    bool missing;
    CHECK(readLightProbeFile(file, data, why, missing));
    CHECK_EQ(data.flickers.size(), size_t(1));
    if (data.flickers.size() == 1) {
      CHECK_NEAR(data.flickers[0].light.position, glm::vec3(0, 5, 4), 1e-4f);
      CHECK_EQ(data.flickers[0].values.size(), data.points.size());
    }
    // Cut short in the flickers' part
    const auto size = std::filesystem::file_size(file);
    std::filesystem::resize_file(file, size - 100);
    CHECK(!readLightProbeFile(file, data, why, missing));
    // A file of before the flickers: the same without them
    data.flickers.clear();
    CHECK(writeLightProbeFile(file, data));
    {
      std::fstream patch(file, std::ios::in | std::ios::out | std::ios::binary);
      const uint32_t one = 1;
      patch.seekp(4);
      patch.write(reinterpret_cast<const char *>(&one), 4);
    }
    LightProbeData old;
    CHECK(readLightProbeFile(file, old, why, missing));
    CHECK_EQ(old.points.size(), data.points.size());
  });
}

TEST_CASE(light_flicker_lightmap_files) {
  const std::string file = testing::tempDir("flicker_files") + "/a.lightmap";
  steps.step(0, [file]() {
    LightmapData data;
    data.pageSize = 4;
    data.pages = 1;
    data.layersPerPage = 4;
    data.flickerLayers = 2;
    data.lights.emplace_back();
    data.lights.back().flicker = 1;
    data.texels.assign(data.layerTexels() * 4, 7);
    std::string why;
    LightmapData read;
    CHECK(writeLightmapFile(file, data));
    CHECK(readLightmapFile(file, read, why));
    CHECK_EQ(read.flickerLayers, 2);
    CHECK_EQ(read.lights.size(), size_t(1));
    CHECK_EQ(read.lights[0].flicker, 1);
    for (int wrong : {-1, 1, 5}) { // 1 would leave three others' worth with the masks: fine; the rest is not
      LightmapData bad = data;
      bad.flickerLayers = wrong;
      CHECK_EQ(bad.valid(), wrong == 1);
    }
    LightmapData bad = data;
    bad.lights[0].flicker = LightmapData::kMaxFlickers;
    CHECK(!bad.valid());

    // Version 1: no count of flicker layers (with no light, nothing else differs)
    data.lights.clear();
    data.layersPerPage = 2;
    data.flickerLayers = 0;
    data.texels.assign(data.layerTexels() * 2, 7);
    CHECK(writeLightmapFile(file, data));
    std::ifstream in(file, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    const uint32_t one = 1;
    std::memcpy(bytes.data() + 4, &one, 4);
    bytes.erase(bytes.begin() + 28, bytes.begin() + 32);
    std::ofstream(file, std::ios::binary | std::ios::trunc)
        .write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    CHECK(readLightmapFile(file, read, why));
    CHECK_EQ(read.flickerLayers, 0);
    CHECK_EQ(read.texels.size(), data.texels.size());
  });
}

// More lights over the same spot than a texel holds apart: all on, none of their light is lost, or counts twice
TEST_CASE(light_flicker_many_lights_over_the_same_spot) {
  const std::string dir = testing::tempDir("flicker_many");
  const Values values = std::make_shared<std::vector<glm::vec2>>();
  auto put = [&engine](LightFlicker flicker) {
    for (int i = 0; i < 7; ++i)
      lamp(engine, ("Lamp" + std::to_string(i)).c_str(), {-6.0f + 2.0f * i, 3.0f, -2}, LightMode::Baked, flicker);
  };
  steps.step(0, [&engine, dir, put]() {
    wall(engine, "Floor", {0, -0.2f, 0}, {24, 0.4f, 14});
    wall(engine, "Back", {0, 4, -6}, {24, 8, 0.4f});
    put(LightFlicker::None);
    for (int i = 0; i < 7; ++i)
      lightOf(engine, ("Lamp" + std::to_string(i)).c_str()).intensity = 0.8f;
    makeLightmap(engine, dir + "/room.lightmap");
    CHECK_EQ(engine.bakeLighting(), 1);
  });
  shoot(engine, steps, dir, "steady", 0.75f, values);
  steps.step(0, [&engine]() {
    for (int i = 0; i < 7; ++i)
      lightOf(engine, ("Lamp" + std::to_string(i)).c_str()).flicker = LightFlicker::Script;
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK_EQ(renderOf(engine).lightmaps().data(engine.find("Lightmap").id())->flickerLayers, 4);
  });
  shoot(engine, steps, dir, "flicker", 0.75f, values);
  steps.step(0, [&engine]() {
    for (int i = 0; i < 7; ++i)
      lightOf(engine, ("Lamp" + std::to_string(i)).c_str()).dimmer = 0.0f;
  });
  shoot(engine, steps, dir, "off", 0.75f, values);
  steps.step(0, [values]() {
    CHECK_EQ(values->size(), size_t(3));
    if (values->size() < 3)
      return;
    const auto &v = *values;
    printf("[flicker many] steady %.0f %.0f, apart %.0f %.0f, off %.0f %.0f\n", v[0].x, v[0].y, v[1].x, v[1].y, v[2].x,
           v[2].y);
    CHECK(v[0].x > 30.0f);
    CHECK_NEAR(v[1], v[0], 4.0f);
    CHECK(v[2].x < v[1].x - 5.0f);
  });
}
