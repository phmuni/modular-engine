// The World workflow in the editor: a scene selected in the Scene Explorer is moved as a whole (one undo step), an area
// with autoBounds follows its scene (a manual one does not), the world file keeps the flag and the margin, and New
// world, Save As and adding an open scene as an area work. The files are written to temporary folders, never to
// assets/.

#include "components/parent.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "engine/streamingSystem.h"
#include "foundation/config.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <memory>

namespace {
const char *kAreaA = "../tests/fixtures/streaming/area_a.json";

// An entity the test makes as part of the scene (a runtime entity belongs to no scene, so no scene move reaches it)
GameEntity sceneEntity(Engine &engine, const char *name, const EntityDesc &desc) {
  engine.getEntityManager().setCreatingRuntime(false);
  GameEntity entity = engine.create(name, desc);
  engine.getEntityManager().setCreatingRuntime(true);
  return entity;
}

int sceneIdOf(Engine &engine, const char *path) {
  for (const EntityManager::Scene &scene : engine.getEntityManager().scenes())
    if (scene.key == SceneSerializer::sceneKey(path))
      return scene.id;
  return -1;
}
bool sceneOpen(Engine &engine, const char *path) { return sceneIdOf(engine, path) != -1; }

// The editor, with the UI on (as the editor shows it)
EditorUISystem &editorOf(Engine &engine) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  return engine.getSystemManager().getSystem<EditorUISystem>();
}

// A world file in a temporary folder with one area of the fixture scene; `extra` goes after its bounds
std::string writeTestWorld(const std::string &name, const std::string &extra) {
  const std::string path = testing::tempDir(name) + "/world.json";
  std::ofstream out(path);
  out << "{\"loadDistance\": 15, \"unloadDistance\": 25, \"always\": [], \"areas\": [{\"scene\": \"" << kAreaA
      << "\", \"bounds\": {\"min\": [0, 0, 0], \"max\": [1, 1, 1]}" << extra << "}]}";
  return path;
}
} // namespace

TEST_CASE(scene_selection_clears_the_entity_selection_and_back) {
  auto sceneId = std::make_shared<int>(-1);
  auto probe = std::make_shared<Entity>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, probe]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                *probe = engine.create("Probe", Desc().at(0, 0, 0)).id();
                auto &editor = editorOf(engine);
                editor.selectOnly(*probe);
                editor.selectScene(*sceneId);
                CHECK(editor.selection().empty());
                CHECK_EQ(editor.selectedScene(), *sceneId);
                editor.selectOnly(*probe);
                CHECK_EQ(editor.selectedScene(), -1);
                CHECK_EQ(editor.selection().size(), size_t(1));
              });
}

TEST_CASE(scene_move_moves_the_roots_and_one_undo_restores) {
  // The fixture's own roots: entities made by a test are runtime ones, not the scene's
  auto sceneId = std::make_shared<int>(-1);
  auto root = std::make_shared<Entity>(-1);
  auto start = std::make_shared<float>(0.0f);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, root, start]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                for (Entity entity : engine.getEntityManager().entitiesOf(*sceneId))
                  if (!engine.getComponentManager().has<Parent>(entity) && engine.tryGet<Transform>(entity)) {
                    *root = entity;
                    break;
                  }
                CHECK(*root != -1);
                if (*root == -1)
                  return;
                *start = engine.tryGet<Transform>(*root)->position.x;
                // What the scene gizmo does on a drag frame: a move of 10 on x
                editorOf(engine).moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                                                glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
                CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, *start + 10.0f, 1e-4f);
              });
  // One drag is one undo step: a second move inside a checkpoint, then undo, brings back the first move's place
  steps.step(0, [&engine, sceneId]() {
    auto &editor = editorOf(engine);
    engine.editing().beginCheckpoint();
    editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                          glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, 0.0f)));
    engine.editing().endCheckpoint();
  });
  steps.step(2, [&engine]() { engine.editing().undo(); });
  steps.step(
      2, [&engine, root, start]() { CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, *start + 10.0f, 1e-4f); });
}

TEST_CASE(world_auto_bounds_follow_the_scene_only_after_an_edit_in_the_editor) {
  auto sceneId = std::make_shared<int>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    const int parent = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(parent);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                SceneWorld world;
                world.loadDistance = 15.0f;
                world.unloadDistance = 25.0f;
                SceneArea area;
                area.scene = kAreaA;
                area.load = AreaLoadMode::Distance;
                area.hasBounds = true;
                area.min = glm::vec3(0.0f);
                area.max = glm::vec3(1.0f);
                area.autoBounds = true;
                area.margin = 3.0f;
                world.areas.push_back(area);
                const std::string parentFile = testing::tempDir("world_auto_follow") + "/parent.json";
                CHECK(engine.editing().saveScene(parentFile));
                CHECK(engine.editing().setSceneWorld(parentFile, world, /*recordUndo=*/false));
                CHECK(engine.editing().saveOpenScene(parentFile));
                auto &editor = editorOf(engine);
                // A scene loaded as it is: its stored box differs from the scene's, and nothing changes (no dirty
                // scene)
                editor.updateAutoBounds(engine);
                CHECK_NEAR(engine.editing().sceneWorld(parentFile).areas[0].min.x, 0.0f, 1e-5f);
                CHECK(!engine.editing().isSceneDirty(parentFile));
                // An edit in the editor (a scene move, as the gizmo makes it) follows into the box
                engine.editing().beginCheckpoint();
                editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                                      glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
                engine.editing().endCheckpoint();
              });
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    const std::string activePath = engine.activeScene();
    const auto bounds = engine.sceneBounds(kAreaA);
    CHECK(bounds.has_value());
    if (bounds) {
      CHECK_NEAR(engine.editing().sceneWorld(activePath).areas[0].min.x, bounds->first.x - 3.0f, 1e-4f);
      CHECK(engine.editing().sceneWorld(activePath).areas[0].min.x > 9.0f); // followed the move of 10
    }
    CHECK(engine.editing().isSceneDirty(activePath)); // Save writes the box
    engine.editing().undo();                          // the move undone: the scene is as it was loaded
  });
  steps.step(2, [&engine]() {
    auto &editor = editorOf(engine);
    CHECK(!engine.editing().isSceneDirty(kAreaA));
    editor.updateAutoBounds(engine); // the scene just stopped being dirty: its box follows it back
    const auto bounds = engine.sceneBounds(kAreaA);
    if (bounds)
      CHECK_NEAR(engine.editing().sceneWorld(engine.activeScene()).areas[0].min.x, bounds->first.x - 3.0f, 1e-4f);
  });
}

TEST_CASE(world_auto_bounds_ignore_a_script_moving_the_scene_while_testing) {
  auto root = std::make_shared<Entity>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, root]() {
                const int sceneId = sceneIdOf(engine, kAreaA);
                SceneWorld world;
                world.loadDistance = 15.0f;
                world.unloadDistance = 25.0f;
                SceneArea area;
                area.scene = kAreaA;
                area.load = AreaLoadMode::Distance;
                area.hasBounds = true;
                area.min = glm::vec3(0.0f);
                area.max = glm::vec3(1.0f);
                area.autoBounds = true;
                area.margin = 3.0f;
                world.areas.push_back(area);
                const std::string parentFile = testing::tempDir("world_auto_play") + "/parent.json";
                CHECK(engine.editing().saveScene(parentFile));
                CHECK(engine.editing().setSceneWorld(parentFile, world, /*recordUndo=*/false));
                CHECK(engine.editing().saveOpenScene(parentFile));
                for (Entity entity : engine.getEntityManager().entitiesOf(sceneId))
                  if (!engine.getComponentManager().has<Parent>(entity) && engine.tryGet<Transform>(entity)) {
                    *root = entity;
                    break;
                  }
                CHECK(*root != -1);
              });
  steps.step(0, [&engine]() { engine.editing().play(); });
  steps.step(2, [&engine, root]() {
    CHECK(engine.editing().isTesting());
    Transform *transform = engine.tryGet<Transform>(*root);
    CHECK(transform != nullptr);
    if (!transform)
      return;
    transform->position.x += 10.0f; // what a script does while testing
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    CHECK_NEAR(engine.editing().sceneWorld(engine.activeScene()).areas[0].min.x, 0.0f, 1e-5f);
    engine.editing().stop();
  });
  steps.step(2, [&engine]() {
    CHECK(!engine.editing().isTesting());
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    CHECK_NEAR(engine.editing().sceneWorld(engine.activeScene()).areas[0].min.x, 0.0f, 1e-5f);
    CHECK(!engine.editing().isSceneDirty(engine.activeScene())); // still clean after Stop
  });
}

TEST_CASE(world_manual_bounds_do_not_follow_the_scene) {
  auto sceneId = std::make_shared<int>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    const int parent = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(parent);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                SceneWorld world;
                world.loadDistance = 15.0f;
                world.unloadDistance = 25.0f;
                SceneArea area;
                area.scene = kAreaA;
                area.load = AreaLoadMode::Distance;
                area.hasBounds = true;
                area.min = glm::vec3(0.0f);
                area.max = glm::vec3(1.0f);
                area.autoBounds = false;
                world.areas.push_back(area);
                const std::string parentFile = testing::tempDir("world_manual_stay") + "/parent.json";
                CHECK(engine.editing().saveScene(parentFile));
                CHECK(engine.editing().setSceneWorld(parentFile, world, /*recordUndo=*/false));
                CHECK(engine.editing().saveOpenScene(parentFile));
                auto &editor = editorOf(engine);
                editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                                      glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
                editor.updateAutoBounds(engine);
                CHECK_NEAR(engine.editing().sceneWorld(parentFile).areas[0].min.x, 0.0f, 1e-5f);
                CHECK_NEAR(engine.editing().sceneWorld(parentFile).areas[0].max.x, 1.0f, 1e-5f);
                CHECK(!engine.editing().isSceneDirty(parentFile));
              });
}

TEST_CASE(world_file_keeps_auto_bounds_and_margin_and_old_files_load_manual) {
  steps.step(0, []() {
    StreamingWorld world;
    world.loadDistance = 15.0f;
    world.unloadDistance = 25.0f;
    StreamingArea area;
    area.scene = kAreaA;
    area.min = glm::vec3(0.0f);
    area.max = glm::vec3(1.0f);
    area.autoBounds = true;
    area.margin = 3.0f;
    world.areas.push_back(area);
    const std::string path = testing::tempDir("world_round_trip") + "/world.json";
    std::string error;
    CHECK(writeWorldFile(path, world, error));
    StreamingWorld read;
    CHECK(readWorldFile(path, read, error));
    CHECK_EQ(read.areas.size(), size_t(1));
    CHECK(read.areas[0].autoBounds);
    CHECK_NEAR(read.areas[0].margin, 3.0f, 1e-5f);
    StreamingWorld old;
    CHECK(readWorldFile("../tests/fixtures/streaming/world.json", old, error));
    CHECK(!old.areas[0].autoBounds);
    CHECK_NEAR(old.areas[0].margin, 2.0f, 1e-5f);
  });
}

namespace {
const char *kWorldFile = "../tests/fixtures/streaming/world.json";
const char *kPinnedScene = "../tests/fixtures/streaming/area_a.json";

// The state of the world's area whose scene file name contains `name`
StreamingState stateNamed(Engine &engine, const char *name) {
  for (const StreamingArea &area : engine.streaming().areas())
    if (area.scene.find(name) != std::string::npos)
      return area.state;
  return StreamingState::Unloaded;
}
} // namespace

TEST_CASE(world_pin_keeps_an_area_loaded_until_unpinned) {
  auto focus = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, focus]() {
    auto &editor = editorOf(engine);
    // Another scene is the active one, so area A is not protected as the active scene
    const int other = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(other);
    *focus = engine.create("Focus", Desc().at(-40, 0, 0)).id(); // 60 from area A's box: out of its unload distance
    CHECK(engine.streaming().start(kWorldFile, *focus));
    const auto areas = engine.streaming().areas();
    CHECK_EQ(areas.size(), size_t(3));
    for (const StreamingArea &area : areas) {
      CHECK(area.state == StreamingState::Unloaded);
      CHECK(!engine.editing().isStreamingAreaPinned(area.scene));
    }
    editor.loadAndPinArea(engine, kPinnedScene);
  });
  steps.until([&engine]() { return stateNamed(engine, "area_a") == StreamingState::Loaded; }, "area A to load", 120,
              [&engine]() {
                CHECK(engine.editing().isStreamingAreaPinned(kPinnedScene));
                CHECK(sceneOpen(engine, kPinnedScene));
              });
  steps.step(60, [&engine]() { CHECK(stateNamed(engine, "area_a") == StreamingState::Loaded); }); // kept while pinned
  steps.step(0, [&engine]() { editorOf(engine).setAreaPinned(engine, kPinnedScene, false); });
  steps.until([&engine]() { return stateNamed(engine, "area_a") != StreamingState::Loaded; },
              "area A to unload once unpinned", 240);
}

namespace {
// The scene's roots turned by `radians` about Y through the origin: the change a scene gizmo turn makes
glm::mat4 turnY(float degrees) {
  return glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(0.0f, 1.0f, 0.0f));
}
} // namespace

// Many 0.05 degree turns (a slow drag) move a root as one turn of their sum, and turn it by their sum too
TEST_CASE(scene_small_turns_accumulate_on_positions_and_roots) {
  auto sceneId = std::make_shared<int>(-1);
  auto probe = std::make_shared<Entity>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, probe]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                engine.getEntityManager().setActiveScene(*sceneId);
                *probe = sceneEntity(engine, "TurnProbe", Desc().at(5, 0, 0)).id();
                auto &editor = editorOf(engine);
                for (int i = 0; i < 40; ++i) // 40 x 0.05 = 2 degrees
                  editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId, turnY(0.05f));
                const Transform *transform = engine.tryGet<Transform>(*probe);
                CHECK(transform != nullptr);
                if (!transform)
                  return;
                const float radians = glm::radians(2.0f);
                CHECK_NEAR(transform->position.x, 5.0f * std::cos(radians), 1e-3f);
                CHECK_NEAR(transform->position.z, -5.0f * std::sin(radians), 1e-3f);
                CHECK_NEAR(transform->rotation.y, 2.0f, 1e-3f);
              });
}

// A snapped 90 degree turn orbits the position and turns the root by 90 degrees
TEST_CASE(scene_snapped_turn_orbits_positions_and_turns_roots) {
  auto sceneId = std::make_shared<int>(-1);
  auto probe = std::make_shared<Entity>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, probe]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                engine.getEntityManager().setActiveScene(*sceneId);
                *probe = sceneEntity(engine, "SnapProbe", Desc().at(5, 0, 0)).id();
                editorOf(engine).moveSceneRoots(engine, engine.getComponentManager(), *sceneId, turnY(90.0f));
                const Transform *transform = engine.tryGet<Transform>(*probe);
                CHECK(transform != nullptr);
                if (!transform)
                  return;
                CHECK_NEAR(transform->position.x, 0.0f, 1e-4f);
                CHECK_NEAR(transform->position.z, -5.0f, 1e-4f);
                CHECK_NEAR(transform->rotation.y, 90.0f, 1e-3f);
              });
}

// A scene move keeps a child's local place, leaves a camera root alone, and moves a rigid body root with its entity
TEST_CASE(scene_move_keeps_children_local_and_moves_bodies_but_not_cameras) {
  auto sceneId = std::make_shared<int>(-1);
  auto root = std::make_shared<Entity>(-1), child = std::make_shared<Entity>(-1);
  auto camera = std::make_shared<Entity>(-1), body = std::make_shared<Entity>(-1);
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until(
      [&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
      [&engine, sceneId, root, child, camera, body]() {
        *sceneId = sceneIdOf(engine, kAreaA);
        engine.getEntityManager().setActiveScene(*sceneId);
        GameEntity rootEntity = sceneEntity(engine, "MoveRoot", Desc().at(2, 0, 0));
        GameEntity childEntity = sceneEntity(engine, "MoveChild", Desc().at(0, 1, 0));
        CHECK(childEntity.setParent(rootEntity));
        *root = rootEntity.id();
        *child = childEntity.id();
        engine.getEntityManager().setCreatingRuntime(false);
        *camera = engine.createCameraEntity("MoveCamera", glm::vec3(0.0f, 5.0f, 10.0f));
        engine.getEntityManager().setCreatingRuntime(true);
        *body = sceneEntity(engine, "MoveBody", Desc("box").at(-2, 5, 0).body(BodyType::Dynamic, BodyShape::Box, 1.0f))
                    .id();
        auto &components = engine.getComponentManager();
        const glm::vec3 localBefore = components.tryGet<Parent>(*child)->local.position;
        const glm::vec3 cameraBefore = engine.tryGet<Transform>(*camera)->position;
        editorOf(engine).moveSceneRoots(engine, components, *sceneId,
                                        glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
        CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, 12.0f, 1e-4f);
        CHECK_NEAR(engine.tryGet<Transform>(*body)->position.x, 8.0f, 1e-4f); // with its entity, as the gizmo does
        CHECK_NEAR(components.tryGet<Parent>(*child)->local.position.x, localBefore.x, 1e-5f);
        CHECK_NEAR(components.tryGet<Parent>(*child)->local.position.y, localBefore.y, 1e-5f);
        CHECK_NEAR(engine.tryGet<Transform>(*camera)->position.x, cameraBefore.x, 1e-5f);
      });
}

// Pins: a pin while the area is unloading cancels its unload and keeps it loaded
TEST_CASE(world_pin_while_unloading_cancels_the_unload) {
  auto focus = std::make_shared<Entity>(-1);
  const std::string file = writeTestWorld("world_pin_cancel", "");
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, focus, file]() {
                const int other = engine.getEntityManager().openScene("", "");
                engine.getEntityManager().setActiveScene(other); // not protected as the active scene
                *focus =
                    engine.create("PinFocus", Desc().at(-40, 0, 0)).id(); // 40 from the box: past its unload distance
                CHECK(engine.streaming().start(file, *focus));
                engine.getSystemManager().getSystem<StreamingSystem>().update(false); // queues the unload
                CHECK(stateNamed(engine, "area_a") == StreamingState::Unloading);
                editorOf(engine).setAreaPinned(engine, kAreaA, true);
                CHECK(stateNamed(engine, "area_a") == StreamingState::Loaded);
              });
  steps.step(60, [&engine]() {
    CHECK(sceneOpen(engine, kAreaA)); // kept: the queued unload never ran
    CHECK(stateNamed(engine, "area_a") == StreamingState::Loaded);
  });
}

// Pins: a pin on an area that is not loaded loads it
TEST_CASE(world_pin_while_unloaded_loads_the_area) {
  auto focus = std::make_shared<Entity>(-1);
  const std::string file = writeTestWorld("world_pin_load", "");
  steps.step(0, [&engine, focus, file]() {
    editorOf(engine);
    const int other = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(other);
    *focus = engine.create("PinFocus", Desc().at(-40, 0, 0)).id();
    CHECK(engine.streaming().start(file, *focus));
    CHECK(stateNamed(engine, "area_a") == StreamingState::Unloaded);
    editorOf(engine).setAreaPinned(engine, kAreaA, true);
    CHECK(stateNamed(engine, "area_a") == StreamingState::Loading);
  });
  steps.until([&engine]() { return stateNamed(engine, "area_a") == StreamingState::Loaded; }, "pinned area to load",
              120);
}

// Pins: an area removed from the world takes its pin, and adding it back does not pin it again
TEST_CASE(world_removed_pinned_area_is_not_pinned_when_added_back) {
  steps.step(0, [&engine]() {
    const std::string file = writeTestWorld("world_pin_prune", "");
    CHECK(engine.streaming().start(file));
    engine.editing().pinStreamingArea(kAreaA, true);
    CHECK(engine.editing().isStreamingAreaPinned(kAreaA));
    StreamingWorld world = engine.editing().streamingWorld();
    const std::vector<StreamingArea> saved = world.areas;
    world.areas.clear();
    std::string error;
    CHECK(engine.editing().setStreamingWorld(world, &error));
    CHECK(!engine.editing().isStreamingAreaPinned(kAreaA));
    world.areas = saved;
    CHECK(engine.editing().setStreamingWorld(world, &error));
    CHECK(!engine.editing().isStreamingAreaPinned(kAreaA));
  });
}

// Pins: another world forgets the pins of the one before
TEST_CASE(world_starting_another_world_forgets_the_pins) {
  steps.step(0, [&engine]() {
    const std::string file = writeTestWorld("world_pin_other", "");
    CHECK(engine.streaming().start(file));
    engine.editing().pinStreamingArea(kAreaA, true);
    CHECK(engine.streaming().start(kWorldFile));
    CHECK(!engine.editing().isStreamingAreaPinned(kAreaA));
  });
}

// The area's move gizmo carries the area: its box and its scene's roots by the same step, both in one undo step
TEST_CASE(area_move_carries_its_content_and_one_undo_restores_both) {
  auto root = std::make_shared<Entity>(-1);
  auto start = std::make_shared<float>(0.0f);
  auto parentFile = std::make_shared<std::string>();
  steps.step(0, [&engine]() {
    editorOf(engine);
    const int parent = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(parent);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, root, start, parentFile]() {
                const int sceneId = sceneIdOf(engine, kAreaA);
                for (Entity entity : engine.getEntityManager().entitiesOf(sceneId))
                  if (!engine.getComponentManager().has<Parent>(entity) && engine.tryGet<Transform>(entity)) {
                    *root = entity;
                    break;
                  }
                CHECK(*root != -1);
                if (*root == -1)
                  return;
                *start = engine.tryGet<Transform>(*root)->position.x;
                SceneWorld world;
                SceneArea area;
                area.scene = kAreaA;
                area.load = AreaLoadMode::Always;
                area.hasBounds = true;
                area.min = glm::vec3(0.0f);
                area.max = glm::vec3(1.0f);
                world.areas.push_back(area);
                *parentFile = testing::tempDir("area_move_content") + "/parent.json";
                CHECK(engine.editing().saveScene(*parentFile));
                CHECK(engine.editing().setSceneWorld(*parentFile, world, /*recordUndo=*/false));
                CHECK(engine.editing().saveOpenScene(*parentFile));
                // Two drag frames of one drag (the gizmo's checkpoint)
                auto &editor = editorOf(engine);
                engine.editing().beginCheckpoint();
                CHECK(editor.moveAreaWithContent(engine, engine.getComponentManager(), 0, glm::vec3(4.0f, 0.0f, 0.0f)));
                CHECK(editor.moveAreaWithContent(engine, engine.getComponentManager(), 0, glm::vec3(6.0f, 0.0f, 0.0f)));
                engine.editing().endCheckpoint();
                CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, *start + 10.0f, 1e-4f);
                CHECK_NEAR(engine.editing().sceneWorld(*parentFile).areas[0].min.x, 10.0f, 1e-4f);
                CHECK_NEAR(engine.editing().sceneWorld(*parentFile).areas[0].max.x, 11.0f, 1e-4f);
                CHECK(engine.editing().isSceneDirty(*parentFile));
                CHECK(engine.editing().isSceneDirty(kAreaA));
              });
  steps.step(0, [&engine]() { engine.editing().undo(); });
  steps.step(2, [&engine, root, start, parentFile]() {
    CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, *start, 1e-4f);
    CHECK_NEAR(engine.editing().sceneWorld(*parentFile).areas[0].min.x, 0.0f, 1e-4f);
    CHECK(!engine.editing().isSceneDirty(*parentFile));
    CHECK(!engine.editing().isSceneDirty(kAreaA));
  });
}
