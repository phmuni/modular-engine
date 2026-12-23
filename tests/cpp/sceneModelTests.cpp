// Behavior tests for the Game layer, Scenes made of Areas (v3 format), Environment rule, and Startup Hold.

#include "components/camera.h"
#include "components/light.h"
#include "components/parent.h"
#include "components/prefabInstance.h"
#include "components/skybox.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "systems/app/timeSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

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
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"Hero","components":{"Transform":{"position":[1,2,3]}}},
        {"name":"GameCam","components":{"Transform":{"position":[0,3,8]},"Camera":{"active":true,"position":[0,3,8]}}}
      ]})");
  const std::string areaFile = writeFile(dir, "area.json",
                                         R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"AreaProp","components":{"Transform":{"position":[5,0,0]}}}
      ]})");
  const std::string sceneA = writeFile(
      dir, "scene_a.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"areas\":[{\"scene\":\"" + areaFile +
          "\",\"load\":\"always\"}],\"entities\":[{\"name\":\"AFloor\",\"components\":{\"Transform\":{\"position\":[0,0,0]}}}]}");
  const std::string sceneB = writeFile(
      dir, "scene_b.json",
      R"({"format":"keep-scene","version":3,"entities":[{"name":"BFloor","components":{"Transform":{"position":[0,0,0]}}}]})");

  CHECK(engine.loadGameLayer(gameFile));
  CHECK_EQ(engine.gameLayerPath(), gameFile);
  engine.loadScene(sceneA);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AreaProp").id() != -1; },
              "scene A and its always area to load", 300);
  steps.step(0, [&engine, sceneB] {
    CHECK(engine.find("Hero").id() != -1);
    CHECK(engine.find("AFloor").id() != -1);
    CHECK(engine.find("AreaProp").id() != -1);
    // Create a runtime entity
    engine.create("RuntimeBullet");
    CHECK(engine.find("RuntimeBullet").id() != -1);
    // Switch to scene B: Game layer survives, scene A, its area, and runtime entities go
    engine.loadScene(sceneB);
  });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("BFloor").id() != -1; }, "scene B to load",
              300);
  steps.step(0, [&engine] {
    CHECK(engine.find("Hero").id() != -1);
    CHECK_EQ(engine.find("AFloor").id(), -1);
    CHECK_EQ(engine.find("AreaProp").id(), -1);
    CHECK_EQ(engine.find("RuntimeBullet").id(), -1);
    // Editor Play -> move Hero -> Stop restores Hero to [1,2,3]
    engine.editing().play();
  });
  steps.step(2, [&engine] {
    Entity hero = engine.find("Hero").id();
    CHECK(hero != -1);
    engine.get<Transform>(hero).position = glm::vec3(99.0f, 0.0f, 0.0f);
    engine.editing().stop();
  });
  steps.step(2, [&engine] {
    Entity hero = engine.find("Hero").id();
    CHECK(hero != -1);
    CHECK_NEAR(engine.get<Transform>(hero).position.x, 1.0f, 0.01f);
  });
}

// 2. always areas load with the scene; distance streams; script areas only load on loadArea.
TEST_CASE(scene_model_area_load_modes_always_distance_script) {
  const std::string dir = testing::tempDir("scene_model_modes");
  const std::string alwaysFile = writeFile(
      dir, "always.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"AlwaysMark","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string distFile = writeFile(
      dir, "dist.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"DistMark","components":{"Transform":{"position":[25,0,0]}}}]})");
  const std::string scriptFile = writeFile(
      dir, "script.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"ScriptMark","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string sceneFile = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" +
          alwaysFile +
          "\",\"load\":\"always\"},"
          "{\"scene\":\"" +
          distFile +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[20,-2,-10],\"max\":[40,10,10]}},"
          "{\"scene\":\"" +
          scriptFile +
          "\",\"load\":\"script\"}"
          "],\"entities\":["
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,0,0]},\"Camera\":{\"active\":true,\"position\":[-50,0,0]}}},"
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[-50,0,0]}}}"
          "]}");

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AlwaysMark").id() != -1; },
              "main scene and always area", 300);
  steps.step(10, [&engine, distFile, scriptFile] {
    CHECK(engine.find("AlwaysMark").id() != -1);
    CHECK_EQ(engine.find("DistMark").id(), -1);   // out of range
    CHECK_EQ(engine.find("ScriptMark").id(), -1); // script area never auto-loads
    // Move Walker near distFile
    engine.get<Transform>(engine.find("Walker").id()).position = glm::vec3(15.0f, 0.0f, 0.0f);
  });
  steps.until([&engine] { return engine.find("DistMark").id() != -1; }, "distance area to stream in", 120);
  steps.step(2, [&engine, scriptFile] {
    CHECK_EQ(engine.find("ScriptMark").id(), -1); // still not loaded
    CHECK(engine.streaming().load(scriptFile));
  });
  steps.until([&engine] { return engine.find("ScriptMark").id() != -1; }, "script area to load", 120);
  steps.step(2, [&engine, scriptFile] { CHECK(engine.streaming().unload(scriptFile)); });
  steps.until([&engine] { return engine.find("ScriptMark").id() == -1; }, "script area to unload", 120);
  steps.step(0, [&engine] { CHECK(engine.find("AlwaysMark").id() != -1); });
}

// 3. Old v2 scene with world/worldFocus migrates on load; saving writes version 3 with areas and focus.
TEST_CASE(scene_model_v2_world_migrates_and_saves_as_v3) {
  const std::string dir = testing::tempDir("scene_model_migrate");
  const std::string v2 = writeFile(
      dir, "old.json",
      "{\"format\":\"keep-scene\",\"version\":2,\"world\":\"" + fixture("world.json") +
          "\",\"worldFocus\":\"Walker\",\"entities\":["
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,0,0]},\"Camera\":{\"active\":true,\"position\":[-50,0,0]}}},"
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[-50,0,0]}}}"
          "]}");
  const std::string saved = dir + "/migrated.json";
  engine.loadScene(v2);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "v2 scene to load", 300);
  steps.step(0, [&engine, saved] {
    CHECK(engine.streaming().isActive());
    CHECK_EQ(engine.streaming().areas().size(), size_t(3));
    CHECK(engine.editing().saveScene(saved));
    std::ifstream in(saved);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK_EQ(json.value("version", 0), 4); // the current format
    CHECK(!json.contains("world"));
    CHECK(!json.contains("worldFocus"));
    CHECK_EQ(json.value("focus", std::string()), std::string("Walker"));
    CHECK(json.contains("areas") && json["areas"].is_array() && json["areas"].size() == 3);
  });
}

// 4. Skybox and directional light in an area are ignored; the active scene's Environment wins.
TEST_CASE(scene_model_area_skybox_and_sun_ignored) {
  const std::string dir = testing::tempDir("scene_model_env");
  const std::string areaFile = writeFile(dir, "area_env.json",
                                         R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"AreaSky","components":{"Skybox":{"color":[1.0,0.0,0.0],"ambientColor":[1.0,0.0,0.0],"ambientIntensity":0.9}}},
        {"name":"AreaSun","components":{"Light":{"type":"directional","direction":[0,-1,0],"color":[1,0,0],"intensity":5.0}}}
      ]})");
  const std::string sceneFile = writeFile(
      dir, "scene_env.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"areas\":[{\"scene\":\"" + areaFile +
          "\",\"load\":\"always\"}],\"entities\":["
          "{\"name\":\"SceneSky\",\"components\":{\"Skybox\":{\"color\":[0.1,0.2,0.8],"
          "\"ambientColor\":[0.2,0.3,0.4],\"ambientIntensity\":0.25}}},"
          "{\"name\":\"SceneSun\",\"components\":{\"Light\":{\"type\":\"directional\",\"direction\":[0,-1,0],"
          "\"color\":[1,1,1],\"intensity\":1.0}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[0,2,5]},\"Camera\":{\"active\":true,\"position\":[0,2,5]}}}"
          "]}");

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AreaSky").id() != -1; },
              "scene and area_env to load", 300);
  steps.step(2, [&engine] {
    // SceneSky wins over AreaSky
    CHECK_NEAR(engine.graphics().skyColor().r, 0.1f, 0.01f);
    CHECK_NEAR(engine.graphics().skyColor().b, 0.8f, 0.01f);
    CHECK_NEAR(engine.graphics().ambientIntensity(), 0.25f, 0.01f);
    // Only SceneSun's directional light is collected (AreaSun is ignored)
    const auto &dirLights = engine.getSystemManager().getSystem<LightSystem>().directionalLights();
    CHECK_EQ(dirLights.size(), size_t(1));
  });
}

// 5. Startup waits for the focus's area so a dynamic player does not fall through an unloaded floor,
//    and the clock is actually paused while the focus's area is still loading.
TEST_CASE(scene_model_startup_waits_for_focus_area) {
  const std::string dir = testing::tempDir("scene_model_startup");
  const std::string floorArea = writeFile(dir, "floor.json",
                                          R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"Floor","components":{
          "Transform":{"position":[0,-1,0],"scale":[20,1,20]},
          "Model":{"path":"models/box/box.obj"},
          "RigidBody":{"type":"static","shape":"box","size":[20,1,20]}
        }}
      ]})");
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"Player","components":{
          "Transform":{"position":[0,1.5,0]},
          "Model":{"path":"models/box/box.obj"},
          "RigidBody":{"type":"dynamic","shape":"box","mass":1.0,"size":[1,1,1]}
        }},
        {"name":"Camera","components":{"Transform":{"position":[0,3,8]},"Camera":{"active":true,"position":[0,3,8]}}}
      ]})");
  const std::string sceneFile =
      writeFile(dir, "level.json",
                "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Player\","
                "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
                "{\"scene\":\"" +
                    floorArea +
                    "\",\"load\":\"distance\",\"bounds\":{\"min\":[-10,-2,-10],\"max\":[10,5,10]}}"
                    "],\"entities\":[]}");

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(sceneFile);
  auto sawHold = std::make_shared<bool>(false);
  auto fellDuringLoad = std::make_shared<bool>(false);
  steps.until(
      [&engine, sawHold, fellDuringLoad] {
        const bool floorLoaded = engine.find("Floor").id() != -1;
        if (!floorLoaded && engine.getSystemManager().getSystem<StreamingSystem>().isHolding()) {
          *sawHold = true;
          const Entity player = engine.find("Player").id();
          if (player != -1 && engine.get<Transform>(player).position.y < 1.49f)
            *fellDuringLoad = true;
        }
        return !engine.isLoadingScene() && floorLoaded;
      },
      "level and floor area to load", 300);
  steps.step(0, [sawHold, fellDuringLoad] {
    CHECK(*sawHold);
    CHECK(!*fellDuringLoad);
  });
  // Let physics settle for 60 frames: the player lands on the floor (y >= -0.5) and hold is released
  steps.step(60, [&engine] {
    CHECK(!engine.getSystemManager().getSystem<StreamingSystem>().isHolding());
    const Entity player = engine.find("Player").id();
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
      R"({"format":"keep-scene","version":3,"entities":[{"name":"OnlyA","components":{"Transform":{"position":[0,0,0]}}}]})");
  const std::string sceneB = writeFile(
      dir, "b.json",
      R"({"format":"keep-scene","version":3,"entities":[{"name":"OnlyB","components":{"Transform":{"position":[0,0,0]}}}]})");
  CHECK(engine.gameLayerPath().empty());
  engine.loadScene(sceneA);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("OnlyA").id() != -1; }, "scene A", 300);
  steps.step(0, [&engine, sceneB] { engine.loadScene(sceneB); });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("OnlyB").id() != -1; }, "scene B", 300);
  steps.step(0, [&engine] {
    CHECK_EQ(engine.find("OnlyA").id(), -1);
    CHECK(engine.gameLayerPath().empty());
  });
}

// 7. Fix 1 (D1): `always` areas do not fire App::onSceneLoaded; the scene does once; onAreaLoaded fires per area.
TEST_CASE(scene_model_always_areas_do_not_fire_on_scene_loaded) {
  const std::string dir = testing::tempDir("scene_model_always_cb");
  const std::string area1 = writeFile(
      dir, "a1.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"A1","components":{"Transform":{}}}]})");
  const std::string area2 = writeFile(
      dir, "a2.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"A2","components":{"Transform":{}}}]})");
  const std::string scene = writeFile(dir, "main.json",
                                      "{\"format\":\"keep-scene\",\"version\":3,\"areas\":["
                                      "{\"scene\":\"" +
                                          area1 +
                                          "\",\"load\":\"always\"},"
                                          "{\"scene\":\"" +
                                          area2 +
                                          "\",\"load\":\"always\"}"
                                          "],\"entities\":[]}");

  testing::appSceneLoadedLog().clear();
  auto areasLoaded = std::make_shared<std::vector<std::string>>();
  engine.streaming().onAreaLoaded([areasLoaded](const std::string &s) { areasLoaded->push_back(s); });
  engine.loadScene(scene);
  steps.until(
      [&engine] { return !engine.isLoadingScene() && engine.find("A1").id() != -1 && engine.find("A2").id() != -1; },
      "scene and both always areas to load", 300);
  steps.step(2, [scene, areasLoaded] {
    CHECK_EQ(testing::appSceneLoadedLog().size(), size_t(1));
    if (!testing::appSceneLoadedLog().empty())
      CHECK_EQ(testing::appSceneLoadedLog()[0], scene);
    CHECK_EQ(areasLoaded->size(), size_t(2));
  });
}

// 8. Fix 2 (D3): startup hold ends when an area file fails to load (invalid JSON).
TEST_CASE(scene_model_startup_hold_ends_on_failed_area) {
  const std::string dir = testing::tempDir("scene_model_hold_fail");
  const std::string badArea = writeFile(dir, "broken.json", "{ not valid json !!!");
  const std::string scene = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" +
          badArea +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[-10,-2,-10],\"max\":[10,5,10]}}"
          "],\"entities\":["
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[0,1,0]}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[0,3,8]},\"Camera\":{\"active\":true,\"position\":[0,3,8]}}}"
          "]}");

  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "scene to load", 300);
  steps.until([&engine] { return !engine.getSystemManager().getSystem<StreamingSystem>().isHolding(); },
              "startup hold to end after broken area fails", 120);
  steps.step(1, [&engine] { CHECK(!engine.getSystemManager().getSystem<TimeSystem>().isPaused()); });
}

// 9. Fix 2 (D3): focus created after the scene loads triggers startup hold and waits for its area.
TEST_CASE(scene_model_startup_hold_follows_late_spawned_focus) {
  const std::string dir = testing::tempDir("scene_model_late_focus_hold");
  const std::string floorArea = writeFile(dir, "floor.json",
                                          R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"LateFloor","components":{
          "Transform":{"position":[100,-1,0],"scale":[20,1,20]},
          "Model":{"path":"models/box/box.obj"},
          "RigidBody":{"type":"static","shape":"box","size":[20,1,20]}
        }}
      ]})");
  const std::string scene = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"LateHero\","
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" +
          floorArea +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[90,-2,-10],\"max\":[110,5,10]}}"
          "],\"entities\":["
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,3,8]},\"Camera\":{\"active\":true,\"position\":[-50,3,8]}}}"
          "]}");

  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "scene to load", 300);
  steps.step(2, [&engine] {
    CHECK_EQ(engine.find("LateFloor").id(), -1);
    EntityDesc desc;
    desc.model = "box";
    desc.position = glm::vec3(100.0f, 1.5f, 0.0f);
    desc.body = BodyType::Dynamic;
    desc.mass = 1.0f;
    engine.create("LateHero", desc);
  });
  steps.until([&engine] { return engine.find("LateFloor").id() != -1; }, "floor area around late focus to load", 200);
  steps.step(40, [&engine] {
    const Entity hero = engine.find("LateHero").id();
    CHECK(hero != -1);
    CHECK(engine.get<Transform>(hero).position.y > -0.5f);
  });
}

// 10. Fix 3: area with only `loadDistance` inherits scene `unloadDistance`, and saving keeps only its own key.
TEST_CASE(scene_model_area_single_own_distance_round_trips) {
  const std::string dir = testing::tempDir("scene_model_own_dist");
  const std::string areaFile = writeFile(
      dir, "a.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"OwnDistMark","components":{"Transform":{}}}]})");
  const std::string sceneFile = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":10,\"unloadDistance\":40,\"areas\":["
      "{\"scene\":\"" +
          areaFile +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[20,-2,-10],\"max\":[40,5,10]},\"loadDistance\":15}"
          "],\"entities\":["
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[6,0,0]}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[-50,3,8]},\"Camera\":{\"active\":true,\"position\":[-50,3,8]}}}"
          "]}");
  const std::string savedFile = dir + "/saved.json";

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("OwnDistMark").id() != -1; },
              "area within own loadDistance (14 <= 15) to load", 200);
  steps.step(0, [&engine, savedFile] {
    const auto areas = engine.streaming().areas();
    CHECK_EQ(areas.size(), size_t(1));
    CHECK_NEAR(areas[0].loadDistance, 15.0f, 0.01f);
    CHECK_NEAR(areas[0].unloadDistance, 40.0f, 0.01f);
    CHECK(engine.editing().saveScene(savedFile));
    std::ifstream in(savedFile);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK(json["areas"][0].contains("loadDistance"));
    CHECK(!json["areas"][0].contains("unloadDistance"));
  });
}

// 11. Fix 4 (D4): saving all entities (`save(..., -1)` / `writeScene`) excludes Game layer; saving game.json works.
TEST_CASE(scene_model_write_scene_excludes_game_layer) {
  const std::string dir = testing::tempDir("scene_model_write_scene");
  const std::string gameFile = writeFile(
      dir, "game.json",
      R"({"format":"keep-scene","version":3,"entities":[{"name":"GameHero","components":{"Transform":{}}}]})");
  const std::string sceneFile = writeFile(
      dir, "level.json",
      R"({"format":"keep-scene","version":3,"entities":[{"name":"LevelProp","components":{"Transform":{}}}]})");
  const std::string dumpedFile = dir + "/dumped.json";

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("LevelProp").id() != -1; }, "level", 300);
  steps.step(0, [&engine, dumpedFile, gameFile] {
    CHECK(engine.getSceneSerializer().save(dumpedFile, true, -1));
    std::ifstream in(dumpedFile);
    const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(content.find("LevelProp") != std::string::npos);
    CHECK(content.find("GameHero") == std::string::npos);
    // Saving game.json directly still writes GameHero
    CHECK(engine.editing().saveOpenScene(gameFile));
    std::ifstream gin(gameFile);
    const std::string gcontent((std::istreambuf_iterator<char>(gin)), std::istreambuf_iterator<char>());
    CHECK(gcontent.find("GameHero") != std::string::npos);
  });
}

// 12. Fix 6 (D6): `distance` area without bounds is treated as `script` with a warning.
TEST_CASE(scene_model_distance_without_bounds_becomes_script) {
  const std::string dir = testing::tempDir("scene_model_d6");
  const std::string areaFile = writeFile(
      dir, "nobounds.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"NoBoundsMark","components":{"Transform":{}}}]})");
  const std::string sceneFile =
      writeFile(dir, "main.json",
                "{\"format\":\"keep-scene\",\"version\":3,\"loadDistance\":20,\"unloadDistance\":40,\"areas\":["
                "{\"scene\":\"" +
                    areaFile +
                    "\",\"load\":\"distance\"}"
                    "],\"entities\":[]}");

  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "scene to load", 300);
  steps.step(5, [&engine, areaFile] {
    CHECK_EQ(engine.find("NoBoundsMark").id(), -1);
    const auto areas = engine.streaming().areas();
    CHECK_EQ(areas.size(), size_t(1));
    CHECK(areas[0].load == AreaLoadMode::Script);
    CHECK(engine.streaming().load(areaFile));
  });
  steps.until([&engine] { return engine.find("NoBoundsMark").id() != -1; }, "script area to load on demand", 120);
}

// 13. Fix 7: v2 scene with missing world file preserves `"world"` and `"worldFocus"` on save.
TEST_CASE(scene_model_v2_missing_world_preserved_on_save) {
  const std::string dir = testing::tempDir("scene_model_v2_broken");
  const std::string v2 = writeFile(
      dir, "broken_v2.json",
      R"({"format":"keep-scene","version":2,"world":"worlds/does_not_exist.json","worldFocus":"Knight","entities":[]})");
  const std::string saved = dir + "/resaved.json";

  engine.loadScene(v2);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "v2 scene to load", 300);
  steps.step(0, [&engine, saved] {
    CHECK(!engine.streaming().isActive());
    CHECK(engine.editing().saveScene(saved));
    std::ifstream in(saved);
    const nlohmann::json json = nlohmann::json::parse(in);
    CHECK_EQ(json.value("world", std::string()), std::string("worlds/does_not_exist.json"));
    CHECK_EQ(json.value("worldFocus", std::string()), std::string("Knight"));
  });
}

// 14. Fix 8: Stop restores a destroyed Game entity and reverts loadGameLayer/unloadGameLayer + collision layers done
// during Play.
TEST_CASE(scene_model_stop_restores_destroyed_game_entity_and_load_game_during_play) {
  const std::string dir = testing::tempDir("scene_model_stop_game");
  const std::string game1 = writeFile(
      dir, "game1.json",
      R"({"format":"keep-scene","version":3,"layers":{"names":["layerA"]},"entities":[{"name":"Hero1","components":{"Transform":{}}}]})");
  const std::string game2 = writeFile(
      dir, "game2.json",
      R"({"format":"keep-scene","version":3,"layers":{"names":["layerB"]},"entities":[{"name":"Hero2","components":{"Transform":{}}}]})");
  const std::string sceneFile =
      writeFile(dir, "level.json",
                R"({"format":"keep-scene","version":3,"entities":[{"name":"Floor","components":{"Transform":{}}}]})");

  CHECK(engine.loadGameLayer(game1));
  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Floor").id() != -1; }, "level", 300);
  steps.step(0, [&engine, game1] {
    CHECK_EQ(engine.gameLayerPath(), game1);
    CHECK(engine.find("Hero1").id() != -1);
    CHECK(engine.physics().layers().indexOf("layerA") != -1);
    CHECK(!engine.editing().isSceneDirty(game1));
    engine.editing().play();
  });
  steps.step(2, [&engine, game2] {
    // Destroy Hero1, then swap Game layer to game2 during Play
    engine.entity(engine.find("Hero1").id()).destroy();
    CHECK_EQ(engine.find("Hero1").id(), -1);
    CHECK(engine.loadGameLayer(game2));
    CHECK(engine.find("Hero2").id() != -1);
    CHECK(engine.physics().layers().indexOf("layerB") != -1);
    engine.editing().stop();
  });
  steps.step(2, [&engine, game1] {
    // Stop restores game1, Hero1, layerA (not layerB), and clean dirty state
    CHECK_EQ(engine.gameLayerPath(), game1);
    CHECK(engine.find("Hero1").id() != -1);
    CHECK_EQ(engine.find("Hero2").id(), -1);
    CHECK(engine.physics().layers().indexOf("layerA") != -1);
    CHECK_EQ(engine.physics().layers().indexOf("layerB"), -1);
    CHECK(!engine.editing().isSceneDirty(game1));
  });
}

// 15. D5: Sky of a non-active additive scene is ignored; after setActiveScene to it, it counts.
TEST_CASE(scene_model_additive_scene_sky_counts_after_set_active_scene) {
  const std::string dir = testing::tempDir("scene_model_d5_sky");
  const std::string sceneA = writeFile(dir, "a.json",
                                       R"({"format":"keep-scene","version":3,"entities":[
        {"name":"SkyA","components":{"Skybox":{"color":[0.1,0.2,0.9]}}}
      ]})");
  const std::string sceneB = writeFile(dir, "b.json",
                                       R"({"format":"keep-scene","version":3,"entities":[
        {"name":"SkyB","components":{"Skybox":{"color":[0.9,0.2,0.1]}}}
      ]})");

  engine.loadScene(sceneA);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("SkyA").id() != -1; }, "scene A", 300);
  steps.step(0, [&engine, sceneB] { engine.loadSceneAdditive(sceneB); });
  steps.until([&engine] { return engine.find("SkyB").id() != -1; }, "scene B additive", 300);
  steps.step(1, [&engine, sceneB] {
    // Scene A is active -> SkyA wins
    CHECK_NEAR(engine.graphics().skyColor().b, 0.9f, 0.01f);
    CHECK(engine.setActiveScene(sceneB));
  });
  steps.step(1, [&engine] {
    // Scene B is now active -> SkyB wins
    CHECK_NEAR(engine.graphics().skyColor().r, 0.9f, 0.01f);
  });
}

// The active scene's Skybox wins over the Game layer's, even though the Game layer loaded first; a scene without one
// takes the Game layer's
TEST_CASE(scene_model_active_scene_sky_wins_over_game_layer) {
  const std::string dir = testing::tempDir("scene_model_game_sky");
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"GameSky","components":{"Skybox":{"color":[0.9,0.1,0.1],"ambientIntensity":0.7}}}
      ]})");
  const std::string withSky = writeFile(dir, "with_sky.json",
                                        R"({"format":"keep-scene","version":3,"entities":[
        {"name":"SceneSky","components":{"Skybox":{"color":[0.1,0.2,0.9],"ambientIntensity":0.3}}}
      ]})");
  const std::string withoutSky = writeFile(dir, "without_sky.json",
                                           R"({"format":"keep-scene","version":3,"entities":[
        {"name":"Floor","components":{"Transform":{}}}
      ]})");

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(withSky);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("SceneSky").id() != -1; }, "scene", 300);
  steps.step(1, [&engine, withoutSky] {
    CHECK(engine.find("GameSky").id() != -1);
    CHECK(engine.find("GameSky").id() < engine.find("SceneSky").id()); // found first by a plain scan
    CHECK_NEAR(engine.graphics().skyColor().b, 0.9f, 0.01f);
    CHECK_NEAR(engine.graphics().ambientIntensity(), 0.3f, 0.01f);
    engine.graphics().setSkyColor(glm::vec3(0.0f, 0.5f, 0.0f)); // changes the active scene's sky, not the Game layer's
    CHECK_NEAR(engine.get<Skybox>(engine.find("SceneSky").id()).color.g, 0.5f, 0.01f);
    CHECK_NEAR(engine.get<Skybox>(engine.find("GameSky").id()).color.r, 0.9f, 0.01f);
    engine.loadScene(withoutSky);
  });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Floor").id() != -1; }, "scene 2", 300);
  steps.step(1, [&engine, withSky] {
    CHECK_NEAR(engine.graphics().skyColor().r, 0.9f, 0.01f); // no sky of its own: the Game layer's
    CHECK_NEAR(engine.graphics().ambientIntensity(), 0.7f, 0.01f);
    // A setter gives the place a sky of its own, a copy of the Game layer's, and leaves the Game layer's alone
    engine.graphics().setSkyColor(glm::vec3(0.0f, 0.6f, 0.0f));
    CHECK_NEAR(engine.graphics().skyColor().g, 0.6f, 0.01f);
    CHECK_NEAR(engine.graphics().ambientIntensity(), 0.7f, 0.01f); // copied, so nothing else changed
    CHECK_NEAR(engine.get<Skybox>(engine.find("GameSky").id()).color.r, 0.9f, 0.01f);
    const Entity placeSky = engine.find("Sky").id();
    CHECK(placeSky != -1);
    engine.graphics().setSkyColor(glm::vec3(0.0f, 0.7f, 0.0f)); // the same one again, no second sky
    CHECK_EQ(engine.find("Sky").id(), placeSky);
    int skies = 0;
    engine.getComponentManager().forEachComponent<Skybox>([&skies](Entity, Skybox &) { ++skies; });
    CHECK_EQ(skies, 2);
  });
}

// 16. AreaEnvironment round-trips through v3 JSON; areas without override omit "environment".
TEST_CASE(scene_model_area_environment_round_trips) {
  const std::string dir = testing::tempDir("scene_model_area_env_rt");
  const std::string areaA =
      writeFile(dir, "area_a.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string areaB =
      writeFile(dir, "area_b.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", R"({"format":"keep-scene","version":3,"entities":[]})");

  auto expectedEnv = std::make_shared<AreaEnvironment>();
  expectedEnv->enabled = true;
  expectedEnv->blendDistance = 12.0f;
  expectedEnv->priority = 5;
  expectedEnv->overrideSkyColor = true;
  expectedEnv->skyColor = glm::vec3(0.2f, 0.4f, 0.1f);
  expectedEnv->overrideAmbient = true;
  expectedEnv->ambientColor = glm::vec3(0.3f, 0.5f, 0.2f);
  expectedEnv->ambientIntensity = 0.4f;
  expectedEnv->environmentIntensity = 0.75f;
  expectedEnv->overrideFog = true;
  expectedEnv->fogEnabled = true;
  expectedEnv->fogMode = 1;
  expectedEnv->fogColor = glm::vec3(0.15f, 0.25f, 0.1f);
  expectedEnv->fogStart = 5.0f;
  expectedEnv->fogFinish = 40.0f;
  expectedEnv->fogDensity = 0.045f;
  expectedEnv->overrideSun = true;
  expectedEnv->sunColor = glm::vec3(0.9f, 0.8f, 0.6f);
  expectedEnv->sunIntensity = 1.8f;
  expectedEnv->sunDirection = glm::vec3(0.2f, -1.0f, 0.1f);
  expectedEnv->overrideMusic = true;
  expectedEnv->music = "sounds/music.wav";
  expectedEnv->musicVolume = 0.6f;
  expectedEnv->musicFade = 2.0f;

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaA, areaB, expectedEnv] {
    SceneWorld world;
    SceneArea a;
    a.scene = areaA;
    a.load = AreaLoadMode::Always;
    a.hasBounds = true;
    a.min = glm::vec3(-10.0f, -2.0f, -10.0f);
    a.max = glm::vec3(10.0f, 10.0f, 10.0f);
    a.environment = *expectedEnv;

    SceneArea b;
    b.scene = areaB;
    b.load = AreaLoadMode::Always;

    world.areas = {a, b};
    CHECK(engine.editing().setSceneWorld(mainFile, world));
    CHECK(engine.editing().saveOpenScene(mainFile));

    // Verify raw JSON omits "environment" on area B
    std::ifstream in(mainFile);
    nlohmann::json saved;
    in >> saved;
    CHECK(saved["areas"].size() == 2);
    CHECK(saved["areas"][0].contains("environment"));
    CHECK(!saved["areas"][1].contains("environment"));

    engine.loadScene(mainFile);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene reloaded", 300);
  steps.step(0, [&engine, expectedEnv] {
    const EntityManager::Scene *reloaded = engine.getEntityManager().findScene(engine.getEntityManager().activeScene());
    CHECK(reloaded != nullptr);
    CHECK(reloaded->world.areas.size() == 2);
    CHECK(reloaded->world.areas[0].environment == *expectedEnv);
    CHECK(!reloaded->world.areas[1].environment.enabled);
  });
}

// 17. evaluateAreaEnvironment blends smoothly across blendDistance and respects priority.
TEST_CASE(scene_model_area_environment_blends_by_distance_and_priority) {
  (void)engine;
  steps.step(0, [] {
    SceneWorld world;
    SceneArea low;
    low.scene = "low.json";
    low.hasBounds = true;
    low.min = glm::vec3(0.0f, 0.0f, 0.0f);
    low.max = glm::vec3(10.0f, 10.0f, 10.0f);
    low.environment.enabled = true;
    low.environment.blendDistance = 10.0f;
    low.environment.priority = 1;
    low.environment.overrideSkyColor = true;
    low.environment.skyColor = glm::vec3(0.0f, 1.0f, 0.0f);
    low.environment.overrideMusic = true;
    low.environment.music = "sounds/low.wav";

    SceneArea high;
    high.scene = "high.json";
    high.hasBounds = true;
    high.min = glm::vec3(4.0f, 0.0f, 0.0f);
    high.max = glm::vec3(8.0f, 10.0f, 10.0f);
    high.environment.enabled = true;
    high.environment.blendDistance = 0.0f;
    high.environment.priority = 5;
    high.environment.overrideSkyColor = true;
    high.environment.skyColor = glm::vec3(1.0f, 0.0f, 0.0f);
    high.environment.overrideMusic = true;
    high.environment.music = "sounds/high.wav";

    world.areas = {high, low}; // intentionally out of priority order

    // Outside blend distance -> weight 0
    auto farOut = evaluateAreaEnvironment(world, glm::vec3(-15.0f, 5.0f, 5.0f));
    CHECK_NEAR(farOut.skyColorWeight, 0.0f, 1e-4f);
    CHECK(farOut.music.empty());

    // Halfway through blend distance (-5 from x=0, blend=10 -> smoothstep(0.5) = 0.5)
    auto mid = evaluateAreaEnvironment(world, glm::vec3(-5.0f, 5.0f, 5.0f));
    CHECK_NEAR(mid.skyColorWeight, 0.5f, 1e-4f);
    CHECK_NEAR(mid.skyColor.g, 1.0f, 1e-4f);
    CHECK(mid.music == "sounds/low.wav");

    // Inside low only -> full green
    auto inLow = evaluateAreaEnvironment(world, glm::vec3(1.0f, 5.0f, 5.0f));
    CHECK_NEAR(inLow.skyColorWeight, 1.0f, 1e-4f);
    CHECK_NEAR(inLow.skyColor.g, 1.0f, 1e-4f);
    CHECK(inLow.music == "sounds/low.wav");

    // Inside both -> higher priority (red) wins
    auto inBoth = evaluateAreaEnvironment(world, glm::vec3(6.0f, 5.0f, 5.0f));
    CHECK_NEAR(inBoth.skyColorWeight, 1.0f, 1e-4f);
    CHECK_NEAR(inBoth.skyColor.r, 1.0f, 1e-4f);
    CHECK_NEAR(inBoth.skyColor.g, 0.0f, 1e-4f);
    CHECK(inBoth.music == "sounds/high.wav");
  });
}

// 18. Entering an area with environment override updates RenderSystem areaEnvironment and pushes/pops its music.
TEST_CASE(scene_model_area_environment_renders_and_switches_music) {
  const std::string dir = testing::tempDir("scene_model_area_env_render");
  const std::string areaFile =
      writeFile(dir, "red_zone.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"Cam","components":{"Transform":{"position":[0,2,25]},"Camera":{"position":[0,2,25],"yaw":0,"pitch":0,"fov":60,"active":true}}},
        {"name":"Sky","components":{"Skybox":{"color":[0.0,0.0,0.0]}}}
      ]})");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Cam").id() != -1; }, "scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaFile] {
    SceneWorld world;
    SceneArea area;
    area.scene = areaFile;
    area.load = AreaLoadMode::Always;
    area.hasBounds = true;
    area.min = glm::vec3(-5.0f, -5.0f, -5.0f);
    area.max = glm::vec3(5.0f, 5.0f, 5.0f);
    area.environment.enabled = true;
    area.environment.blendDistance = 2.0f;
    area.environment.overrideSkyColor = true;
    area.environment.skyColor = glm::vec3(0.9f, 0.1f, 0.1f);
    area.environment.overrideMusic = true;
    area.environment.music = "sounds/music.wav";
    area.environment.musicFade = 0.0f;
    world.areas = {area};
    CHECK(engine.editing().setSceneWorld(mainFile, world));
  });
  steps.step(2, [&engine] {
    const auto &env = engine.getSystemManager().getSystem<RenderSystem>().areaEnvironment();
    CHECK_NEAR(env.skyColorWeight, 0.0f, 1e-4f);
    CHECK_EQ(engine.getSystemManager().getSystem<AudioSystem>().currentMusic(), 0u);
    engine.activeCamera()->position = glm::vec3(0.0f, 2.0f, 0.0f);
  });
  steps.step(2, [&engine] {
    const auto &env = engine.getSystemManager().getSystem<RenderSystem>().areaEnvironment();
    CHECK_NEAR(env.skyColorWeight, 1.0f, 1e-4f);
    CHECK_NEAR(env.skyColor.r, 0.9f, 1e-4f);
    CHECK(engine.getSystemManager().getSystem<AudioSystem>().currentMusic() != 0u);
    engine.activeCamera()->position = glm::vec3(0.0f, 2.0f, 25.0f);
  });
  steps.step(2, [&engine] {
    const auto &env = engine.getSystemManager().getSystem<RenderSystem>().areaEnvironment();
    CHECK_NEAR(env.skyColorWeight, 0.0f, 1e-4f);
    CHECK_EQ(engine.getSystemManager().getSystem<AudioSystem>().currentMusic(), 0u);
  });
}

// 19. Editing an area's environment is a change of the scene: marked as such, and undone.
TEST_CASE(scene_model_area_environment_edit_is_dirty_and_undoable) {
  const std::string dir = testing::tempDir("scene_model_area_env_dirty");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile =
      writeFile(dir, "main.json",
                "{\"format\":\"keep-scene\",\"version\":3,\"areas\":[{\"scene\":\"" + areaFile +
                    "\",\"load\":\"script\",\"bounds\":{\"min\":[-5,-5,-5],\"max\":[5,5,5]}}],\"entities\":[]}");
  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "scene loaded", 300);
  steps.step(2, [&engine, mainFile] {
    CHECK(!engine.editing().isSceneDirty());
    SceneWorld world = engine.editing().sceneWorld(mainFile);
    CHECK_EQ(world.areas.size(), size_t{1});
    if (world.areas.empty())
      return;
    world.areas[0].environment.enabled = true;
    world.areas[0].environment.overrideFog = true;
    CHECK(engine.editing().setSceneWorld(mainFile, world));
    CHECK(engine.editing().isSceneDirty());
    world.areas[0].environment.fogDensity = 0.5f; // a field of it alone, too
    CHECK(engine.editing().setSceneWorld(mainFile, world));
    world.areas[0].environment.overrideSky = true;
    world.areas[0].environment.skyPath = "textures/sky.hdr";
    world.areas[0].environment.skyIntensity = 1.5f;
    world.areas[0].environment.skyRotation = 30.0f;
    world.areas[0].environment.overrideSun = true;
    world.areas[0].environment.sunShadows = false;
    CHECK(engine.editing().setSceneWorld(mainFile, world));
    engine.editing().undo();
  });
  steps.step(2, [&engine, mainFile] {
    const SceneWorld world = engine.editing().sceneWorld(mainFile);
    CHECK_EQ(world.areas.size(), size_t{1});
    if (world.areas.empty())
      return;
    CHECK(!world.areas[0].environment.overrideSky);
    CHECK(world.areas[0].environment.skyPath.empty());
    CHECK(world.areas[0].environment.sunShadows);
    CHECK_NEAR(world.areas[0].environment.fogDensity, 0.5f, 1e-6f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, mainFile] {
    const SceneWorld world = engine.editing().sceneWorld(mainFile);
    CHECK_EQ(world.areas.size(), size_t{1});
    if (world.areas.empty())
      return;
    CHECK(world.areas[0].environment.enabled);
    CHECK_NEAR(world.areas[0].environment.fogDensity, 0.02f, 1e-6f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, mainFile] {
    const SceneWorld world = engine.editing().sceneWorld(mainFile);
    CHECK_EQ(world.areas.size(), size_t{1});
    if (!world.areas.empty())
      CHECK(!world.areas[0].environment.enabled);
    CHECK(!engine.editing().isSceneDirty());
  });
}

// 20. The extra assets folder (the examples'): listed along with the game's own, and named as "../assets/..." in files.
TEST_CASE(scene_model_extra_assets_folder_is_listed_and_maps_back) {
  namespace fs = std::filesystem;
  const std::string dir = testing::tempDir("scene_model_extra_assets");
  const std::string own = dir + "/own", extra = dir + "/extra";
  for (const std::string &root : {own, extra})
    fs::create_directories(root + "/scenes");
  writeFile(extra, "scenes/demo.json", "{}");
  writeFile(extra, "scenes/both.json", "{}");
  const std::string saved = EngineConfig::extraAssetsDir();
  const std::string savedOverlay = EngineConfig::assetsOverlay();
  EngineConfig::extraAssetsDir() = extra;
  EngineConfig::assetsOverlay() = own; // stands for the game's assets/, whose scenes folder is empty

  const std::vector<std::string> scenes = engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR);
  CHECK_EQ(scenes.size(), size_t{2});
  CHECK_EQ(std::count(scenes.begin(), scenes.end(), "../assets/scenes/demo.json"), 1);
  CHECK_EQ(EngineConfig::resolveFolders(EngineConfig::SCENES_DIR).size(), size_t{2});
  CHECK_EQ(EngineConfig::relativePath(extra + "/scenes/demo.json"), std::string("../assets/scenes/demo.json"));
  CHECK_EQ(EngineConfig::relativePath(dir + "/elsewhere.json").find("../assets/"), std::string::npos);
  // Hidden by a file of the game's own: not called by its name
  writeFile(own, "scenes/both.json", "{}");
  CHECK(EngineConfig::relativePath(extra + "/scenes/both.json") != "../assets/scenes/both.json");

  EngineConfig::extraAssetsDir() = saved;
  EngineConfig::assetsOverlay() = savedOverlay;
}

// D1: Saving Game layer and Scene writes only each file's own collision layers, never merged layers.
TEST_CASE(scene_model_save_keeps_layers_per_file) {
  const std::string dir = testing::tempDir("scene_model_layers_per_file");
  const std::string gameFile = writeFile(
      dir, "game.json",
      R"({"format":"keep-scene","version":3,"layers":{"custom":["game_only"]},"entities":[{"name":"Hero","components":{"Transform":{}}}]})");
  const std::string sceneFile = writeFile(
      dir, "level.json",
      R"({"format":"keep-scene","version":3,"layers":{"custom":["scene_only"]},"entities":[{"name":"Floor","components":{"Transform":{}}}]})");

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(sceneFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "level to load", 200);
  steps.step(1, [&engine, gameFile, sceneFile] {
    CHECK(engine.editing().saveOpenScene(gameFile));
    CHECK(engine.editing().saveOpenScene(sceneFile));

    std::ifstream gi(gameFile), si(sceneFile);
    const nlohmann::json gj = nlohmann::json::parse(gi);
    const nlohmann::json sj = nlohmann::json::parse(si);
    CHECK(gj.contains("layers"));
    CHECK(sj.contains("layers"));
    const auto gCustom = gj["layers"]["custom"].get<std::vector<std::string>>();
    const auto sCustom = sj["layers"]["custom"].get<std::vector<std::string>>();
    CHECK(std::find(gCustom.begin(), gCustom.end(), "game_only") != gCustom.end());
    CHECK(std::find(gCustom.begin(), gCustom.end(), "scene_only") == gCustom.end());
    CHECK(std::find(sCustom.begin(), sCustom.end(), "scene_only") != sCustom.end());
    CHECK(std::find(sCustom.begin(), sCustom.end(), "game_only") == sCustom.end());
  });
}

// D2: Streamed area load/unload preserves the undo stack, and undoing after unload does not crash.
TEST_CASE(scene_model_streamed_load_unload_keeps_undo_stack) {
  const std::string dir = testing::tempDir("scene_model_stream_undo");
  const std::string areaFile = writeFile(
      dir, "area.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"AreaProp","components":{"Transform":{"position":[100,0,0]}}}]})");
  const std::string mainFile = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":15,\"unloadDistance\":25,\"areas\":["
      "{\"scene\":\"" +
          areaFile +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[95,-5,-5],\"max\":[105,5,5]}}"
          "],\"entities\":["
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[100,0,0]}}},"
          "{\"name\":\"MainProp\",\"components\":{\"Transform\":{\"position\":[0,0,0]}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[0,3,8]},\"Camera\":{\"active\":true,\"position\":[0,3,8]}}}"
          "]}");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AreaProp").id() != -1; }, "area to stream in",
              200);
  steps.step(1, [&engine] {
    // Make an undoable edit while the area is loaded, then move focus far away so the area unloads
    engine.editing().beginCheckpoint();
    engine.get<Transform>(engine.find("MainProp").id()).position.x = 7.0f;
    engine.editing().endCheckpoint();
    CHECK(engine.editing().canUndo());
    engine.get<Transform>(engine.find("Walker").id()).position.x = -200.0f;
  });
  steps.until([&engine] { return engine.find("AreaProp").id() == -1; }, "area to stream out", 240);
  steps.step(1, [&engine] {
    CHECK(engine.editing().canUndo());
    engine.editing().undo();
  });
  steps.step(2, [&engine] {
    const Entity prop = engine.find("MainProp").id();
    CHECK(prop != -1);
    CHECK_NEAR(engine.get<Transform>(prop).position.x, 0.0f, 1e-4f);
    CHECK_EQ(engine.find("AreaProp").id(), -1);
  });
}

// D3: Dragging an area bound for 30 frames under an open checkpoint gives 1 undo step and restores on undo.
TEST_CASE(scene_model_area_bound_drag_is_one_undo_step) {
  const std::string dir = testing::tempDir("scene_model_drag_undo");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile =
      writeFile(dir, "main.json",
                "{\"format\":\"keep-scene\",\"version\":3,\"loadDistance\":15,\"unloadDistance\":25,\"areas\":["
                "{\"scene\":\"" +
                    areaFile +
                    "\",\"load\":\"distance\",\"bounds\":{\"min\":[0,0,0],\"max\":[10,10,10]}}"
                    "],\"entities\":[]}");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main to load", 200);
  steps.step(1, [&engine, mainFile] {
    const uint64_t seqBefore = engine.editing().undoSequence();
    engine.editing().beginCheckpoint();
    for (int f = 1; f <= 30; ++f) {
      SceneWorld w = engine.editing().sceneWorld(mainFile);
      w.areas[0].min.x = static_cast<float>(f);
      w.areas[0].max.x = 10.0f + static_cast<float>(f);
      CHECK(engine.editing().setSceneWorld(mainFile, w));
    }
    engine.editing().endCheckpoint();
    CHECK_EQ(engine.editing().undoSequence(), seqBefore + 1);
    CHECK_NEAR(engine.editing().sceneWorld(mainFile).areas[0].min.x, 30.0f, 1e-4f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, mainFile] {
    CHECK_NEAR(engine.editing().sceneWorld(mainFile).areas[0].min.x, 0.0f, 1e-4f);
    CHECK_NEAR(engine.editing().sceneWorld(mainFile).areas[0].max.x, 10.0f, 1e-4f);
  });
}

// D4: Area with auto bounds: editing content, saving parent, and reloading saves the updated box.
TEST_CASE(scene_model_auto_bounds_saved_with_parent) {
  const std::string dir = testing::tempDir("scene_model_auto_bounds_save");
  const std::string areaFile = writeFile(dir, "area.json",
                                         R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"Box","components":{"Transform":{"position":[0,0,0]},"Model":{"path":"models/box/box.obj"}}}
      ]})");
  const std::string mainFile = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"loadDistance\":40,\"unloadDistance\":60,\"areas\":["
      "{\"scene\":\"" +
          areaFile +
          "\",\"load\":\"always\",\"bounds\":{\"min\":[-1,-1,-1],\"max\":[1,1,1]},\"autoBounds\":true,\"margin\":2}"
          "],\"entities\":[]}");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Box").id() != -1; }, "area to load", 200);
  steps.step(1, [&engine, mainFile] {
    engine.get<Transform>(engine.find("Box").id()).position = glm::vec3(15.0f, 0.0f, 0.0f);
    engine.getSystemManager().getSystem<EditorUISystem>().updateAutoBounds(engine);
    CHECK(engine.editing().saveOpenScene(mainFile));
    engine.loadScene(mainFile);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "parent to reload", 200);
  steps.step(1, [&engine, mainFile] {
    const SceneWorld reloaded = engine.editing().sceneWorld(mainFile);
    CHECK_EQ(reloaded.areas.size(), size_t{1});
    if (!reloaded.areas.empty())
      CHECK(reloaded.areas[0].min.x > 10.0f);
  });
}

// D5: Move parent with two children Game -> scene -> area: each saved file holds only its own entities,
// world transforms unchanged, undo restores sceneOf and parents, runtime entities never saved.
TEST_CASE(scene_model_move_subtree_between_game_scene_and_area) {
  const std::string dir = testing::tempDir("scene_model_move_subtree");
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"Root","components":{"Transform":{"position":[2,1,0]}}},
        {"name":"ChildA","components":{"Transform":{"position":[4,1,0]},"Parent":{"parent":0}}},
        {"name":"ChildB","components":{"Transform":{"position":[2,3,0]},"Parent":{"parent":0}}}
      ]})");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json",
                                         "{\"format\":\"keep-scene\",\"version\":3,\"areas\":["
                                         "{\"scene\":\"" +
                                             areaFile +
                                             "\",\"load\":\"always\"}"
                                             "],\"entities\":[]}");

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.getEntityManager().scenes().size() >= 2; },
              "main and area to load", 200);
  steps.step(1, [&engine, gameFile, mainFile, areaFile] {
    const Entity root = engine.find("Root").id();
    const Entity childA = engine.find("ChildA").id();
    const Entity childB = engine.find("ChildB").id();
    CHECK(root != -1 && childA != -1 && childB != -1);
    // Also attach a runtime entity to verify runtime entities are never saved
    engine.create("RuntimeTag", EntityDesc{});

    // Game -> main scene
    CHECK(engine.editing().moveToScene(root, mainFile));
    const int mainId = engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(mainFile));
    CHECK_EQ(engine.getEntityManager().sceneOf(root), mainId);
    CHECK_EQ(engine.getEntityManager().sceneOf(childA), mainId);
    CHECK_EQ(engine.getEntityManager().sceneOf(childB), mainId);
    CHECK_NEAR(engine.get<Transform>(root).position.x, 2.0f, 1e-4f);
    CHECK_NEAR(engine.get<Transform>(childA).position.x, 4.0f, 1e-4f);
    CHECK_NEAR(engine.get<Transform>(childB).position.y, 3.0f, 1e-4f);

    // Main scene -> area
    CHECK(engine.editing().moveToScene(root, areaFile));
    const int areaId = engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(areaFile));
    CHECK_EQ(engine.getEntityManager().sceneOf(root), areaId);
    CHECK_EQ(engine.getEntityManager().sceneOf(childA), areaId);
    CHECK_EQ(engine.getEntityManager().sceneOf(childB), areaId);

    CHECK(engine.editing().saveOpenScene(gameFile));
    CHECK(engine.editing().saveOpenScene(mainFile));
    CHECK(engine.editing().saveOpenScene(areaFile));

    auto countEntities = [](const std::string &path) {
      std::ifstream in(path);
      return nlohmann::json::parse(in)["entities"].size();
    };
    CHECK_EQ(countEntities(gameFile), size_t{0});
    CHECK_EQ(countEntities(mainFile), size_t{0});
    CHECK_EQ(countEntities(areaFile), size_t{3});

    // Undo restores sceneOf and parents back to main scene
    engine.editing().undo();
  });
  steps.step(2, [&engine, mainFile] {
    const int mainId = engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(mainFile));
    const Entity root = engine.find("Root").id();
    const Entity childA = engine.find("ChildA").id();
    CHECK_EQ(engine.getEntityManager().sceneOf(root), mainId);
    CHECK_EQ(engine.getEntityManager().sceneOf(childA), mainId);
    CHECK_EQ(engine.getSystemManager().getSystem<TransformSystem>().getParent(engine.getComponentManager(), childA),
             root);
  });
}

// D5: Moving a prefab part alone is refused.
TEST_CASE(scene_model_move_prefab_part_alone_is_refused) {
  const std::string dir = testing::tempDir("scene_model_prefab_part");
  const std::string prefabFile = writeFile(dir, "prop.json",
                                           R"({"format":"keep-scene","version":3,"entities":[
        {"name":"PrefabRoot","components":{"Transform":{}}},
        {"name":"PrefabChild","components":{"Transform":{"position":[1,0,0]},"Parent":{"parent":0}}}
      ]})");
  const std::string areaFile =
      writeFile(dir, "area.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json",
                                         "{\"format\":\"keep-scene\",\"version\":3,\"areas\":["
                                         "{\"scene\":\"" +
                                             areaFile +
                                             "\",\"load\":\"always\"}"
                                             "],\"entities\":[]}");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.getEntityManager().scenes().size() >= 2; },
              "scenes to load", 200);
  steps.step(1, [&engine, prefabFile, areaFile] {
    engine.getEntityManager().setCreatingRuntime(false);
    const Entity root = engine.spawn(prefabFile).id();
    engine.getEntityManager().setCreatingRuntime(true);
    const Entity child = engine.find("PrefabChild").id();
    CHECK(root != -1 && child != -1);

    auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
    CHECK(!editor.moveEntityToScene(engine, child, areaFile));
    CHECK(!editor.statusMessage().empty());
    // The prefab instance root itself CAN be moved (with its child)
    CHECK(editor.moveEntityToScene(engine, root, areaFile));
    const int areaId = engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(areaFile));
    CHECK_EQ(engine.getEntityManager().sceneOf(root), areaId);
    CHECK_EQ(engine.getEntityManager().sceneOf(child), areaId);
  });
}

// D7/Save As: Save As on an area-kind scene preserves "kind": "area".
TEST_CASE(scene_model_save_as_area_keeps_kind) {
  const std::string dir = testing::tempDir("scene_model_save_as_area");
  const std::string areaFile = writeFile(
      dir, "area.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"P","components":{"Transform":{}}}]})");
  const std::string copyFile = dir + "/area_copy.json";

  engine.loadScene(areaFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "area to load", 200);
  steps.step(1, [&engine, copyFile] {
    CHECK(engine.editing().saveScene(copyFile));
    CHECK_EQ(SceneSerializer::readKind(copyFile), std::string("area"));
  });
}

// D10: Saving game.json preserves unknown top-level keys (and keys loadGameLayer ignores).
TEST_CASE(scene_model_save_game_preserves_unknown_top_level_keys) {
  const std::string dir = testing::tempDir("scene_model_game_keys");
  const std::string gameFile = writeFile(
      dir, "game.json",
      R"({"format":"keep-scene","version":3,"customMeta":{"build":42},"focus":"Hero","entities":[{"name":"Hero","components":{"Transform":{}}}]})");

  CHECK(engine.loadGameLayer(gameFile));
  CHECK(engine.editing().saveOpenScene(gameFile));
  std::ifstream in(gameFile);
  const nlohmann::json saved = nlohmann::json::parse(in);
  CHECK(saved.contains("customMeta"));
  CHECK_EQ(saved["customMeta"]["build"].get<int>(), 42);
  CHECK(saved.contains("focus"));
  CHECK_EQ(saved["focus"].get<std::string>(), std::string("Hero"));
}

// D7: a new area held only in memory (as the editor's "New area" makes it) counts as unsaved even while empty, so
// saving the parent's dirty scenes writes its file too and the parent's "areas" entry never points at nothing
TEST_CASE(scene_model_new_empty_area_in_memory_is_dirty_and_saved) {
  const std::string dir = testing::tempDir("scene_model_new_empty_area");
  const std::string areaFile = dir + "/area_1.json";
  steps.step(1, [&engine, areaFile] {
    EntityManager &entities = engine.getEntityManager();
    const int area = entities.openScene(areaFile, SceneSerializer::sceneKey(areaFile));
    entities.setSceneKind(area, "area");
    CHECK(engine.editing().isSceneDirty(areaFile));
    CHECK(engine.editing().saveOpenScene(areaFile));
    CHECK(std::filesystem::exists(areaFile));
    CHECK_EQ(SceneSerializer::readKind(areaFile), std::string("area"));
    CHECK(!engine.editing().isSceneDirty(areaFile));
  });
}

// Ctrl+D keeps each copy in its original's scene (a Game prop is not duplicated into the level file), and the
// Explorer refuses to parent a Running entity to a scene entity or the other way round
TEST_CASE(scene_model_duplicate_stays_in_the_originals_scene_and_running_is_not_parented_to_scenes) {
  const std::string dir = testing::tempDir("scene_model_duplicate");
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":3,"entities":[
        {"name":"GameProp","components":{"Transform":{"position":[1,0,0]}}},
        {"name":"GameChild","components":{"Transform":{"position":[1,1,0]},"Parent":{"parent":0}}}
      ]})");
  const std::string areaFile = writeFile(dir, "area.json",
                                         R"({"format":"keep-scene","version":3,"kind":"area","entities":[
        {"name":"AreaProp","components":{"Transform":{"position":[5,0,0]}}}
      ]})");
  const std::string mainFile =
      writeFile(dir, "main.json",
                "{\"format\":\"keep-scene\",\"version\":3,\"areas\":["
                "{\"scene\":\"" +
                    areaFile +
                    "\",\"load\":\"always\"}"
                    "],\"entities\":[{\"name\":\"LevelProp\",\"components\":{\"Transform\":{}}}]}");

  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AreaProp").id() != -1; },
              "main and area to load", 200);
  steps.step(1, [&engine, gameFile, areaFile] {
    auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
    EntityManager &entities = engine.getEntityManager();
    const int gameId = entities.gameSceneId();
    const int areaId = entities.findSceneByKey(SceneSerializer::sceneKey(areaFile));
    CHECK(gameId != -1 && areaId != -1 && areaId != entities.activeScene());

    editor.selectOnly(engine.find("GameProp").id());
    editor.duplicateSelected(engine, engine.getSystemManager(), engine.getComponentManager());
    const Entity gameCopy = engine.find("GameProp (1)").id();
    CHECK(gameCopy != -1);
    CHECK_EQ(entities.sceneOf(gameCopy), gameId);
    for (Entity child :
         engine.getSystemManager().getSystem<TransformSystem>().getDescendants(engine.getComponentManager(), gameCopy))
      CHECK_EQ(entities.sceneOf(child), gameId);

    editor.selectOnly(engine.find("AreaProp").id());
    editor.duplicateSelected(engine, engine.getSystemManager(), engine.getComponentManager());
    const Entity areaCopy = engine.find("AreaProp (1)").id();
    CHECK(areaCopy != -1);
    CHECK_EQ(entities.sceneOf(areaCopy), areaId);

    // Running <-> scene parenting is refused; scene <-> scene and running <-> running are allowed
    const Entity running = engine.create("Running", EntityDesc{}).id();
    const Entity running2 = engine.create("Running2", EntityDesc{}).id();
    CHECK_EQ(entities.sceneOf(running), -1);
    const Entity level = engine.find("LevelProp").id();
    CHECK(!editor.reparentAllowed(engine, running, level));
    CHECK(!editor.reparentAllowed(engine, level, running));
    CHECK(editor.reparentAllowed(engine, gameCopy, level));
    CHECK(editor.reparentAllowed(engine, running, running2));
    CHECK(editor.reparentAllowed(engine, running, -1));
  });
}

// An area whose unload was queued (the focus walked away) but that became the active scene before the unload was
// applied stays loaded
TEST_CASE(scene_model_streamed_unload_rechecks_protection_when_applied) {
  const std::string dir = testing::tempDir("scene_model_stream_recheck");
  const std::string areaFile = writeFile(
      dir, "area.json",
      R"({"format":"keep-scene","version":3,"kind":"area","entities":[{"name":"AreaProp","components":{"Transform":{"position":[100,0,0]}}}]})");
  const std::string mainFile = writeFile(
      dir, "main.json",
      "{\"format\":\"keep-scene\",\"version\":3,\"focus\":\"Walker\","
      "\"loadDistance\":15,\"unloadDistance\":25,\"areas\":["
      "{\"scene\":\"" +
          areaFile +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[95,-5,-5],\"max\":[105,5,5]}}"
          "],\"entities\":["
          "{\"name\":\"Walker\",\"components\":{\"Transform\":{\"position\":[100,0,0]}}},"
          "{\"name\":\"Camera\",\"components\":{\"Transform\":{\"position\":[0,3,8]},\"Camera\":{\"active\":true,\"position\":[0,3,8]}}}"
          "]}");

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("AreaProp").id() != -1; }, "area to stream in",
              200);
  steps.step(1, [&engine] { engine.get<Transform>(engine.find("Walker").id()).position.x = -200.0f; });
  auto stateOf = [](Engine &engine) {
    for (const StreamingArea &area : engine.getSystemManager().getSystem<StreamingSystem>().areas())
      return area.state;
    return StreamingState::Unloaded;
  };
  // The frame streaming asks for the unload, the area is made the active scene: the queued unload must not apply
  steps.until(
      [&engine, stateOf, areaFile] {
        if (stateOf(engine) != StreamingState::Unloading)
          return false;
        CHECK(engine.setActiveScene(areaFile));
        return true;
      },
      "the unload to be queued", 240);
  // (The area, now active, gives streaming its own list of areas, which is empty: what counts is that it stays open)
  steps.step(10, [&engine, areaFile] {
    CHECK(engine.find("AreaProp").id() != -1);
    CHECK_EQ(engine.getEntityManager().activeScene(),
             engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(areaFile)));
  });
}

TEST_CASE(scene_model_area_sky_round_trips) {
  const std::string dir = testing::tempDir("scene_model_area_sky_rt");
  const std::string areaA =
      writeFile(dir, "area_a.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string areaB =
      writeFile(dir, "area_b.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string areaBad =
      writeFile(dir, "area_bad.json", R"({"format":"keep-scene","version":3,"kind":"area","entities":[]})");
  const std::string mainFile = writeFile(dir, "main.json", R"({"format":"keep-scene","version":3,"entities":[]})");

  auto expectedA = std::make_shared<AreaEnvironment>();
  expectedA->enabled = true;
  expectedA->overrideSky = true;
  expectedA->skyPath = "textures/snow_sky.hdr";
  expectedA->skyIntensity = 1.75f;
  expectedA->skyRotation = 45.0f;
  expectedA->overrideSun = true;
  expectedA->sunColor = glm::vec3(1.0f, 0.9f, 0.7f);
  expectedA->sunIntensity = 2.0f;
  expectedA->sunDirection = glm::vec3(0.0f, -1.0f, 0.0f);
  expectedA->sunShadows = false;

  auto expectedB = std::make_shared<AreaEnvironment>();
  expectedB->enabled = true;
  expectedB->overrideSun = true;
  expectedB->sunShadows = true; // default: "shadows" key must be omitted

  engine.loadScene(mainFile);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene loaded", 300);
  steps.step(0, [&engine, mainFile, areaA, areaB, expectedA, expectedB] {
    SceneWorld world;
    SceneArea a;
    a.scene = areaA;
    a.load = AreaLoadMode::Always;
    a.hasBounds = true;
    a.min = glm::vec3(-5.0f);
    a.max = glm::vec3(5.0f);
    a.environment = *expectedA;

    SceneArea b;
    b.scene = areaB;
    b.load = AreaLoadMode::Always;
    b.hasBounds = true;
    b.min = glm::vec3(10.0f);
    b.max = glm::vec3(20.0f);
    b.environment = *expectedB;

    world.areas = {a, b};
    CHECK(engine.editing().setSceneWorld(mainFile, world));
    CHECK(engine.editing().saveOpenScene(mainFile));

    std::ifstream in(mainFile);
    nlohmann::json saved;
    in >> saved;
    CHECK(saved["areas"].size() == 2);
    const auto &envA = saved["areas"][0]["environment"];
    CHECK(envA.contains("sky"));
    CHECK(envA["sky"]["path"] == "textures/snow_sky.hdr");
    CHECK_NEAR(envA["sky"]["intensity"].get<float>(), 1.75f, 1e-4f);
    CHECK_NEAR(envA["sky"]["rotation"].get<float>(), 45.0f, 1e-4f);
    CHECK(envA["sun"].contains("shadows"));
    CHECK(envA["sun"]["shadows"] == false);

    const auto &envB = saved["areas"][1]["environment"];
    CHECK(!envB.contains("sky"));
    CHECK(!envB["sun"].contains("shadows"));

    engine.loadScene(mainFile);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "main scene reloaded", 300);
  steps.step(0, [&engine, expectedA, expectedB, dir, areaBad] {
    const EntityManager::Scene *reloaded = engine.getEntityManager().findScene(engine.getEntityManager().activeScene());
    CHECK(reloaded != nullptr);
    CHECK(reloaded->world.areas.size() == 2);
    CHECK(reloaded->world.areas[0].environment == *expectedA);
    CHECK(reloaded->world.areas[1].environment == *expectedB);

    // Sky without a path is ignored with a warning
    const std::string badFile = writeFile(dir, "bad.json",
                                          "{\"format\":\"keep-scene\",\"version\":3,\"areas\":["
                                          "{\"scene\":\"" +
                                              areaBad +
                                              "\",\"load\":\"always\",\"environment\":{\"sky\":{\"intensity\":2.0}}}"
                                              "],\"entities\":[]}");
    engine.loadScene(badFile);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "bad sky scene loaded", 300);
  steps.step(0, [&engine] {
    const EntityManager::Scene *reloaded = engine.getEntityManager().findScene(engine.getEntityManager().activeScene());
    CHECK(reloaded != nullptr);
    CHECK(reloaded->world.areas.size() == 1);
    CHECK(!reloaded->world.areas[0].environment.overrideSky);
    CHECK(reloaded->world.areas[0].environment.skyPath.empty());
  });
}

TEST_CASE(area_sky_slots_resolve_by_weight_and_priority) {
  (void)engine;
  steps.step(0, [] {
    // No area -> scene alone
    const SkySlots none = resolveSkySlots({}, {});
    CHECK_EQ(none.a, -1);
    CHECK_EQ(none.b, -2);
    CHECK_NEAR(none.blend, 0.0f, 1e-5f);

    // Inside one area (w = 1) -> that area alone
    const SkySlots inside = resolveSkySlots({{0, 0, 1.0f}}, none);
    CHECK_EQ(inside.a, 0);
    CHECK_EQ(inside.b, -2);
    CHECK_NEAR(inside.blend, 0.0f, 1e-5f);

    // Half way (w = 0.5) -> scene and area, blend 0.5 (scene first on tie)
    const SkySlots half = resolveSkySlots({{0, 0, 0.5f}}, none);
    CHECK_EQ(half.a, -1);
    CHECK_EQ(half.b, 0);
    CHECK_NEAR(half.blend, 0.5f, 1e-5f);

    // Two areas next to each other: area 0 at w = 1 drops scene, area 1 (higher priority) at w = 0.75 takes larger
    // share
    const SkySlots twoOverlap = resolveSkySlots({{0, 0, 1.0f}, {1, 1, 0.75f}}, none);
    CHECK_EQ(twoOverlap.a, 1);
    CHECK_EQ(twoOverlap.b, 0);
    CHECK_NEAR(twoOverlap.blend, 0.25f, 1e-5f);

    // Both at w = 1 -> higher priority wins alone
    const SkySlots twoFull = resolveSkySlots({{0, 0, 1.0f}, {1, 1, 1.0f}}, none);
    CHECK_EQ(twoFull.a, 1);
    CHECK_EQ(twoFull.b, -2);
    CHECK_NEAR(twoFull.blend, 0.0f, 1e-5f);

    // Three areas -> the two largest survive (c0 = 0.2*0.6 = 0.12, c1 = 0.5*0.6 = 0.30, c2 = 0.40, scene = 0.18)
    // Wait: scene starts 1; after a0(w=0.5): scene=0.5, a0=0.5;
    // after a1(w=0.5): scene=0.25, a0=0.25, a1=0.5;
    // after a2(w=0.4): scene=0.15, a0=0.15, a1=0.30, a2=0.40 -> top two are a2 (0.40) and a1 (0.30)
    const SkySlots three = resolveSkySlots({{0, 0, 0.5f}, {1, 1, 0.5f}, {2, 2, 0.4f}}, none);
    CHECK_EQ(three.a, 2);
    CHECK_EQ(three.b, 1);
    CHECK_NEAR(three.blend, 0.30f / 0.70f, 1e-5f);

    // Stability: same two sources in swapped dominance keep their slots, swapping blend instead
    const SkySlots stable = resolveSkySlots({{0, 0, 0.75f}}, half); // half had a = -1, b = 0
    CHECK_EQ(stable.a, -1);
    CHECK_EQ(stable.b, 0);
    CHECK_NEAR(stable.blend, 0.75f, 1e-5f);
  });
}

// The sun shadow, like the sky, is the place's: the active scene's sun wins over the Game layer's, which casts it where
// the scene has none
TEST_CASE(scene_model_active_scene_sun_casts_the_shadow_over_game_layer) {
  const std::string dir = testing::tempDir("scene_model_game_sun");
  const std::string gameFile = writeFile(dir, "game.json",
                                         R"({"format":"keep-scene","version":4,"entities":[
        {"name":"GameSun","components":{"Transform":{},"Light":{"type":"directional","castShadows":true}}}
      ]})");
  const std::string withSun = writeFile(dir, "with_sun.json",
                                        R"({"format":"keep-scene","version":4,"entities":[
        {"name":"SceneSun","components":{"Transform":{},"Light":{"type":"directional","castShadows":true}}}
      ]})");
  const std::string withoutSun =
      writeFile(dir, "without_sun.json",
                R"({"format":"keep-scene","version":4,"entities":[{"name":"Floor","components":{"Transform":{}}}]})");
  CHECK(engine.loadGameLayer(gameFile));
  engine.loadScene(withSun);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("SceneSun").id() != -1; }, "scene", 300);
  steps.step(1, [&engine, withoutSun] {
    auto &lights = engine.getSystemManager().getSystem<LightSystem>();
    CHECK(engine.find("GameSun").id() < engine.find("SceneSun").id()); // first by a plain scan
    CHECK_EQ(lights.shadowSun(engine.getComponentManager(), &engine.getEntityManager()), engine.find("SceneSun").id());
    engine.loadScene(withoutSun);
  });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Floor").id() != -1; }, "scene 2", 300);
  steps.step(1, [&engine] {
    auto &lights = engine.getSystemManager().getSystem<LightSystem>();
    CHECK_EQ(lights.shadowSun(engine.getComponentManager(), &engine.getEntityManager()), engine.find("GameSun").id());
  });
}
