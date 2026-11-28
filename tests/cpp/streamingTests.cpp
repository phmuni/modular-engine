// Streaming of scenes by distance: areas load as the focus nears them and unload as it leaves (with a gap between the
// two distances), one start per frame nearest first, never half an area, never a scene that is in use.

#include "components/transform.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "systems/navigationSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/stateSystem.h"
#include "testing.h"
#include <SDL3/SDL_timer.h>
#include <fstream>
#include <memory>

namespace {
const std::string kDir = "../tests/fixtures/streaming/";
std::string fixture(const char *name) { return kDir + name; }

// The state of the area whose scene file name contains `name` ("area_a")
StreamingState stateOf(Engine &engine, const char *name) {
  for (const StreamingArea &area : engine.streamingAreas())
    if (area.scene.find(name) != std::string::npos)
      return area.state;
  testing::fail(__FILE__, __LINE__, std::string("no area ") + name);
  return StreamingState::Unloaded;
}

bool isLoaded(Engine &engine, const char *name) { return stateOf(engine, name) == StreamingState::Loaded; }
bool isUnloaded(Engine &engine, const char *name) { return stateOf(engine, name) == StreamingState::Unloaded; }

void moveTo(Engine &engine, Entity focus, float x) { engine.get<Transform>(focus).position = glm::vec3(x, 0.0f, 0.0f); }

// The hub open and a focus entity at the origin; `then` runs once they are there
void openHub(Engine &engine, testing::Steps &steps, const std::shared_ptr<Entity> &focus) {
  engine.loadScene(fixture("hub.json"));
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the hub to load", 300);
  steps.step(0, [&engine, focus] { *focus = engine.create("Focus", Desc().at(0, 0, 0)).id(); });
}

bool open(Engine &engine, const std::string &scene) {
  const std::vector<std::string> scenes = engine.loadedScenes();
  const std::string key = SceneSerializer::sceneKey(scene);
  for (const std::string &path : scenes)
    if (SceneSerializer::sceneKey(path) == key)
      return true;
  return false;
}

std::string writeWorld(const std::string &folder, const char *name, const std::string &text) {
  const std::string path = folder + "/" + name;
  std::ofstream(path) << text;
  return path;
}
} // namespace

TEST_CASE(streaming_loads_when_near_and_unloads_when_far_with_hysteresis) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    CHECK(engine.isStreaming());
    CHECK_EQ(engine.streamingAreas().size(), size_t(3));
    CHECK(isUnloaded(engine, "area_a")); // 20 away, load distance 15
    CHECK_NEAR(engine.streamingAreas()[0].distance, 20.0f, 0.01f);
    CHECK_NEAR(engine.streamingAreas()[0].loadDistance, 15.0f, 0.001f);
    CHECK_NEAR(engine.streamingAreas()[0].unloadDistance, 25.0f, 0.001f);
  });
  steps.step(20, [&engine, focus] {
    CHECK(isUnloaded(engine, "area_a")); // nothing near: nothing loads
    CHECK_EQ(engine.findEntity("A Floor"), -1);
    moveTo(engine, *focus, 10.0f); // 10 from the box
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A to load", 120);
  steps.step(0, [&engine] {
    CHECK(engine.findEntity("A Floor") != -1);
    CHECK(isUnloaded(engine, "area_b"));
    CHECK(open(engine, fixture("area_a.json")));
  });
  // Between the distances (20 away): it stays loaded, however long
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 0.0f); });
  steps.step(30, [&engine] {
    CHECK(isLoaded(engine, "area_a"));
    CHECK(engine.findEntity("A Floor") != -1);
  });
  // And back inside the load distance changes nothing (no second load)
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 10.0f); });
  steps.step(10, [&engine, focus] {
    CHECK(isLoaded(engine, "area_a"));
    moveTo(engine, *focus, -10.0f); // 30 away: past the unload distance
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload", 120);
  steps.step(2, [&engine] {
    CHECK_EQ(engine.findEntity("A Floor"), -1);
    CHECK_EQ(engine.findEntity("A Light"), -1);
    CHECK(!open(engine, fixture("area_a.json")));
    CHECK_EQ(engine.loadedScenes().size(), size_t(1)); // the hub
  });
}

TEST_CASE(streaming_starts_the_nearest_first_one_per_frame_and_never_shows_half_an_area) {
  auto focus = std::make_shared<Entity>(-1);
  auto order = std::make_shared<std::vector<std::string>>();
  auto seen = std::make_shared<std::vector<std::string>>(); // areas that left Unloaded, in the frame they did
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    moveTo(engine, *focus, 26.0f); // inside B's box, 6 from A's, 8 from C's
    CHECK(engine.startStreaming(fixture("world_close.json"), *focus));
    engine.onAreaLoaded([](const std::string &) {});
  });
  steps.until(
      [&engine, order, seen] {
        int started = 0;
        for (const StreamingArea &area : engine.streamingAreas())
          if (area.state != StreamingState::Unloaded &&
              std::find(seen->begin(), seen->end(), area.scene) == seen->end()) {
            seen->push_back(area.scene);
            order->push_back(area.scene.substr(area.scene.rfind('/') + 1));
            ++started;
          }
        CHECK(started <= 1); // one start per frame
        CHECK(!engine.isLoadingScene()); // streaming is in the background: no loading screen for it
        // Each area's entities are all there, or none (A: 4 entities named "A ...")
        for (const char *letter : {"A", "B", "C"}) {
          int present = 0;
          for (const char *part : {" Floor", " Wall", " Pillar", " Light"})
            present += engine.findEntity(std::string(letter) + part) != -1;
          CHECK(present == 0 || present == 4);
        }
        return isLoaded(engine, "close_a") && isLoaded(engine, "close_b") && isLoaded(engine, "close_c");
      },
      "all three areas to load", 200);
  steps.step(0, [order] {
    CHECK_EQ(order->size(), size_t(3));
    if (order->size() == 3) {
      CHECK_EQ((*order)[0], "close_b.json"); // the nearest
      CHECK_EQ((*order)[1], "close_a.json");
      CHECK_EQ((*order)[2], "close_c.json");
    }
  });
}

TEST_CASE(streaming_always_scenes_load_at_the_start_and_are_never_streamed_out) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world_always.json"), *focus));
    CHECK_EQ(engine.streamingAreas().size(), size_t(1)); // the always scene is not an area
  });
  steps.until([&engine] { return engine.findEntity("Always Floor") != -1; }, "the always scene", 120);
  steps.step(30, [&engine] {
    CHECK(isUnloaded(engine, "area_a")); // 500 units from the always scene is nothing to it
    CHECK(engine.findEntity("Always Floor") != -1);
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
  });
  // Stopping and unloading the areas leaves the always scene
  steps.step(0, [&engine, focus] {
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine] { engine.stopStreaming(true); });
  steps.step(5, [&engine] {
    CHECK(!engine.isStreaming());
    CHECK_EQ(engine.findEntity("A Floor"), -1);
    CHECK(engine.findEntity("Always Floor") != -1);
    CHECK(engine.streamingAreas().empty());
  });
}

TEST_CASE(streaming_does_not_unload_the_active_scene_or_the_focus_scene) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  // The active scene stays however far
  steps.step(0, [&engine, focus] {
    CHECK(engine.setActiveScene(fixture("area_a.json")));
    moveTo(engine, *focus, -30.0f);
  });
  steps.step(30, [&engine, focus] {
    CHECK(isLoaded(engine, "area_a"));
    CHECK(engine.setActiveScene(fixture("hub.json"))); // no longer: it goes
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload once not active", 120);
  // The scene the focus is in stays too: an entity of the area is the focus, and it is far from the area's box
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 10.0f); });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A again", 120);
  steps.step(0, [&engine] {
    const Entity pillar = engine.findEntity("A Pillar");
    CHECK(pillar != -1);
    engine.setStreamingFocus(pillar);
    engine.get<Transform>(pillar).position = glm::vec3(-200.0f, 0.0f, 0.0f);
  });
  steps.step(30, [&engine, focus] {
    CHECK(isLoaded(engine, "area_a")); // the focus lives in it
    CHECK(engine.findEntity("A Pillar") != -1);
    moveTo(engine, *focus, -30.0f);
    engine.setStreamingFocus(*focus); // an entity of the hub, far from A
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload once the focus left it", 120);
}

TEST_CASE(streaming_keeps_a_scene_with_unsaved_changes_while_the_editor_is_open) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine] {
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  });
  steps.step(3, [&engine, focus] {
    // An edit the editor makes: the scene has a `*`
    engine.beginCheckpoint();
    engine.get<Transform>(engine.findEntity("A Wall")).position.y += 1.0f;
    engine.endCheckpoint();
    CHECK(engine.isSceneDirty(fixture("area_a.json")));
    moveTo(engine, *focus, -30.0f);
  });
  steps.step(30, [&engine] {
    CHECK(isLoaded(engine, "area_a")); // not thrown away
    CHECK(engine.canUndo());
    engine.undo();
  });
  steps.step(3, [&engine, focus] {
    CHECK(!engine.isSceneDirty(fixture("area_a.json")));
    moveTo(engine, *focus, -30.0f); // the undo put the focus back where it was, too
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload once saved or undone", 120);
}

// While the editor has the game frozen the app does not update, so no test step runs: timer threads move the focus and
// then resume, as the editor's button would (see FrozenProbe in audioTests.cpp)
struct FreezeProbe {
  Engine *game;
  Entity focus;
};

Uint32 SDLCALL moveFocusAndResume(void *data, SDL_TimerID, Uint32) {
  auto *probe = static_cast<FreezeProbe *>(data);
  if (!probe->game->isFrozen())
    return 10; // the pause takes effect at the next frame
  moveTo(*probe->game, probe->focus, 10.0f); // in range of A, with the game frozen
  SDL_AddTimer(300, [](void *game, SDL_TimerID, Uint32) -> Uint32 {
    static_cast<Engine *>(game)->resume();
    return 0;
  }, probe->game);
  return 0;
}

TEST_CASE(streaming_does_nothing_while_the_game_is_frozen_in_the_editor) {
  auto focus = std::make_shared<Entity>(-1);
  auto probe = std::make_shared<FreezeProbe>();
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus, probe] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    probe->game = &engine;
    probe->focus = *focus;
    engine.pause();
    SDL_AddTimer(10, moveFocusAndResume, probe.get());
  });
  // The first step after the freeze is in the first frame that runs again, before streaming looks at distances: the
  // focus has been in range of A for some 20 frozen frames
  steps.step(1, [&engine] {
    CHECK(!engine.isFrozen());
    CHECK(isUnloaded(engine, "area_a"));
    CHECK_EQ(engine.findEntity("A Floor"), -1);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A once unfrozen", 120);
}

TEST_CASE(streaming_callbacks_fire_once_per_load_and_unload) {
  auto focus = std::make_shared<Entity>(-1);
  auto loaded = std::make_shared<std::vector<std::string>>();
  auto unloaded = std::make_shared<std::vector<std::string>>();
  engine.onAreaLoaded([loaded, &engine](const std::string &scene) {
    // The entities are there when it is called
    CHECK(engine.findEntity("A Floor") != -1);
    loaded->push_back(scene);
  });
  engine.onAreaUnloaded([unloaded, &engine](const std::string &scene) {
    CHECK_EQ(engine.findEntity("A Floor"), -1); // and gone when this is
    unloaded->push_back(scene);
  });
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(10, [&engine, focus, loaded, unloaded] {
    CHECK_EQ(loaded->size(), size_t(1));
    CHECK_EQ(unloaded->size(), size_t(0));
    CHECK_EQ((*loaded)[0], fixture("area_a.json")); // as the world file spells it
    moveTo(engine, *focus, -30.0f);
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload", 120);
  steps.step(10, [&engine, focus, loaded, unloaded] {
    CHECK_EQ(loaded->size(), size_t(1));
    CHECK_EQ(unloaded->size(), size_t(1));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A again", 120);
  steps.step(10, [loaded, unloaded] {
    CHECK_EQ(loaded->size(), size_t(2));
    CHECK_EQ(unloaded->size(), size_t(1));
  });
}

TEST_CASE(streaming_removes_the_physics_bodies_of_an_unloaded_area) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    CHECK(!engine.physics().raycast(glm::vec3(25, 5, 0), glm::vec3(0, -1, 0), 20.0f));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(3, [&engine, focus] {
    const auto hit = engine.physics().raycast(glm::vec3(25, 5, 0), glm::vec3(0, -1, 0), 20.0f);
    CHECK(hit.has_value());
    if (hit)
      CHECK_NEAR(hit->point.y, 0.0f, 0.05f); // the floor's top
    moveTo(engine, *focus, -30.0f);
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload", 120);
  steps.step(3, [&engine] { CHECK(!engine.physics().raycast(glm::vec3(25, 5, 0), glm::vec3(0, -1, 0), 20.0f)); });
}

TEST_CASE(streaming_updates_the_navigation_map_under_a_loaded_or_unloaded_area) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.navigation().build(glm::vec3(-10, -2, -10), glm::vec3(50, 5, 10)));
    CHECK(engine.navigation().isWalkable(glm::vec3(0, 0.05f, 0)));
    CHECK(!engine.navigation().isWalkable(glm::vec3(25, 0.05f, 0)));
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a") && engine.navigation().pendingTiles() == 0; },
              "area A and its tiles", 120);
  steps.step(2, [&engine, focus] {
    CHECK(engine.navigation().isWalkable(glm::vec3(25, 0.05f, 0))); // the area's floor is in the map
    CHECK(engine.navigation().isWalkable(glm::vec3(0, 0.05f, 0)));
    moveTo(engine, *focus, -30.0f);
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a") && engine.navigation().pendingTiles() == 0; },
              "area A to unload and its tiles to follow", 120);
  steps.step(2, [&engine] {
    CHECK(!engine.navigation().isWalkable(glm::vec3(25, 0.05f, 0))); // and out of it again
    CHECK(engine.navigation().isWalkable(glm::vec3(0, 0.05f, 0)));
  });
}

TEST_CASE(streaming_survives_play_and_stop) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine] { engine.loadSceneAdditive(fixture("area_a.json")); }); // open in the editor before Play
  steps.until([&engine] { return !engine.isLoadingScene(); }, "area A", 120);
  steps.step(0, [&engine] { engine.play(); });
  steps.step(2, [&engine, focus] {
    CHECK(engine.isTesting());
    // The game starts streaming and walks to B: A (open at Play) goes, B comes
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 60.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_b") && isUnloaded(engine, "area_a"); }, "B in and A out", 200);
  steps.step(0, [&engine] {
    CHECK_EQ(engine.findEntity("A Floor"), -1);
    CHECK(engine.findEntity("B Floor") != -1);
    engine.stop();
  });
  steps.step(4, [&engine] {
    // As at Play: A is back, B is gone, and nothing is streaming any more (the game starts it again itself)
    CHECK(!engine.isTesting());
    CHECK(!engine.isStreaming());
    CHECK(engine.findEntity("A Floor") != -1);
    CHECK_EQ(engine.findEntity("B Floor"), -1);
    CHECK(open(engine, fixture("area_a.json")));
    CHECK(!open(engine, fixture("area_b.json")));
    CHECK(!engine.isSceneDirty()); // coming back is not an edit
    CHECK(!engine.isLoadingScene());
  });
}

TEST_CASE(streaming_refuses_a_world_file_that_is_not_valid_and_says_why) {
  const std::string folder = testing::tempDir("streaming_worlds");
  const std::string area = fixture("area_a.json");
  const std::string good = "{\"scene\": \"" + area + "\", \"bounds\": {\"min\": [20,-1,-5], \"max\": [30,3,5]}";
  struct Case {
    const char *name;
    std::string text;
    const char *reason;
  };
  const std::vector<Case> cases = {
      {"json.json", "{ not json", "not valid JSON"},
      {"noareas.json", "{\"loadDistance\": 5, \"unloadDistance\": 9}", "no \"areas\" list"},
      {"unload.json", "{\"loadDistance\": 30, \"unloadDistance\": 20, \"areas\": [" + good + "}]}",
       "must be greater than loadDistance"},
      {"equal.json", "{\"loadDistance\": 30, \"unloadDistance\": 30, \"areas\": [" + good + "}]}",
       "must be greater than loadDistance"},
      {"nodistance.json", "{\"areas\": [" + good + "}]}", "no \"loadDistance\""},
      {"nobounds.json", "{\"loadDistance\": 5, \"unloadDistance\": 9, \"areas\": [{\"scene\": \"" + area + "\"}]}",
       "\"bounds\" needs"},
      {"inverted.json",
       "{\"loadDistance\": 5, \"unloadDistance\": 9, \"areas\": [{\"scene\": \"" + area +
           "\", \"bounds\": {\"min\": [30,0,0], \"max\": [20,1,1]}}]}",
       "min is above max"},
      {"missing.json",
       "{\"loadDistance\": 5, \"unloadDistance\": 9, \"areas\": [{\"scene\": \"" + kDir +
           "nowhere.json\", \"bounds\": {\"min\": [0,0,0], \"max\": [1,1,1]}}]}",
       "does not exist"},
      {"twice.json", "{\"loadDistance\": 5, \"unloadDistance\": 9, \"areas\": [" + good + "}," + good + "}]}",
       "listed twice"},
      {"negative.json", "{\"loadDistance\": -5, \"unloadDistance\": 9, \"areas\": [" + good + "}]}", "0 or more"},
  };
  steps.step(0, [&engine, folder, cases] {
    for (const Case &c : cases) {
      const std::string path = writeWorld(folder, c.name, c.text);
      CHECK(!engine.startStreaming(path));
      CHECK(!engine.isStreaming());
      CHECK(engine.streamingError().find(c.reason) != std::string::npos);
      if (engine.streamingError().find(c.reason) == std::string::npos)
        testing::fail(__FILE__, __LINE__, std::string(c.name) + ": the error is \"" + engine.streamingError() + "\"");
    }
    CHECK(!engine.startStreaming(folder + "/not_there.json"));
    CHECK(engine.streamingError().find("could not open") != std::string::npos);
    // A good one clears the error; a bad one after it leaves the world that is streaming alone
    CHECK(engine.startStreaming(fixture("world.json")));
    CHECK_EQ(engine.streamingError(), "");
    CHECK(!engine.startStreaming(folder + "/unload.json"));
    CHECK(engine.isStreaming());
    CHECK_EQ(engine.streamingAreas().size(), size_t(3));
  });
}

TEST_CASE(streaming_stop_keeps_what_is_loaded_or_unloads_the_areas) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine, focus] {
    engine.stopStreaming();
    CHECK(!engine.isStreaming());
    CHECK(engine.streamingAreas().empty());
    moveTo(engine, *focus, 500.0f);
  });
  steps.step(30, [&engine, focus] {
    CHECK(engine.findEntity("A Floor") != -1); // stays open as a plain additive scene
    moveTo(engine, *focus, 10.0f);
    // Starting again takes the open scene as loaded, and the other near areas load as usual
    CHECK(engine.startStreaming(fixture("world.json"), *focus));
    engine.stopStreaming(true);
  });
  steps.step(5, [&engine] {
    CHECK_EQ(engine.findEntity("A Floor"), -1); // stop(true) unloaded the area
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
  });
}

TEST_CASE(streaming_scene_bounds_are_the_box_of_the_scenes_models) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine] {
    CHECK(!engine.sceneBounds(fixture("area_a.json"))); // not open
    CHECK(!engine.sceneBounds("../tests/fixtures/streaming/nowhere.json"));
    engine.loadSceneAdditive(fixture("area_a.json"));
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "area A", 120);
  steps.step(0, [&engine] {
    const auto bounds = engine.sceneBounds(fixture("area_a.json"));
    CHECK(bounds.has_value());
    if (bounds) {
      CHECK_NEAR(bounds->first, glm::vec3(20, -1, -5), 0.01f);
      CHECK_NEAR(bounds->second, glm::vec3(30, 3, 5), 0.01f);
    }
  });
}
