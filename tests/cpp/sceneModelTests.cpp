// Behavior tests for the Game layer, Scenes made of Areas (v3 format), Environment rule, and Startup Hold.

#include "components/light.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/lightSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/streamingSystem.h"
#include "testing.h"
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

namespace {
std::string writeFile(const std::string &dir, const std::string &name, const std::string &content) {
  const std::string path = dir + "/" + name;
  std::ofstream out(path);
  out << content;
  return path;
}

std::string fixture(const std::string &name) { return "../tests/fixtures/streaming/" + name; }
} // namespace

// 1. Game layer survives loadScene; runtime entities and areas do not; Stop restores the Game layer.
TEST_CASE(scene_model_game_layer_survives_load_scene_and_stop_restores_it) {
  const std::string dir = testing::tempDir("scene_model_game");
  const std::string gameFile = writeFile(
      dir, "game.json",
      R"({"format":"modular-engine-scene","version":3,"entities":[
        {"name":"Hero","components":{"Transform":{"position":[1,2,3]}}},
        {"name":"GameCam","components":{"Transform":{"position":[0,3,8]},"Camera":{"active":true,"position":[0,3,8]}}}
      ]})");
  const std::string areaFile = writeFile(
      dir, "area.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[
        {"name":"AreaProp","components":{"Transform":{"position":[5,0,0]}}}
      ]})");
  const std::string sceneA = writeFile(
      dir, "scene_a.json",
      "{\"format\":\"modular-engine-scene\",\"version\":3,\"areas\":[{\"scene\":\"" + areaFile +
          "\",\"load\":\"always\"}],\"entities\":[{\"name\":\"AFloor\",\"components\":{\"Transform\":{\"position\":[0,0,0]}}}]}");
  const std::string sceneB = writeFile(
      dir, "scene_b.json",
      R"({"format":"modular-engine-scene","version":3,"entities":[{"name":"BFloor","components":{"Transform":{"position":[0,0,0]}}}]})");

  CHECK(engine.loadGame(gameFile));
  CHECK_EQ(engine.getGamePath(), gameFile);
  engine.loadScene(sceneA);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("AreaProp") != -1; },
              "scene A and its always area to load", 300);
  steps.step(0, [&engine, sceneB] {
    CHECK(engine.findEntity("Hero") != -1);
    CHECK(engine.findEntity("AFloor") != -1);
    CHECK(engine.findEntity("AreaProp") != -1);
    // Create a runtime entity
    engine.create("RuntimeBullet");
    CHECK(engine.findEntity("RuntimeBullet") != -1);
    // Switch to scene B: Game layer survives, scene A, its area, and runtime entities go
    engine.loadScene(sceneB);
  });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("BFloor") != -1; },
              "scene B to load", 300);
  steps.step(0, [&engine] {
    CHECK(engine.findEntity("Hero") != -1);
    CHECK_EQ(engine.findEntity("AFloor"), -1);
    CHECK_EQ(engine.findEntity("AreaProp"), -1);
    CHECK_EQ(engine.findEntity("RuntimeBullet"), -1);
    // Editor Play -> move Hero -> Stop restores Hero to [1,2,3]
    engine.play();
  });
  steps.step(2, [&engine] {
    Entity hero = engine.findEntity("Hero");
    CHECK(hero != -1);
    engine.get<Transform>(hero).position = glm::vec3(99.0f, 0.0f, 0.0f);
    engine.stop();
  });
  steps.step(2, [&engine] {
    Entity hero = engine.findEntity("Hero");
    CHECK(hero != -1);
    CHECK_NEAR(engine.get<Transform>(hero).position.x, 1.0f, 0.01f);
  });
}

// 2. always areas load with the scene; distance streams; script areas only load on loadArea.
TEST_CASE(scene_model_area_load_modes_always_distance_script) {
  const std::string dir = testing::tempDir("scene_model_modes");
  const std::string alwaysFile = writeFile(
      dir, "always.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[{"name":"AlwaysMark","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string distFile = writeFile(
      dir, "dist.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[{"name":"DistMark","components":{"Transform":{"position":[25,0,0]}}}]})");
  const std::string scriptFile = writeFile(
      dir, "script.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[{"name":"ScriptMark","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string sceneFile = writeFile(
      dir, "main.json",
      "{\"format\":\"modular-engine-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" + alwaysFile + "\",\"load\":\"always\"},"
      "{\"scene\":\"" + distFile + "\",\"load\":\"distance\",\"bounds\":{\"min\":[20,-2,-10],\"max\":[40,10,10]}},"
      "{\"scene\":\"" + scriptFile + "\",\"load\":\"script\"}"
      "],\"entities\":["
      "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,0,0]},\"Camera\":{\"active\":true,\"position\":[-50,0,0]}}},"
      "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[-50,0,0]}}}"
      "]}");

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("AlwaysMark") != -1; },
              "main scene and always area", 300);
  steps.step(10, [&engine, distFile, scriptFile] {
    CHECK(engine.findEntity("AlwaysMark") != -1);
    CHECK_EQ(engine.findEntity("DistMark"), -1);   // out of range
    CHECK_EQ(engine.findEntity("ScriptMark"), -1); // script area never auto-loads
    // Move Walker near distFile
    engine.get<Transform>(engine.findEntity("Walker")).position = glm::vec3(15.0f, 0.0f, 0.0f);
  });
  steps.until([&engine] { return engine.findEntity("DistMark") != -1; }, "distance area to stream in", 120);
  steps.step(2, [&engine, scriptFile] {
    CHECK_EQ(engine.findEntity("ScriptMark"), -1); // still not loaded
    CHECK(engine.loadArea(scriptFile));
  });
  steps.until([&engine] { return engine.findEntity("ScriptMark") != -1; }, "script area to load", 120);
  steps.step(2, [&engine, scriptFile] { CHECK(engine.unloadArea(scriptFile)); });
  steps.until([&engine] { return engine.findEntity("ScriptMark") == -1; }, "script area to unload", 120);
  steps.step(0, [&engine] {
    CHECK(engine.findEntity("AlwaysMark") != -1);
  });
}

// 3. Old v2 scene with world/worldFocus migrates on load; saving writes version 3 with areas and focus.
TEST_CASE(scene_model_v2_world_migrates_and_saves_as_v3) {
  const std::string dir = testing::tempDir("scene_model_migrate");
  const std::string v2 = writeFile(
      dir, "old.json",
      "{\"format\":\"modular-engine-scene\",\"version\":2,\"world\":\"" + fixture("world.json") +
          "\",\"worldFocus\":\"Walker\",\"entities\":["
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,0,0]},\"Camera\":{\"active\":true,\"position\":[-50,0,0]}}},"
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[-50,0,0]}}}"
          "]}");
  const std::string saved = dir + "/migrated.json";
  engine.loadScene(v2);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "v2 scene to load", 300);
  steps.step(0, [&engine, saved] {
    CHECK(engine.isStreaming());
    CHECK_EQ(engine.streamingAreas().size(), size_t(3));
    CHECK(engine.saveScene(saved));
    std::ifstream in(saved);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK_EQ(json.value("version", 0), 3);
    CHECK(!json.contains("world"));
    CHECK(!json.contains("worldFocus"));
    CHECK_EQ(json.value("focus", std::string()), std::string("Walker"));
    CHECK(json.contains("areas") && json["areas"].is_array() && json["areas"].size() == 3);
  });
}

// 4. Skybox and directional light in an area are ignored; the active scene's Environment wins.
TEST_CASE(scene_model_area_skybox_and_sun_ignored) {
  const std::string dir = testing::tempDir("scene_model_env");
  const std::string areaFile = writeFile(
      dir, "area_env.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[
        {"name":"AreaSky","components":{"Skybox":{"color":[1.0,0.0,0.0],"ambientColor":[1.0,0.0,0.0],"ambientIntensity":0.9}}},
        {"name":"AreaSun","components":{"Light":{"type":"directional","direction":[0,-1,0],"color":[1,0,0],"intensity":5.0}}}
      ]})");
  const std::string sceneFile = writeFile(
      dir, "scene_env.json",
      "{\"format\":\"modular-engine-scene\",\"version\":3,\"areas\":[{\"scene\":\"" + areaFile +
          "\",\"load\":\"always\"}],\"entities\":["
          "{\"name\":\"SceneSky\",\"components\":{\"Skybox\":{\"color\":[0.1,0.2,0.8],"
          "\"ambientColor\":[0.2,0.3,0.4],\"ambientIntensity\":0.25}}},"
          "{\"name\":\"SceneSun\",\"components\":{\"Light\":{\"type\":\"directional\",\"direction\":[0,-1,0],"
          "\"color\":[1,1,1],\"intensity\":1.0}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[0,2,5]},\"Camera\":{\"active\":true,\"position\":[0,2,5]}}}"
          "]}");

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("AreaSky") != -1; },
              "scene and area_env to load", 300);
  steps.step(2, [&engine] {
    // SceneSky wins over AreaSky
    CHECK_NEAR(engine.skyColor().r, 0.1f, 0.01f);
    CHECK_NEAR(engine.skyColor().b, 0.8f, 0.01f);
    CHECK_NEAR(engine.ambientIntensity(), 0.25f, 0.01f);
    // Only SceneSun's directional light is collected (AreaSun is ignored)
    const auto &dirLights = engine.getSystemManager().getSystem<LightSystem>().directionalLights();
    CHECK_EQ(dirLights.size(), size_t(1));
  });
}

// 5. Startup waits for the focus's area so a dynamic player does not fall through an unloaded floor.
TEST_CASE(scene_model_startup_waits_for_focus_area) {
  const std::string dir = testing::tempDir("scene_model_startup");
  const std::string floorArea = writeFile(
      dir, "floor.json",
      R"({"format":"modular-engine-scene","version":3,"kind":"area","entities":[
        {"name":"Floor","components":{
          "Transform":{"position":[0,-1,0],"scale":[20,1,20]},
          "Model":{"path":"models/box/box.obj"},
          "RigidBody":{"type":"static","shape":"box","size":[20,1,20]}
        }}
      ]})");
  const std::string gameFile = writeFile(
      dir, "game.json",
      R"({"format":"modular-engine-scene","version":3,"entities":[
        {"name":"Player","components":{
          "Transform":{"position":[0,1.5,0]},
          "Model":{"path":"models/box/box.obj"},
          "RigidBody":{"type":"dynamic","shape":"box","mass":1.0,"size":[1,1,1]}
        }},
        {"name":"Camera","components":{"Transform":{"position":[0,3,8]},"Camera":{"active":true,"position":[0,3,8]}}}
      ]})");
  const std::string sceneFile = writeFile(
      dir, "level.json",
      "{\"format\":\"modular-engine-scene\",\"version\":3,\"focus\":\"Player\","
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" + floorArea + "\",\"load\":\"distance\",\"bounds\":{\"min\":[-10,-2,-10],\"max\":[10,5,10]}}"
      "],\"entities\":[]}");

  CHECK(engine.loadGame(gameFile));
  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("Floor") != -1; },
              "level and floor area to load", 300);
  // Let physics settle for 60 frames: the player must land on the floor (y >= -0.5), NOT fall into the void!
  steps.step(60, [&engine] {
    const Entity player = engine.findEntity("Player");
    CHECK(player != -1);
    const float y = engine.get<Transform>(player).position.y;
    CHECK(y > -0.5f);
  });
}

// 6. Project without a Game layer behaves as before.
TEST_CASE(scene_model_without_game_layer_behaves_normally) {
  const std::string dir = testing::tempDir("scene_model_no_game");
  const std::string sceneA = writeFile(
      dir, "a.json",
      R"({"format":"modular-engine-scene","version":3,"entities":[{"name":"OnlyA","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string sceneB = writeFile(
      dir, "b.json",
      R"({"format":"modular-engine-scene","version":3,"entities":[{"name":"OnlyB","components":{"Transform":{"position":[0,0,0]}}}]})");
  CHECK(engine.getGamePath().empty());
  engine.loadScene(sceneA);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("OnlyA") != -1; }, "scene A", 300);
  steps.step(0, [&engine, sceneB] { engine.loadScene(sceneB); });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("OnlyB") != -1; }, "scene B", 300);
  steps.step(0, [&engine] {
    CHECK_EQ(engine.findEntity("OnlyA"), -1);
    CHECK(engine.getGamePath().empty());
  });
}
