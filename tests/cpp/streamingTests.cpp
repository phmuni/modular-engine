// Streaming of scenes by distance: areas load as the focus nears them and unload as it leaves (with a gap between the
// two distances), one start per frame nearest first, never half an area, never a scene that is in use.

#include "components/characterController.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <SDL3/SDL_timer.h>
#include <fstream>
#include <memory>

namespace {
const std::string kDir = "../tests/fixtures/streaming/";
std::string fixture(const char *name) { return kDir + name; }

// The state of the area whose scene file name contains `name` ("area_a")
StreamingState stateOf(Engine &engine, const char *name) {
  for (const StreamingArea &area : engine.streaming().areas())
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
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    CHECK(engine.streaming().isActive());
    CHECK_EQ(engine.streaming().areas().size(), size_t(3));
    CHECK(isUnloaded(engine, "area_a")); // 20 away, load distance 15
    CHECK_NEAR(engine.streaming().areas()[0].distance, 20.0f, 0.01f);
    CHECK_NEAR(engine.streaming().areas()[0].loadDistance, 15.0f, 0.001f);
    CHECK_NEAR(engine.streaming().areas()[0].unloadDistance, 25.0f, 0.001f);
  });
  steps.step(20, [&engine, focus] {
    CHECK(isUnloaded(engine, "area_a")); // nothing near: nothing loads
    CHECK_EQ(engine.find("A Floor").id(), -1);
    moveTo(engine, *focus, 10.0f); // 10 from the box
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A to load", 120);
  steps.step(0, [&engine] {
    CHECK(engine.find("A Floor").id() != -1);
    CHECK(isUnloaded(engine, "area_b"));
    CHECK(open(engine, fixture("area_a.json")));
  });
  // Between the distances (20 away): it stays loaded, however long
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 0.0f); });
  steps.step(30, [&engine] {
    CHECK(isLoaded(engine, "area_a"));
    CHECK(engine.find("A Floor").id() != -1);
  });
  // And back inside the load distance changes nothing (no second load)
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 10.0f); });
  steps.step(10, [&engine, focus] {
    CHECK(isLoaded(engine, "area_a"));
    moveTo(engine, *focus, -10.0f); // 30 away: past the unload distance
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload", 120);
  steps.step(2, [&engine] {
    CHECK_EQ(engine.find("A Floor").id(), -1);
    CHECK_EQ(engine.find("A Light").id(), -1);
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
    CHECK(engine.streaming().start(fixture("world_close.json"), *focus));
    engine.streaming().onAreaLoaded([](const std::string &) {});
  });
  steps.until(
      [&engine, order, seen] {
        int started = 0;
        for (const StreamingArea &area : engine.streaming().areas())
          if (area.state != StreamingState::Unloaded &&
              std::find(seen->begin(), seen->end(), area.scene) == seen->end()) {
            seen->push_back(area.scene);
            order->push_back(area.scene.substr(area.scene.rfind('/') + 1));
            ++started;
          }
        CHECK(started <= 1);             // one start per frame
        CHECK(!engine.isLoadingScene()); // streaming is in the background: no loading screen for it
        // Each area's entities are all there, or none (A: 4 entities named "A ...")
        for (const char *letter : {"A", "B", "C"}) {
          int present = 0;
          for (const char *part : {" Floor", " Wall", " Pillar", " Light"})
            present += engine.find(std::string(letter) + part).id() != -1;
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
    CHECK(engine.streaming().start(fixture("world_always.json"), *focus));
    CHECK_EQ(engine.streaming().areas().size(), size_t(2)); // 1 always area + 1 distance area
  });
  steps.until([&engine] { return engine.find("Always Floor").id() != -1; }, "the always scene", 120);
  steps.step(30, [&engine] {
    CHECK(isUnloaded(engine, "area_a")); // 500 units from the always scene is nothing to it
    CHECK(engine.find("Always Floor").id() != -1);
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
  });
  // Stopping and unloading the areas leaves the always scene
  steps.step(0, [&engine, focus] { moveTo(engine, *focus, 10.0f); });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine] { engine.streaming().stop(true); });
  steps.step(5, [&engine] {
    CHECK(!engine.streaming().isActive());
    CHECK_EQ(engine.find("A Floor").id(), -1);
    CHECK(engine.find("Always Floor").id() != -1);
    CHECK(engine.streaming().areas().empty());
  });
}

TEST_CASE(streaming_does_not_unload_the_active_scene_or_the_focus_scene) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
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
    const Entity pillar = engine.find("A Pillar").id();
    CHECK(pillar != -1);
    engine.streaming().setFocus(pillar);
    engine.get<Transform>(pillar).position = glm::vec3(-200.0f, 0.0f, 0.0f);
  });
  steps.step(30, [&engine, focus] {
    CHECK(isLoaded(engine, "area_a")); // the focus lives in it
    CHECK(engine.find("A Pillar").id() != -1);
    moveTo(engine, *focus, -30.0f);
    engine.streaming().setFocus(*focus); // an entity of the hub, far from A
  });
  steps.until([&engine] { return isUnloaded(engine, "area_a"); }, "area A to unload once the focus left it", 120);
}

TEST_CASE(streaming_keeps_a_scene_with_unsaved_changes_while_the_editor_is_open) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine] { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true); });
  steps.step(3, [&engine, focus] {
    // An edit the editor makes: the scene has a `*`
    engine.editing().beginCheckpoint();
    engine.get<Transform>(engine.find("A Wall").id()).position.y += 1.0f;
    engine.editing().endCheckpoint();
    CHECK(engine.editing().isSceneDirty(fixture("area_a.json")));
    moveTo(engine, *focus, -30.0f);
  });
  steps.step(30, [&engine] {
    CHECK(isLoaded(engine, "area_a")); // not thrown away
    CHECK(engine.editing().canUndo());
    engine.editing().undo();
  });
  steps.step(3, [&engine, focus] {
    CHECK(!engine.editing().isSceneDirty(fixture("area_a.json")));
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
  if (!probe->game->editing().isFrozen())
    return 10;                               // the pause takes effect at the next frame
  moveTo(*probe->game, probe->focus, 10.0f); // in range of A, with the game frozen
  SDL_AddTimer(
      300,
      [](void *game, SDL_TimerID, Uint32) -> Uint32 {
        static_cast<Engine *>(game)->editing().resume();
        return 0;
      },
      probe->game);
  return 0;
}

TEST_CASE(streaming_does_nothing_while_the_game_is_frozen_in_the_editor) {
  auto focus = std::make_shared<Entity>(-1);
  auto probe = std::make_shared<FreezeProbe>();
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus, probe] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    probe->game = &engine;
    probe->focus = *focus;
    engine.editing().pause();
    SDL_AddTimer(10, moveFocusAndResume, probe.get());
  });
  // The first step after the freeze is in the first frame that runs again, before streaming looks at distances: the
  // focus has been in range of A for some 20 frozen frames
  steps.step(1, [&engine] {
    CHECK(!engine.editing().isFrozen());
    CHECK(isUnloaded(engine, "area_a"));
    CHECK_EQ(engine.find("A Floor").id(), -1);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A once unfrozen", 120);
}

TEST_CASE(streaming_callbacks_fire_once_per_load_and_unload) {
  auto focus = std::make_shared<Entity>(-1);
  auto loaded = std::make_shared<std::vector<std::string>>();
  auto unloaded = std::make_shared<std::vector<std::string>>();
  engine.streaming().onAreaLoaded([loaded, &engine](const std::string &scene) {
    // The entities are there when it is called
    CHECK(engine.find("A Floor").id() != -1);
    loaded->push_back(scene);
  });
  engine.streaming().onAreaUnloaded([unloaded, &engine](const std::string &scene) {
    CHECK_EQ(engine.find("A Floor").id(), -1); // and gone when this is
    unloaded->push_back(scene);
  });
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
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

// The game may stop streaming (or start another world) from inside onAreaLoaded: the areas are replaced after the
// system is done with them, and every listener is still told
TEST_CASE(streaming_may_be_stopped_from_inside_an_area_callback) {
  auto focus = std::make_shared<Entity>(-1);
  auto told = std::make_shared<int>(0);
  engine.streaming().onAreaLoaded([&engine](const std::string &) { engine.streaming().stop(); });
  engine.streaming().onAreaLoaded([told](const std::string &) { ++*told; });
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return !engine.streaming().isActive(); }, "streaming to stop from the callback", 120);
  steps.step(5, [&engine, told] {
    CHECK_EQ(*told, 1);
    CHECK(engine.find("A Floor").id() != -1); // the area stays, an ordinary scene now
  });
}

TEST_CASE(streaming_removes_the_physics_bodies_of_an_unloaded_area) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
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
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until(
      [&engine] {
        return isLoaded(engine, "area_a") &&
               engine.getSystemManager().getSystem<NavigationSystem>().pendingTiles() == 0;
      },
      "area A and its tiles", 120);
  steps.step(2, [&engine, focus] {
    CHECK(engine.navigation().isWalkable(glm::vec3(25, 0.05f, 0))); // the area's floor is in the map
    CHECK(engine.navigation().isWalkable(glm::vec3(0, 0.05f, 0)));
    moveTo(engine, *focus, -30.0f);
  });
  steps.until(
      [&engine] {
        return isUnloaded(engine, "area_a") &&
               engine.getSystemManager().getSystem<NavigationSystem>().pendingTiles() == 0;
      },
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
  steps.step(0, [&engine] { engine.editing().play(); });
  steps.step(2, [&engine, focus] {
    CHECK(engine.editing().isTesting());
    // The game starts streaming and walks to B: A (open at Play) goes, B comes
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    moveTo(engine, *focus, 60.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_b") && isUnloaded(engine, "area_a"); }, "B in and A out", 200);
  steps.step(0, [&engine] {
    CHECK_EQ(engine.find("A Floor").id(), -1);
    CHECK(engine.find("B Floor").id() != -1);
    engine.editing().stop();
  });
  steps.step(4, [&engine] {
    // As at Play: A is back, B is gone, and nothing is streaming any more (the game starts it again itself)
    CHECK(!engine.editing().isTesting());
    CHECK(!engine.streaming().isActive());
    CHECK(engine.find("A Floor").id() != -1);
    CHECK_EQ(engine.find("B Floor").id(), -1);
    CHECK(open(engine, fixture("area_a.json")));
    CHECK(!open(engine, fixture("area_b.json")));
    CHECK(!engine.editing().isSceneDirty()); // coming back is not an edit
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
      CHECK(!engine.streaming().start(path));
      CHECK(!engine.streaming().isActive());
      CHECK(engine.streaming().error().find(c.reason) != std::string::npos);
      if (engine.streaming().error().find(c.reason) == std::string::npos)
        testing::fail(__FILE__, __LINE__,
                      std::string(c.name) + ": the error is \"" + engine.streaming().error() + "\"");
    }
    CHECK(!engine.streaming().start(folder + "/not_there.json"));
    CHECK(engine.streaming().error().find("could not open") != std::string::npos);
    // A good one clears the error; a bad one after it leaves the world that is streaming alone
    CHECK(engine.streaming().start(fixture("world.json")));
    CHECK_EQ(engine.streaming().error(), "");
    CHECK(!engine.streaming().start(folder + "/unload.json"));
    CHECK(engine.streaming().isActive());
    CHECK_EQ(engine.streaming().areas().size(), size_t(3));
  });
}

TEST_CASE(streaming_stop_keeps_what_is_loaded_or_unloads_the_areas) {
  auto focus = std::make_shared<Entity>(-1);
  openHub(engine, steps, focus);
  steps.step(0, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    moveTo(engine, *focus, 10.0f);
  });
  steps.until([&engine] { return isLoaded(engine, "area_a"); }, "area A", 120);
  steps.step(0, [&engine, focus] {
    engine.streaming().stop();
    CHECK(!engine.streaming().isActive());
    CHECK(engine.streaming().areas().empty());
    moveTo(engine, *focus, 500.0f);
  });
  steps.step(30, [&engine, focus] {
    CHECK(engine.find("A Floor").id() != -1); // stays open as a plain additive scene
    moveTo(engine, *focus, 10.0f);
    // Starting again takes the open scene as loaded, and the other near areas load as usual
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    engine.streaming().stop(true);
  });
  steps.step(5, [&engine] {
    CHECK_EQ(engine.find("A Floor").id(), -1); // stop(true) unloaded the area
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

namespace {
// A scene file with an active camera at x = -50 and an entity named Walker at x = 10 (no world unless `worldKeys`
// says so: the scene-level keys, written as they are)
std::string walkerScene(const std::string &worldKeys) {
  return "{\"format\": \"keep-scene\", \"version\": 2, " + worldKeys +
         "\"entities\": [{\"name\": \"Camera\", \"components\": {\"Transform\": {\"position\": [-50, 0, 0]}, "
         "\"Camera\": {\"active\": true, \"position\": [-50, 0, 0]}}}, "
         "{\"name\": \"Walker\", \"components\": {\"Transform\": {\"position\": [10, 0, 0]}}}]}";
}

std::string worldKeys(const std::string &world, const std::string &focus) {
  return "\"world\": \"" + world + "\", \"worldFocus\": \"" + focus + "\", ";
}
} // namespace

// The scene's own world starts with its focus when the scene becomes the active one: Walker is 10 from the box at x =
// 20
TEST_CASE(scene_world_starts_when_its_scene_becomes_active_with_the_focus_entity) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string scene = writeWorld(folder, "walker.json", walkerScene(worldKeys(fixture("world.json"), "Walker")));
  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine, scene] {
    CHECK(engine.streaming().isActive());
    CHECK_EQ(engine.editing().streamingWorldPath(), fixture("world.json"));
    CHECK_NEAR(engine.streaming().areas()[0].distance, 10.0f, 0.01f);
    CHECK_EQ(engine.editing().sceneWorld(scene).focus, std::string("Walker"));
    CHECK_EQ(engine.editing().sceneWorld(scene).areas.size(), size_t(3));
  });
}

// A focus name no entity has falls back to the active camera (70 from the box at x = 20, from x = -50)
TEST_CASE(scene_world_with_no_entity_of_its_focus_name_measures_from_the_camera) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string scene = writeWorld(folder, "nobody.json", walkerScene(worldKeys(fixture("world.json"), "Nobody")));
  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine] {
    CHECK(engine.streaming().isActive());
    CHECK_NEAR(engine.streaming().areas()[0].distance, 70.0f, 0.01f);
  });
}

// Another scene of the same world becomes active: the world keeps streaming (a restart would forget the pin)
TEST_CASE(scene_world_is_not_restarted_when_the_active_scene_changes_to_the_same_world) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string keys = worldKeys(fixture("world.json"), "Walker");
  const std::string first = writeWorld(folder, "same_first.json", walkerScene(keys));
  const std::string second = writeWorld(folder, "same_second.json", walkerScene(keys));
  engine.loadScene(first);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the first scene to load", 300);
  steps.step(0, [&engine, second] {
    CHECK(engine.streaming().isActive());
    engine.editing().pinStreamingArea(fixture("area_a.json"), true);
    engine.loadSceneAdditive(second);
  });
  steps.until([&engine, second] { return open(engine, second); }, "the second scene to open", 300);
  steps.step(0, [&engine, second] { CHECK(engine.setActiveScene(second)); });
  steps.step(2, [&engine] {
    CHECK(engine.streaming().isActive());
    CHECK(engine.editing().isStreamingAreaPinned(fixture("area_a.json")));
  });
}

// Only the active scene owns the world: an additive scene's world does not start
TEST_CASE(scene_world_of_an_additive_scene_is_ignored) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string plain = writeWorld(folder, "plain_active.json", walkerScene(""));
  const std::string added =
      writeWorld(folder, "added_world.json", walkerScene(worldKeys(fixture("world.json"), "Walker")));
  engine.loadScene(plain);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the plain scene to load", 300);
  steps.step(0, [&engine, added] { engine.loadSceneAdditive(added); });
  steps.until([&engine, added] { return open(engine, added); }, "the additive scene to open", 300);
  steps.step(2, [&engine, added] {
    CHECK(!engine.streaming().isActive());
    CHECK(engine.editing().sceneWorld(added).world == fixture("world.json")); // kept, for when it is the active one
  });
}

// A scene without a world, made active, stops the streaming the previous active scene started
TEST_CASE(scene_without_a_world_stops_streaming_when_it_becomes_active) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string withWorld =
      writeWorld(folder, "stop_world.json", walkerScene(worldKeys(fixture("world.json"), "Walker")));
  const std::string plain = writeWorld(folder, "stop_plain.json", walkerScene(""));
  engine.loadScene(withWorld);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene with a world to load", 300);
  steps.step(0, [&engine, plain] {
    CHECK(engine.streaming().isActive());
    engine.loadSceneAdditive(plain);
  });
  steps.until([&engine, plain] { return open(engine, plain); }, "the plain scene to open", 300);
  steps.step(0, [&engine, plain] { CHECK(engine.setActiveScene(plain)); });
  steps.step(2, [&engine] { CHECK(!engine.streaming().isActive()); });
}

// A world a script (or the editor) started is not the scene's: switching to a scene without a world keeps it
TEST_CASE(a_world_started_by_script_survives_a_switch_to_a_scene_without_one) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string first = writeWorld(folder, "script_first.json", walkerScene(""));
  const std::string second = writeWorld(folder, "script_second.json", walkerScene(""));
  engine.loadScene(first);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the first scene to load", 300);
  steps.step(0, [&engine, second] {
    CHECK(engine.streaming().start(fixture("world.json")));
    engine.loadSceneAdditive(second);
  });
  steps.until([&engine, second] { return open(engine, second); }, "the second scene to open", 300);
  steps.step(0, [&engine, second] { CHECK(engine.setActiveScene(second)); });
  steps.step(2, [&engine] { CHECK(engine.streaming().isActive()); });
}

// A scene whose world cannot start (a typo in its name) does not leave the previous scene's world streaming under it
TEST_CASE(a_scene_whose_world_cannot_start_ends_the_previous_scenes_world) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string good =
      writeWorld(folder, "typo_good.json", walkerScene(worldKeys(fixture("world.json"), "Walker")));
  const std::string typo =
      writeWorld(folder, "typo_bad.json", walkerScene(worldKeys("worlds/no_such_world.json", "Walker")));
  engine.loadScene(good);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene with a world to load", 300);
  steps.step(0, [&engine, typo] {
    CHECK(engine.streaming().isActive());
    engine.loadScene(typo);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene with a missing world to load", 300);
  steps.step(1, [&engine] { CHECK(!engine.streaming().isActive()); });
}

// The focus may be an entity the game spawns after the scene loads (a player from a prefab): it is picked up then
TEST_CASE(a_scene_worlds_focus_spawned_later_is_picked_up) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string scene =
      writeWorld(folder, "late_focus.json", walkerScene(worldKeys(fixture("world.json"), "Player")));
  auto player = std::make_shared<Entity>(-1);
  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine, player] {
    CHECK(engine.streaming().isActive());
    *player = engine.create("Player", Desc().at(10, 0, 0)).id();
  });
  steps.until([&engine, player] { return engine.getSystemManager().getSystem<StreamingSystem>().focus() == *player; },
              "the spawned player to become the focus", 60);
}

// The world and focus are saved in the scene file and read back; a file without them has none
TEST_CASE(scene_world_round_trips_through_save_and_load) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string plain = writeWorld(folder, "round_plain.json", walkerScene(""));
  const std::string none = writeWorld(folder, "round_none.json", walkerScene(""));
  const std::string saved = folder + "/round_saved.json";
  engine.loadScene(plain);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine, plain, saved] {
    CHECK(engine.editing().setSceneWorld(plain, SceneWorld{fixture("world.json"), "Walker"}));
    CHECK(engine.editing().saveScene(saved));
  });
  steps.step(2, [&engine, saved] { engine.loadScene(saved); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the saved scene to load", 300);
  steps.step(0, [&engine, saved, none] {
    CHECK_EQ(engine.editing().sceneWorld(saved).focus, std::string("Walker"));
    CHECK_EQ(engine.editing().sceneWorld(saved).areas.size(), size_t(3));
    CHECK(engine.streaming().isActive());
    engine.loadScene(none);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene without a world to load", 300);
  steps.step(0, [&engine, none] {
    CHECK(engine.editing().sceneWorld(none).world.empty());
    CHECK(!engine.streaming().isActive());
  });
}

// The edit the World and Focus fields make: one undo step that marks the scene dirty, starts the world, and undoing it
// stops it
TEST_CASE(scene_world_edit_is_undoable_and_starts_and_stops_the_world) {
  const std::string folder = testing::tempDir("scene_worlds");
  const std::string plain = writeWorld(folder, "undo_plain.json", walkerScene(""));
  engine.loadScene(plain);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine, plain] {
    CHECK(!engine.streaming().isActive());
    // Nobody is 70 from the box: no area loads (a streamed load would clear the undo steps)
    CHECK(engine.editing().setSceneWorld(plain, SceneWorld{fixture("world.json"), "Nobody"}));
    CHECK(engine.streaming().isActive());
    CHECK(engine.editing().isSceneDirty(plain));
    CHECK(engine.editing().canUndo());
  });
  steps.step(2, [&engine] { engine.editing().undo(); });
  steps.step(2, [&engine, plain] {
    CHECK(!engine.streaming().isActive());
    CHECK(engine.editing().sceneWorld(plain).world.empty());
    engine.editing().redo();
  });
  steps.step(2, [&engine, plain] {
    CHECK(engine.streaming().isActive());
    CHECK(engine.editing().sceneWorld(plain).focus == "Nobody");
  });
}

// --- Teleport
// ---------------------------------------------------------------------------------------------------------

namespace {
struct Teleports {
  std::vector<Entity> heard; // onTeleported, in order
};
std::shared_ptr<Teleports> listen(Engine &engine) {
  auto teleports = std::make_shared<Teleports>();
  engine.onTeleported([teleports](Entity entity) { teleports->heard.push_back(entity); });
  return teleports;
}
} // namespace

TEST_CASE(teleport_holds_the_game_until_the_areas_at_the_destination_are_loaded) {
  // Area C (100..110) is far from everything; the focus teleports into it. The game clock stands still until C is in,
  // and only C loads (B, 35 away, is out of the load distance of 15)
  auto focus = std::make_shared<Entity>(-1);
  auto teleports = listen(engine);
  auto clock = std::make_shared<float>(0.0f);
  openHub(engine, steps, focus);
  steps.step(2, [&engine, focus, clock] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    CHECK(engine.entity(*focus).teleport(glm::vec3(105, 0, 0), {glm::vec3(0, 90, 0)}));
    CHECK(engine.isTeleporting());
    CHECK_NEAR(engine.get<Transform>(*focus).position, glm::vec3(105, 0, 0), 1e-5f);
    CHECK_NEAR(engine.get<Transform>(*focus).rotation, glm::vec3(0, 90, 0), 1e-5f);
    *clock = engine.time().elapsed();
  });
  steps.step(0, [&engine, clock] {
    if (engine.isTeleporting()) // held: the clock did not move
      CHECK_NEAR(engine.time().elapsed(), *clock, 1e-6f);
  });
  steps.until([&engine] { return !engine.isTeleporting(); }, "the teleport to end", 300);
  steps.step(0, [&engine, focus, teleports] {
    CHECK(isLoaded(engine, "area_c"));
    CHECK(engine.find("C Floor").id() != -1);
    CHECK(!isLoaded(engine, "area_b"));
    CHECK(isUnloaded(engine, "area_a"));
    CHECK_EQ(teleports->heard.size(), size_t(1));
    CHECK_EQ(teleports->heard[0], *focus);
  });
  steps.step(3, [&engine, clock] { CHECK(engine.time().elapsed() > *clock); }); // running again
}

TEST_CASE(teleport_loads_the_destination_even_when_the_focus_is_the_camera) {
  // Streaming measures from the camera, which stays at the hub: the destination is held loaded anyway, and once the
  // teleport is over it streams out like any area away from the focus
  auto focus = std::make_shared<Entity>(-1);
  auto teleports = listen(engine);
  openHub(engine, steps, focus);
  steps.step(2, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), -1));
    CHECK(engine.entity(*focus).teleport(glm::vec3(65, 0, 0)));
  });
  steps.until([&engine] { return !engine.isTeleporting(); }, "the teleport to end", 300);
  steps.step(0, [&engine, teleports] {
    CHECK(isLoaded(engine, "area_b"));
    CHECK_EQ(teleports->heard.size(), size_t(1));
  });
}

TEST_CASE(teleport_without_streaming_or_without_waiting_only_moves) {
  auto focus = std::make_shared<Entity>(-1);
  auto teleports = listen(engine);
  openHub(engine, steps, focus);
  steps.step(2, [&engine, focus, teleports] {
    // No world: moved, heard at once, nothing held
    CHECK(engine.entity(*focus).teleport(glm::vec3(5, 0, 0)));
    CHECK(!engine.isTeleporting());
    CHECK_EQ(teleports->heard.size(), size_t(1));
    CHECK_NEAR(engine.get<Transform>(*focus).position, glm::vec3(5, 0, 0), 1e-5f);
    // A world, but wait = false: the same, and nothing is held at the destination
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    TeleportOptions options;
    options.waitForAreas = false;
    CHECK(engine.entity(*focus).teleport(glm::vec3(65, 0, 0), options));
    CHECK(!engine.isTeleporting());
    CHECK_EQ(teleports->heard.size(), size_t(2));
    // A gone entity: refused
    CHECK(!engine.entity(123456).teleport(glm::vec3(0.0f)));
    CHECK_EQ(teleports->heard.size(), size_t(2));
  });
}

TEST_CASE(teleport_drops_the_speed_of_a_falling_body) {
  GameEntity box = engine.create("Box", Desc("box").at(0, 20, 0).body(BodyType::Dynamic));
  steps.step(30, [box]() mutable {
    CHECK(box.velocity().y < -2.0f); // falling
    CHECK(box.teleport(glm::vec3(3, 20, 0)));
    CHECK_NEAR(box.velocity(), glm::vec3(0.0f), 1e-4f);
  });
  steps.step(1, [box]() { CHECK(box.velocity().y > -1.0f); }); // starts its fall again from rest
}

TEST_CASE(teleport_drops_the_fall_of_a_character) {
  GameEntity hero = engine.create("Hero", Desc().at(0, 30, 0).character());
  steps.step(30, [&engine, hero]() mutable {
    CHECK(engine.get<CharacterController>(hero.id()).velocity.y < -2.0f); // falling
    CHECK(hero.teleport(glm::vec3(3, 30, 0)));
  });
  steps.step(1, [&engine, hero]() {
    CHECK_NEAR(hero.position().x, 3.0f, 1e-3f);
    CHECK(engine.get<CharacterController>(hero.id()).velocity.y > -1.0f); // from rest again, not at the old speed
  });
}

TEST_CASE(teleport_replaced_while_waiting_tells_the_first_and_a_listener_may_teleport_again) {
  // The focus waits for C; another entity's teleport to B replaces it: the focus is told then, and its listener sends a
  // third entity to A (and adds a listener, while being called). That last teleport is the one that waits and ends.
  auto focus = std::make_shared<Entity>(-1);
  auto other = std::make_shared<Entity>(-1);
  auto third = std::make_shared<Entity>(-1);
  auto teleports = listen(engine);
  auto added = std::make_shared<int>(0);
  openHub(engine, steps, focus);
  steps.step(2, [&engine, focus, other, third, teleports, added] {
    *other = engine.create("Other", Desc().at(0, 0, 0)).id();
    *third = engine.create("Third", Desc().at(0, 0, 0)).id();
    Engine *game = &engine;
    engine.onTeleported([game, focus, third, added](Entity entity) {
      if (entity != *focus)
        return;
      game->onTeleported([added](Entity) { ++*added; });
      CHECK(game->entity(*third).teleport(glm::vec3(25, 0, 0)));
    });
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    CHECK(engine.entity(*focus).teleport(glm::vec3(105, 0, 0)));
    CHECK(engine.isTeleporting());
    CHECK(
        engine.entity(*other).teleport(glm::vec3(65, 0, 0))); // replaces it; the focus's listener sends the third away
    CHECK_EQ(teleports->heard.size(), size_t(2)); // the focus (replaced), then the other (replaced by the third)
    CHECK_EQ(teleports->heard[0], *focus);
    CHECK_EQ(teleports->heard[1], *other);
    CHECK(engine.isTeleporting()); // the third's
  });
  steps.until([&engine] { return !engine.isTeleporting(); }, "the teleport to end", 300);
  steps.step(0, [&engine, third, teleports, added] {
    CHECK_EQ(teleports->heard.size(), size_t(3));
    CHECK_EQ(teleports->heard[2], *third);
    CHECK_EQ(*added, 2); // added during a call, it hears the next ones (the other and the third)
    CHECK(isLoaded(engine, "area_a"));
  });
}

TEST_CASE(teleport_waiting_is_dropped_by_a_scene_switch) {
  auto focus = std::make_shared<Entity>(-1);
  auto teleports = listen(engine);
  openHub(engine, steps, focus);
  steps.step(2, [&engine, focus] {
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    CHECK(engine.entity(*focus).teleport(glm::vec3(105, 0, 0)));
    CHECK(engine.isTeleporting());
    engine.loadScene(fixture("hub.json"));
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the hub to load again", 300);
  steps.step(2, [&engine, teleports] {
    CHECK(!engine.isTeleporting());
    CHECK(teleports->heard.empty());
    CHECK(!engine.time().isPaused());
  });
}
