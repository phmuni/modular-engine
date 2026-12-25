// Baked lighting: light probe volumes. A closed dark room with one lamp: what reaches the points of a volume in it, who
// takes part in the bake (static models and mixed lights alone), what a ball looks like inside the volume, and the
// files (written, read back, broken, out of date).

#include "components/cubemap.h"
#include "components/hidden.h"
#include "components/lightProbeVolume.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/lightProbes.h"
#include "systems/app/stateSystem.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace {
LightProbes &probesOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>().lightProbes(); }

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
    const uint8_t *pixel = static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2) * rgba->pitch + (rgba->w / 2) * 4;
    color = glm::vec3(pixel[0], pixel[1], pixel[2]);
    SDL_DestroySurface(rgba);
  }
  return color;
}

float sum(const glm::vec3 &color) { return color.x + color.y + color.z; }

// Light reaching a volume's points, on average
glm::vec3 averageOf(const LightProbeData *data) {
  glm::vec3 total(0.0f);
  if (!data || data->points.empty())
    return total;
  for (const LightProbeData::Point &point : data->points)
    total += point[0];
  return total / static_cast<float>(data->points.size());
}

void wall(Engine &engine, const char *name, const glm::vec3 &at, const glm::vec3 &size, const glm::vec3 &color) {
  GameEntity slab = engine.create(
      name, Desc("box").at(at.x, at.y, at.z).size(size.x, size.y, size.z).color(color.x, color.y, color.z));
  engine.get<Model>(slab.id()).staticMode = StaticMode::Yes;
}

// A closed white room around the test camera (0, 2, 8), 24 across and 9 high, with no sky and a mixed lamp up in it
Entity makeRoom(Engine &engine, const glm::vec3 &eastColor = glm::vec3(0.8f)) {
  const glm::vec3 white(0.8f);
  wall(engine, "Floor", {0, -1.2f, 0}, {25, 0.4f, 25}, white);
  wall(engine, "Ceiling", {0, 8.2f, 0}, {25, 0.4f, 25}, white);
  wall(engine, "WallN", {0, 3.5f, -12.2f}, {25, 10, 0.4f}, white);
  wall(engine, "WallS", {0, 3.5f, 12.2f}, {25, 10, 0.4f}, white);
  wall(engine, "WallE", {12.2f, 3.5f, 0}, {0.4f, 10, 25}, eastColor);
  wall(engine, "WallW", {-12.2f, 3.5f, 0}, {0.4f, 10, 25}, white);
  Light lamp = Light::point(glm::vec3(1.0f), 3.0f);
  lamp.range = 40.0f;
  lamp.mode = LightMode::Mixed;
  return engine.entities().create("Lamp").withTransform(glm::vec3(0.0f, 6.0f, -4.0f)).withLight(lamp).build();
}

Entity makeVolume(Engine &engine, const std::string &file, float spacing = 8.0f) {
  Entity entity = engine.entities()
                      .create("Volume")
                      .withTransform(glm::vec3(0.0f, 3.5f, 0.0f))
                      .withComponent<LightProbeVolume>()
                      .build();
  LightProbeVolume &volume = engine.get<LightProbeVolume>(entity);
  volume.size = glm::vec3(23.0f, 8.0f, 23.0f);
  volume.spacing = spacing;
  volume.bakedPath = file; // an absolute path: where to write
  return entity;
}

using Shots = std::shared_ptr<std::vector<glm::vec3>>;
void shoot(Engine &engine, testing::Steps &steps, const std::string &dir, const std::string &name, const Shots &shots) {
  steps.step(3, [&engine, dir, name]() { engine.captureScreenshot(dir + "/" + name + ".bmp", 0.0f, false); });
  steps.step(2, [dir, name, shots]() { shots->push_back(centerOf(dir + "/" + name + ".bmp")); });
}
} // namespace

TEST_CASE(light_probes_light_a_moving_ball_with_what_was_baked) {
  const std::string dir = testing::tempDir("light_probes_ball");
  const Shots shots = std::make_shared<std::vector<glm::vec3>>();
  steps.step(0, [&engine, dir]() {
    makeRoom(engine);
    GameEntity ball = engine.create("Ball", Desc("sphere").at(0, 2, 0).size(4).color(1, 1, 1));
    ball.setRoughness(1.0f);
    makeVolume(engine, dir + "/room.lightprobes");
  });
  // A volume without its bake does nothing: the ball's face is lit by the lamp alone
  shoot(engine, steps, dir, "unbaked", shots); // 0
  steps.step(0, [&engine]() {
    CHECK_EQ(probesOf(engine).volumeCount(), 0);
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK_EQ(probesOf(engine).volumeCount(), 1);
  });
  shoot(engine, steps, dir, "baked", shots); // 1
  // The lamp off: what the walls bounced when it was baked stays
  steps.step(0, [&engine]() { engine.get<Light>(engine.find("Lamp").id()).intensity = 0.0f; });
  shoot(engine, steps, dir, "bounce", shots); // 2
  steps.step(0, [&engine]() { engine.get<LightProbeVolume>(engine.find("Volume").id()).intensity = 0.0f; });
  shoot(engine, steps, dir, "dark", shots); // 3
  // Cleared, it is as if it had never been
  steps.step(0, [&engine]() {
    engine.get<LightProbeVolume>(engine.find("Volume").id()).intensity = 1.0f;
    engine.get<LightProbeVolume>(engine.find("Volume").id()).bakedPath.clear();
  });
  shoot(engine, steps, dir, "cleared", shots); // 4
  steps.step(0, [shots]() {
    CHECK_EQ(shots->size(), size_t(5));
    if (shots->size() < 5)
      return;
    const auto &s = *shots;
    printf("[light probes] unbaked %.0f, baked %.0f, bounce alone %.0f, intensity 0 %.0f, cleared %.0f\n", sum(s[0]),
           sum(s[1]), sum(s[2]), sum(s[3]), sum(s[4]));
    CHECK(sum(s[1]) > sum(s[0]) + 20.0f);
    CHECK(sum(s[2]) > 30.0f);
    CHECK(sum(s[3]) < sum(s[2]) * 0.3f); // at least the plain ambient is gone
    CHECK(sum(s[4]) < sum(s[1]));
  });
}

// Only static models and mixed lights take part, and the scene is as it was afterwards
TEST_CASE(lighting_bake_sees_static_models_and_mixed_lights_alone) {
  const std::string dir = testing::tempDir("light_probes_filter");
  steps.step(0, [&engine, dir]() {
    const Entity lamp = makeRoom(engine);
    const Entity volume = makeVolume(engine, dir + "/room.lightprobes");
    CHECK_EQ(engine.bakeLighting(), 1);
    const glm::vec3 alone = averageOf(probesOf(engine).data(volume));
    CHECK(sum(alone) > 0.02f);

    // A real-time light and glowing things that move or are not marked add nothing
    Light other = Light::point(glm::vec3(1, 0, 0), 20.0f);
    engine.entities().create("Other").withTransform(glm::vec3(3.0f, 4.0f, 3.0f)).withLight(other).build();
    Light sun = Light::directional(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 5.0f);
    engine.entities().create("Sun").withTransform(glm::vec3(0.0f)).withLight(sun).build();
    GameEntity glow = engine.create("Glow", Desc("box").at(2, 3, 2).size(3).color(1, 1, 1));
    glow.setEmission(glm::vec3(1.0f, 0.0f, 0.0f));
    GameEntity unseen = engine.create("Unseen", Desc("box").at(-4, 3, 2).size(3).color(1, 1, 1));
    unseen.setVisible(false);
    CHECK_EQ(engine.bakeLighting(), 1);
    const glm::vec3 after = averageOf(probesOf(engine).data(volume));
    CHECK_NEAR(after, alone, 0.002f);
    CHECK(!engine.has<Hidden>(glow.id()));
    CHECK(engine.has<Hidden>(unseen.id()));
    CHECK(!engine.has<Hidden>(engine.find("Floor").id()));

    // Static, the glowing box lights the room red
    engine.get<Model>(glow.id()).staticMode = StaticMode::Yes;
    CHECK(engine.isLightingStale(volume));
    CHECK_EQ(engine.bakeLighting(), 1);
    const glm::vec3 red = averageOf(probesOf(engine).data(volume));
    CHECK(red.x > after.x * 1.25f);
    CHECK(red.x > red.y * 1.2f);
    printf("[lighting bake] alone %.3f, with others %.3f, red glow %.3f %.3f\n", alone.x, after.x, red.x, red.y);

    // Without the lamp and the glow, nothing: no plain ambient either
    engine.get<Model>(glow.id()).staticMode = StaticMode::No;
    engine.get<Light>(lamp).mode = LightMode::Realtime;
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK(sum(averageOf(probesOf(engine).data(volume))) < 0.003f);
  });
}

// The light has a color and a side: a red wall to the east lights what faces it
TEST_CASE(light_probes_take_the_walls_color) {
  const std::string dir = testing::tempDir("light_probes_color");
  steps.step(0, [&engine, dir]() {
    makeRoom(engine, glm::vec3(0.8f, 0.0f, 0.0f));
    const Entity volume = makeVolume(engine, dir + "/room.lightprobes");
    CHECK_EQ(engine.bakeLighting(), 1);
    const LightProbeData *data = probesOf(engine).data(volume);
    CHECK(data != nullptr);
    if (!data)
      return;
    const glm::ivec3 n = data->counts;
    CHECK_EQ(int(data->points.size()), n.x * n.y * n.z);
    // The point in the middle of the east face, one in from it, facing east and west
    const int index = (n.x - 2) + n.x * (n.y / 2) + n.x * n.y * (n.z / 2);
    CHECK(data->pointPosition(index).x > 3.0f);
    const LightProbeData::Point &p = data->points[static_cast<size_t>(index)];
    const glm::vec3 east = p[0] + p[3], west = p[0] - p[3];
    printf("[light probes color] east %.3f %.3f, west %.3f %.3f\n", east.x, east.y, west.x, west.y);
    CHECK(east.x / std::max(east.y, 1e-4f) > 1.15f * west.x / std::max(west.y, 1e-4f));
  });
}

TEST_CASE(lighting_bake_files_and_staleness) {
  const std::string dir = testing::tempDir("light_probes_files");
  const std::string file = dir + "/room.lightprobes", scene = dir + "/scene.json";
  const auto baked = std::make_shared<glm::vec3>(0.0f);
  steps.step(0, [&engine, file, scene, baked]() {
    makeRoom(engine);
    const Entity volume = makeVolume(engine, file);
    CHECK(!engine.isLightingStale(volume)); // nothing baked yet
    CHECK_EQ(engine.bakeLighting(), 1);
    CHECK(std::filesystem::exists(file));
    *baked = averageOf(probesOf(engine).data(volume));
    CHECK(!engine.isLightingStale(volume));

    // What makes it stale, and does not
    Transform &wall = engine.get<Transform>(engine.find("WallN").id());
    wall.position.x += 1.0f;
    CHECK(engine.isLightingStale(volume));
    wall.position.x -= 1.0f;
    CHECK(!engine.isLightingStale(volume));
    Light &lamp = engine.get<Light>(engine.find("Lamp").id());
    lamp.intensity += 1.0f;
    CHECK(engine.isLightingStale(volume));
    lamp.intensity -= 1.0f;
    engine.get<Model>(engine.create("Moving", Desc("box").at(0, 2, 0)).id()).staticMode = StaticMode::No;
    CHECK(!engine.isLightingStale(volume));
    engine.get<LightProbeVolume>(volume).spacing = 4.0f;
    CHECK(engine.isLightingStale(volume));
    engine.get<LightProbeVolume>(volume).spacing = 8.0f;
    CHECK(testing::saveWholeScene(engine, scene));
  });
  steps.step(0, [&engine, scene]() { engine.loadScene(scene); });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(3, [&engine, baked, file]() {
    const Entity volume = engine.find("Volume").id();
    CHECK(engine.entity(volume).has("LightProbeVolume"));
    CHECK(engine.get<Model>(engine.find("Floor").id()).staticMode == StaticMode::Yes);
    CHECK(engine.get<Model>(engine.find("Moving").id()).staticMode == StaticMode::No);
    CHECK(engine.get<Light>(engine.find("Lamp").id()).mode == LightMode::Mixed);
    CHECK(probesOf(engine).data(volume) != nullptr);
    CHECK_NEAR(averageOf(probesOf(engine).data(volume)), *baked, 1e-5f);
    CHECK(!engine.isLightingStale(volume));

    // Clearing keeps the file
    CHECK_EQ(engine.clearLighting(), 1);
    CHECK_EQ(engine.clearLighting(), 0);
    CHECK(engine.get<LightProbeVolume>(volume).bakedPath.empty());
    CHECK(probesOf(engine).data(volume) == nullptr);
    CHECK_EQ(probesOf(engine).volumeCount(), 0);
    CHECK(std::filesystem::exists(file));
  });
  // Broken files are refused, and the scene loads without them
  for (const char *damage : {"garbage", "short", "version", "grid"}) {
    steps.step(0, [&engine, file, scene, damage]() {
      std::ifstream in(file, std::ios::binary);
      std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      in.close();
      std::ofstream(file + ".keep", std::ios::binary) << bytes;
      const std::string kind = damage;
      if (kind == "garbage")
        bytes = "not a light probe file";
      else if (kind == "short")
        bytes.resize(bytes.size() - 7);
      else if (kind == "version")
        bytes[4] = 99;
      else
        for (int i = 8; i < 20; ++i)
          bytes[static_cast<size_t>(i)] = 0x7f; // a grid of billions of points
      std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
      engine.loadScene(scene);
    });
    steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
    steps.step(3, [&engine, file]() {
      CHECK_EQ(probesOf(engine).volumeCount(), 0);
      std::filesystem::copy_file(file + ".keep", file, std::filesystem::copy_options::overwrite_existing);
    });
  }
}

// The editor's bake, over several frames
TEST_CASE(lighting_bake_over_frames_and_cancel) {
  const std::string dir = testing::tempDir("light_probes_frames");
  const std::string file = dir + "/room.lightprobes";
  steps.step(0, [&engine]() {
    CHECK(!engine.editing().startLightingBake()); // no volume
    CHECK_NEAR(engine.editing().lightingBakeProgress(), -1.0f, 1e-6f);
  });
  steps.step(0, [&engine, file]() {
    makeRoom(engine);
    engine.create("Moving", Desc("box").at(0, 2, 0));
    makeVolume(engine, file, 1.0f); // thousands of points
    CHECK(engine.editing().startLightingBake());
    CHECK(engine.editing().startLightingBake()); // already
  });
  // In the same frame: how far it gets in some is up to the machine
  steps.step(0, [&engine, file]() {
    CHECK(engine.editing().lightingBakeProgress() >= 0.0f);
    CHECK(!engine.has<Hidden>(engine.find("Moving").id()));
    engine.editing().cancelLightingBake();
    CHECK_NEAR(engine.editing().lightingBakeProgress(), -1.0f, 1e-6f);
    CHECK(!std::filesystem::exists(file));
    engine.get<LightProbeVolume>(engine.find("Volume").id()).spacing = 8.0f;
    CHECK(engine.editing().startLightingBake());
  });
  steps.until([&engine]() { return engine.editing().lightingBakeProgress() < 0.0f; }, "the bake to end", 600);
  steps.step(1, [&engine, file]() {
    CHECK(std::filesystem::exists(file));
    CHECK_EQ(probesOf(engine).volumeCount(), 1);
    engine.get<LightProbeVolume>(engine.find("Volume").id()).spacing = 1.0f;
    CHECK(engine.editing().startLightingBake());
  });
  // The volume goes away while it is being baked
  steps.step(0, [&engine]() { engine.entity(engine.find("Volume").id()).destroy(); });
  steps.step(2, [&engine]() {
    CHECK_NEAR(engine.editing().lightingBakeProgress(), -1.0f, 1e-6f);
    CHECK_EQ(probesOf(engine).volumeCount(), 0);
  });
}

// Static on Auto: a scene's models are, but for those that something moves
TEST_CASE(static_models_found_by_themselves) {
  const std::string scene = testing::tempDir("static_models") + "/scene.json";
  steps.step(0, [&engine, scene]() {
    engine.create("Plain", Desc("box"));
    engine.create("Fixed", Desc("box").at(3, 0, 0).body(BodyType::Static));
    engine.create("Falls", Desc("box").at(6, 0, 0).body(BodyType::Dynamic));
    engine.create("Hero", Desc("box").at(9, 0, 0).character());
    engine.create("Sword", Desc("box").at(9, 1, 0)).setParent(engine.find("Hero"));
    engine.get<Model>(engine.create("Door", Desc("box").at(12, 0, 0)).id()).staticMode = StaticMode::No;
    engine.get<Model>(engine.create("Lift", Desc("box").at(15, 0, 0).body(BodyType::Dynamic)).id()).staticMode =
        StaticMode::Yes;
    CHECK(testing::saveWholeScene(engine, scene));
  });
  steps.step(0, [&engine, scene]() { engine.loadScene(scene); });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine]() {
    for (const char *name : {"Plain", "Fixed", "Lift"})
      CHECK(engine.editing().isStaticModel(engine.find(name).id()));
    for (const char *name : {"Falls", "Hero", "Sword", "Door"}) // the sword moves with its parent
      CHECK(!engine.editing().isStaticModel(engine.find(name).id()));
    CHECK(
        !engine.editing().isStaticModel(engine.create("Bullet", Desc("box")).id())); // the game's own, made as it runs
    CHECK(!engine.editing().isStaticModel(-1));
  });
}

TEST_CASE(light_probe_grid_sizes) {
  CHECK(LightProbeVolume::pointCounts(glm::vec3(10, 4, 10), 2.0f) == glm::ivec3(6, 3, 6));
  CHECK(LightProbeVolume::pointCounts(glm::vec3(0.1f), 2.0f) == glm::ivec3(2, 2, 2));
  const glm::ivec3 huge = LightProbeVolume::pointCounts(glm::vec3(1000.0f), 0.0f);
  CHECK(huge.x * huge.y * huge.z <= LightProbeVolume::kMaxPoints);
  CHECK(huge.x >= 2);
}

// The side away from a strong light keeps its color: no channel is taken below zero
TEST_CASE(light_probes_do_not_tint_the_side_away_from_a_strong_light) {
  const std::string dir = testing::tempDir("light_probes_tint");
  const Shots shots = std::make_shared<std::vector<glm::vec3>>();
  steps.step(0, [&engine, dir]() {
    LightProbeData data;
    data.counts = glm::ivec3(2);
    data.lo = glm::vec3(-10.0f);
    data.hi = glm::vec3(10.0f);
    // Even red, and green mostly from behind the ball: its slope alone would make the near side's green negative
    data.points.assign(8,
                       {glm::vec3(0.25f, 1.0f, 0.25f), glm::vec3(0.0f), glm::vec3(0.0f, -1.2f, 0.0f), glm::vec3(0.0f)});
    CHECK(writeLightProbeFile(dir + "/tint.lightprobes", data));
    Entity entity =
        engine.entities().create("Volume").withTransform(glm::vec3(0.0f)).withComponent<LightProbeVolume>().build();
    LightProbeVolume &volume = engine.get<LightProbeVolume>(entity);
    volume.size = glm::vec3(20.0f);
    volume.bakedPath = dir + "/tint.lightprobes";
    Light lamp = Light::point(glm::vec3(1.0f), 0.0f); // none of the plain ambient of a scene without lights
    engine.entities().create("Lamp").withTransform(glm::vec3(0.0f, 6.0f, 0.0f)).withLight(lamp).build();
    engine.create("Ball", Desc("sphere").at(0, 2, 0).size(4).color(1, 1, 1)).setRoughness(1.0f);
  });
  shoot(engine, steps, dir, "near", shots);
  steps.step(0, [&engine, shots]() {
    CHECK_EQ(probesOf(engine).volumeCount(), 1);
    CHECK_EQ(shots->size(), size_t(1));
    if (shots->empty())
      return;
    const glm::vec3 c = (*shots)[0];
    printf("[light probes] away from the green light: %.0f %.0f %.0f\n", c.x, c.y, c.z);
    CHECK(c.x > 10.0f);
    CHECK_NEAR(c.y, c.x, 12.0f);
  });
}

// Lighting > Set All Lights to, and the Mode of several lights selected
TEST_CASE(light_modes_of_all_and_of_the_selected) {
  steps.step(0, [&engine]() {
    std::vector<Entity> lamps;
    for (const char *name : {"A", "B", "C"})
      lamps.push_back(engine.entities()
                          .create(name)
                          .withTransform(glm::vec3(0.0f))
                          .withLight(Light::point(glm::vec3(1.0f), 1.0f))
                          .build());
    const Entity box = engine.create("Box", Desc("box")).id();
    auto mode = [&](int i) { return engine.get<Light>(lamps[static_cast<size_t>(i)]).mode; };
    auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
    editor.setSelection({lamps[0], box, lamps[2]});
    editor.setSelectedLightModes(engine.getComponentManager(), LightMode::Baked);
    CHECK(mode(0) == LightMode::Baked && mode(1) == LightMode::Realtime && mode(2) == LightMode::Baked);
    CHECK_EQ(engine.editing().setAllLightModes(LightMode::Baked), 1);
    CHECK(mode(1) == LightMode::Baked);
    CHECK_EQ(engine.editing().setAllLightModes(LightMode::Baked), 0);
    engine.editing().beginCheckpoint();
    CHECK_EQ(engine.editing().setAllLightModes(LightMode::Mixed), 3);
    CHECK(mode(0) == LightMode::Mixed && mode(1) == LightMode::Mixed && mode(2) == LightMode::Mixed);
    engine.editing().endCheckpoint();
    engine.editing().undo();
  });
  steps.step(2, [&engine]() {
    for (const char *name : {"A", "B", "C"})
      CHECK(engine.get<Light>(engine.find(name).id()).mode == LightMode::Baked);
  });
}

// The editor says that a bake is going on, and how it ended
TEST_CASE(lighting_bake_shows_in_the_editor) {
  const std::string file = testing::tempDir("light_probes_shown") + "/room.lightprobes";
  const auto shown = []() {
    const ImGuiWindow *window = ImGui::FindWindowByName("Baking");
    return window && window->WasActive;
  };
  const auto status = [&engine]() { return engine.getSystemManager().getSystem<EditorUISystem>().statusMessage(); };
  steps.step(0, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true); });
  steps.step(3, [&engine, file, shown]() {
    CHECK(!shown());
    makeRoom(engine);
    makeVolume(engine, file, 0.1f); // far more points than a few frames can bake, even slow ones
    CHECK(engine.editing().startLightingBake());
  });
  steps.step(3, [&engine, shown]() {
    CHECK(engine.editing().lightingBakeProgress() >= 0.0f);
    CHECK(shown());
    testing::widgets::press("Baking", {"Cancel"});
  });
  steps.step(3, [&engine, shown, status]() {
    CHECK_NEAR(engine.editing().lightingBakeProgress(), -1.0f, 1e-6f);
    CHECK(!shown());
    CHECK(status().find("cancelled") != std::string::npos);
    engine.get<LightProbeVolume>(engine.find("Volume").id()).spacing = 8.0f;
    CHECK(engine.editing().startLightingBake());
  });
  steps.until([status]() { return status().find("Lighting baked in") != std::string::npos; }, "the end to be told",
              600);
  // The ones that take no time are only told
  steps.step(1, [&engine]() { CHECK_EQ(engine.bakeCubemaps(), 0); });
  steps.step(2, [&engine, status]() {
    CHECK(status().find("No cubemaps") != std::string::npos);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

// Bake All takes the cubemaps after a lighting bake that ended well; one that was stopped is told, and ends it
static void bakeAll(Engine &engine, testing::Steps &steps, bool stopped) {
  const std::string file = testing::tempDir("light_probes_all") + "/room.lightprobes";
  const auto status = [&engine]() { return engine.getSystemManager().getSystem<EditorUISystem>().statusMessage(); };
  const auto probePath = [&engine]() { return engine.get<Cubemap>(engine.find("Probe").id()).bakedPath; };
  steps.step(0, [&engine, file, stopped]() {
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    makeRoom(engine);
    makeVolume(engine, file, stopped ? 0.1f : 8.0f);
    const Entity probe = engine.create("Probe", Desc().at(0, 3, 0)).id();
    engine.getComponentManager().addInPlace<Cubemap>(probe).resolution = 64;
  });
  steps.step(3, []() { testing::widgets::press("##MainMenuBar", {"##MenuBar", "Lighting"}); });
  steps.step(3, []() { testing::widgets::press("##Menu_00", {"Bake All"}); });
  if (stopped) {
    steps.until([&engine]() { return engine.editing().lightingBakeProgress() >= 0.0f; }, "the bake to start", 10,
                [&engine]() { engine.entity(engine.find("Volume").id()).destroy(); });
    steps.step(4, [status, probePath]() {
      CHECK(status().find("stopped") != std::string::npos);
      CHECK(probePath().empty());
    });
  } else {
    steps.until([status]() { return status().find("Lighting and cubemaps baked") != std::string::npos; },
                "both to be baked", 600,
                [probePath]() {
                  CHECK(!probePath().empty());
                  std::error_code error;
                  std::filesystem::remove(EngineConfig::resolveAsset(probePath()), error);
                });
  }
  steps.step(1, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false); });
}

TEST_CASE(lighting_bake_all_goes_on_to_the_cubemaps) { bakeAll(engine, steps, false); }
TEST_CASE(lighting_bake_all_ends_with_a_stopped_bake) { bakeAll(engine, steps, true); }
