// The World window's model: a running world's areas and distances are read, changed in place and written back. An area
// moved next to the focus loads; a file written and read again says the same; distances that would load and unload at
// once are refused.

#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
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

// The area whose scene file name contains `name`, in the world being edited
StreamingArea &areaNamed(StreamingWorld &world, const char *name) {
  for (StreamingArea &area : world.areas)
    if (area.scene.find(name) != std::string::npos)
      return area;
  static StreamingArea none;
  testing::fail(__FILE__, __LINE__, std::string("no area ") + name);
  return none;
}
} // namespace

TEST_CASE(world_edit_an_area_moved_next_to_the_focus_loads_and_the_others_keep_their_state) {
  auto focus = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, focus]() {
    *focus = engine.create("Focus", Desc().at(0, 0, 0)).id();
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
    CHECK(!isLoaded(engine, "area_c"));
  });
  steps.step(3, [&engine]() {
    // Area C is 100 away: moved onto the focus, it is 0 away and loads
    StreamingWorld world = engine.editing().streamingWorld();
    CHECK_EQ(world.areas.size(), size_t(3));
    StreamingArea &area = areaNamed(world, "area_c");
    area.min = glm::vec3(-5.0f, -1.0f, -5.0f);
    area.max = glm::vec3(5.0f, 3.0f, 5.0f);
    std::string error;
    CHECK(engine.editing().setStreamingWorld(world, &error));
    CHECK(error.empty());
    CHECK_NEAR(engine.streaming().areas()[2].min.x, -5.0f, 1e-5f);
  });
  steps.until([&engine]() { return isLoaded(engine, "area_c"); }, "the moved area C to load", 120);
  steps.step(0, [&engine]() {
    // Edit something else: area C, loaded, stays loaded at once (no reload)
    StreamingWorld world = engine.editing().streamingWorld();
    areaNamed(world, "area_b").min = glm::vec3(60.0f, -1.0f, -5.0f);
    CHECK(engine.editing().setStreamingWorld(world));
    CHECK(isLoaded(engine, "area_c"));
  });
}

TEST_CASE(world_edit_save_writes_a_file_that_reads_back_the_same) {
  auto focus = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, focus]() {
    *focus = engine.create("Focus", Desc().at(0, 0, 0)).id();
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
  });
  steps.step(0, [&engine]() {
    StreamingWorld world = engine.editing().streamingWorld();
    world.loadDistance = 18.0f;
    StreamingArea &b = areaNamed(world, "area_b");
    b.ownDistances = true;
    b.loadDistance = 40.0f;
    b.unloadDistance = 50.0f;
    CHECK(engine.editing().setStreamingWorld(world));
    const std::string dir = testing::tempDir("world_edit_save");
    const std::string path = dir + "/saved_world.json";
    std::string error;
    CHECK(writeWorldFile(path, engine.editing().streamingWorld(), error));
    StreamingWorld reread;
    CHECK(readWorldFile(path, reread, error));
    CHECK_NEAR(reread.loadDistance, 18.0f, 1e-5f);
    CHECK_NEAR(reread.unloadDistance, 25.0f, 1e-5f);
    CHECK_EQ(reread.areas.size(), size_t(3));
    CHECK(!reread.areas[0].ownDistances); // the others inherit the top-level distances: not written
    CHECK(reread.areas[1].ownDistances);
    CHECK_NEAR(reread.areas[1].loadDistance, 40.0f, 1e-5f);
    CHECK_NEAR(reread.areas[1].unloadDistance, 50.0f, 1e-5f);
    CHECK_NEAR(reread.areas[2].min.x, 100.0f, 1e-5f);
    CHECK_NEAR(reread.areas[2].max.z, 5.0f, 1e-5f);
    CHECK(reread.areas[0].scene == engine.editing().streamingWorld().areas[0].scene);
  });
}

TEST_CASE(world_edit_refuses_distances_that_load_and_unload_at_once) {
  auto focus = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, focus]() {
    *focus = engine.create("Focus", Desc().at(0, 0, 0)).id();
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
  });
  steps.step(0, [&engine]() {
    StreamingWorld world = engine.editing().streamingWorld();
    StreamingArea &a = areaNamed(world, "area_a");
    a.ownDistances = true;
    a.loadDistance = 30.0f;
    a.unloadDistance = 20.0f;
    std::string error;
    CHECK(!engine.editing().setStreamingWorld(world, &error));
    CHECK(error.find("must be greater than") != std::string::npos);
    // Nothing changed: the running world still has the file's distances
    CHECK_NEAR(engine.streaming().areas()[0].loadDistance, 15.0f, 1e-5f);
    CHECK_NEAR(engine.streaming().areas()[0].unloadDistance, 25.0f, 1e-5f);
    // Top-level distances that cannot work either, and the file is not written
    StreamingWorld top = engine.editing().streamingWorld();
    top.loadDistance = 40.0f;
    CHECK(!engine.editing().setStreamingWorld(top, &error));
    const std::string path = testing::tempDir("world_edit_refused") + "/refused.json";
    CHECK(!writeWorldFile(path, top, error));
    CHECK(!std::filesystem::exists(path));
  });
}

namespace {
bool sceneOpen(Engine &engine, const char *name) {
  for (const std::string &scene : engine.loadedScenes())
    if (scene.find(name) != std::string::npos)
      return true;
  return false;
}
} // namespace

// An area taken out of the world while its scene is open is unloaded with it (not left open and no longer streamed)
TEST_CASE(world_edit_a_removed_loaded_area_is_unloaded) {
  auto focus = std::make_shared<Entity>(-1);
  // A hub to be the active scene (the active one is never unloaded)
  engine.loadScene(fixture("hub.json"));
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the hub to load", 300);
  steps.step(0, [&engine, focus]() {
    *focus = engine.create("Focus", Desc().at(0, 0, 0)).id();
    CHECK(engine.streaming().start(fixture("world.json"), *focus));
  });
  steps.step(0, [&engine]() {
    StreamingWorld world = engine.editing().streamingWorld();
    StreamingArea &area = areaNamed(world, "area_c");
    area.min = glm::vec3(-5.0f, -1.0f, -5.0f);
    area.max = glm::vec3(5.0f, 3.0f, 5.0f);
    CHECK(engine.editing().setStreamingWorld(world));
  });
  steps.until([&engine]() { return isLoaded(engine, "area_c"); }, "the moved area C to load", 120);
  steps.step(0, [&engine]() {
    CHECK(sceneOpen(engine, "area_c"));
    StreamingWorld world = engine.editing().streamingWorld();
    world.areas.erase(
        std::remove_if(world.areas.begin(), world.areas.end(),
                       [](const StreamingArea &area) { return area.scene.find("area_c") != std::string::npos; }),
        world.areas.end());
    CHECK(engine.editing().setStreamingWorld(world));
    CHECK_EQ(engine.streaming().areas().size(), size_t(2));
  });
  steps.until([&engine]() { return !sceneOpen(engine, "area_c"); }, "the removed area C's scene to unload", 120);
}
