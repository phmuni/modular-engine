// project.json (engine/project.h): what it says is read and applied, a bad one says why, and a project plays in order:
// the C++ side's setup, the Game layer and the scene, onSceneLoaded, then the game script, once.

#include "engine/project.h"
#include "foundation/config.h"
#include "scripting/scriptSystem.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <sol/sol.hpp>
#include <string>
#include <vector>

namespace {
std::string writeFile(const std::string &path, const std::string &text) {
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  std::ofstream(path) << text;
  return path;
}

struct Walker {
  float speed = 1.0f;
};
struct Pickup {
  int value = 0;
};

// Writes down what the engine calls
class Recorder : public App {
public:
  explicit Recorder(std::shared_ptr<std::vector<std::string>> calls) : m_calls(std::move(calls)) {}
  void setup(Engine &engine) override {
    engine.registerComponent<Walker>("Walker").field("speed", &Walker::speed);
    engine.registerComponent<Pickup>("Pickup").field("value", &Pickup::value);
    engine.scripts().lua()["record"] = [calls = m_calls](const std::string &call) { calls->push_back(call); };
    m_calls->push_back(engine.find("Hero").valid() ? "setup after the scene" : "setup");
  }
  void update(Engine &, float) override { m_calls->push_back("update"); }
  void onSceneLoaded(Engine &engine, const std::string &) override {
    m_calls->push_back(engine.find("Hero").valid() ? "scene with its hero" : "scene");
  }
  void onPlayStopped(Engine &) override { m_calls->push_back("stopped"); }

private:
  std::shared_ptr<std::vector<std::string>> m_calls;
};

const char *const kHero = R"({"format": "keep-scene", "version": 3, "entities": [{"name": "Hero", "components":
  {"Transform": {"position": [0, 1, 0]}, "Collision": {"min": [-1, -1, -1], "max": [1, 1, 1]}, "Walker": {"speed": 7.5}}}]})";
const char *const kLevel = R"({"format": "keep-scene", "version": 3, "entities": [{"name": "Gem", "components":
  {"Transform": {"position": [0, 1.5, 0]}, "Collision": {"min": [-1, -1, -1], "max": [1, 1, 1]}, "Pickup": {"value": 3}}}]})";
} // namespace

TEST_CASE(project_file_is_read) {
  const std::string path = writeFile(testing::tempDir("project_read") + "/project.json", R"({
    "name": "Mine", "game": "game.json", "scene": "scenes/a.json", "script": "scripts/game.lua", "input": "input.json",
    "layers": {"names": ["water"]}, "window": {"width": 800, "height": 600, "renderScale": 0.5},
    "graphics": {"msaa": 4, "fxaa": true, "targetFps": 30, "ssao": false, "ssaoMethod": "gtao", "ssaoQuality": "best",
                 "volumetricFog": "low", "ssrQuality": "high", "ssrHalfResolution": false},
    "developerTools": false})");
  ProjectFile project;
  std::string error;
  CHECK(project.read(path, error));
  CHECK_EQ(project.name, std::string("Mine"));
  CHECK_EQ(project.game, std::string("game.json"));
  CHECK_EQ(project.scene, std::string("scenes/a.json"));
  CHECK_EQ(project.script, std::string("scripts/game.lua"));
  CHECK_EQ(project.input, std::string("input.json"));
  CHECK(project.layers != nullptr);
  CHECK_EQ(project.window.width, 800);
  CHECK_EQ(project.window.height, 600);
  CHECK(!project.window.fullscreen);
  CHECK_EQ(project.window.renderScale, 0.5f);
  CHECK_EQ(project.graphics.msaa, 4);
  CHECK(project.graphics.fxaa);
  CHECK_EQ(project.graphics.dynamicResolution.targetFps, 30.0f);
  CHECK(!project.developerTools);
  CHECK(project.ssaoMethod == AoMethod::Gtao);
  CHECK(!project.ssaoQuality); // no such quality: said in the log, and the engine's stays

  project.applyDefaults(engine);
  CHECK(!engine.graphics().ssao());
  CHECK(engine.graphics().ssaoSettings().method == AoMethod::Gtao);
  CHECK(engine.graphics().volumetricFogQuality() == VolumetricFogQuality::Low);
  CHECK(engine.graphics().ssrSettings().quality == SsrQuality::High);
  CHECK(!engine.graphics().ssrSettings().halfResolution);
}

TEST_CASE(project_file_that_is_wrong_says_why) {
  const std::string dir = testing::tempDir("project_wrong");
  ProjectFile project;
  project.name = "Before";
  std::string error;
  CHECK(!project.read(dir + "/none.json", error));
  CHECK(error.find("none.json") != std::string::npos);
  for (const char *text : {"{\"name\": ", "[1, 2]", R"({"name": 5})",
                           R"({"name": "Half", "window": {"width": "wide"}})", R"({"graphics": {"ssao": "yes"}})"}) {
    error.clear();
    CHECK(!project.read(writeFile(dir + "/project.json", text), error));
    CHECK(error.find("project.json") != std::string::npos);
    CHECK_EQ(project.name, std::string("Before")); // nothing of it was taken
  }
  // Everything is optional
  CHECK(project.read(writeFile(dir + "/project.json", "{}"), error));
  CHECK_EQ(project.name, std::string("Game"));
  CHECK(project.scene.empty() && project.developerTools);
}

TEST_CASE(project_plays_its_cpp_side_scenes_and_script_in_order) {
  const std::string dir = testing::tempDir("project_plays");
  EngineConfig::assetsOverlay() = dir;
  writeFile(dir + "/zzgame.json", kHero);
  writeFile(dir + "/scenes/zzone.json", kLevel);
  writeFile(dir + "/scenes/zztwo.json", kLevel);
  writeFile(dir + "/zzinput.json", R"({"actions": {"wave": ["E"]}})");
  writeFile(dir + "/scripts/zzgame.lua", "function onStart() record('script') end");
  ProjectFile project;
  project.game = "zzgame.json";
  project.scene = "scenes/zzone.json";
  project.script = "scripts/zzgame.lua";
  project.input = "zzinput.json";
  auto calls = std::make_shared<std::vector<std::string>>();
  auto app = std::make_shared<ProjectApp>(project, std::make_unique<Recorder>(calls));
  app->setup(engine); // the test's own App gets the engine's calls: it hands them on
  steps.step(5, [&engine, app, calls] {
    app->onSceneLoaded(engine, "scenes/zzone.json");
    // The component its setup registered came with the Game layer
    CHECK_EQ(engine.get<Walker>(engine.find("Hero").id()).speed, 7.5f);
    int pickedUp = 0;
    engine.forEachCollision<Walker, Pickup>([&](Entity, Walker &, Entity, Pickup &gem) { pickedUp += gem.value; });
    CHECK_EQ(pickedUp, 3);
    CHECK(engine.input().simulateKey("E", true));
  });
  steps.step(1, [&engine, app] {
    CHECK(engine.input().isActionDown("wave"));
    app->update(engine, 0.1f);
    engine.loadScene("scenes/zztwo.json");
  });
  steps.step(5, [&engine, app, calls] {
    app->onSceneLoaded(engine, "scenes/zztwo.json"); // the script goes on: it does not start again
    app->onPlayStopped(engine);
    EngineConfig::assetsOverlay().clear();
    const std::vector<std::string> expected = {"setup",  "scene with its hero", "script",
                                               "update", "scene with its hero", "stopped"};
    CHECK_EQ(calls->size(), expected.size());
    CHECK(*calls == expected);
  });
}
