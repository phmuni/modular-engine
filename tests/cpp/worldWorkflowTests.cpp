// The World workflow in the editor: a scene selected in the Scene Explorer is moved as a whole (one undo step), an area
// with autoBounds follows its scene (a manual one does not), the world file keeps the flag and the margin, and New
// world, Save As and adding an open scene as an area work. The files are written to temporary folders, never to assets/.

#include "components/parent.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "systems/sceneSerializer.h"
#include "systems/stateSystem.h"
#include "systems/streamingSystem.h"
#include "testing.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <memory>

namespace {
const char *kAreaA = "../tests/fixtures/streaming/area_a.json";
const char *kAssetScene = "../assets/scenes/joints.json"; // read only: an asset scene, as the editor's open-scene path spells it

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
    engine.beginCheckpoint();
    editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                          glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, 0.0f)));
    engine.endCheckpoint();
  });
  steps.step(2, [&engine]() { engine.undo(); });
  steps.step(2, [&engine, root, start]() { CHECK_NEAR(engine.tryGet<Transform>(*root)->position.x, *start + 10.0f, 1e-4f); });
}

TEST_CASE(world_auto_bounds_follow_the_scene_only_after_an_edit_in_the_editor) {
  auto sceneId = std::make_shared<int>(-1);
  const std::string file = writeTestWorld("world_auto_follow", ", \"autoBounds\": true, \"margin\": 3");
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, file]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                CHECK(engine.startStreaming(file));
                auto &editor = editorOf(engine);
                // A scene loaded as it is: its stored box differs from the scene's, and nothing changes (no dirty world)
                editor.updateAutoBounds(engine);
                CHECK_NEAR(engine.streamingAreas()[0].min.x, 0.0f, 1e-5f);
                CHECK(!editor.worldDirty());
                // An edit in the editor (a scene move, as the gizmo makes it) follows into the box
                engine.beginCheckpoint();
                editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                                      glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
                engine.endCheckpoint();
              });
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    const auto bounds = engine.sceneBounds(kAreaA);
    CHECK(bounds.has_value());
    if (bounds) {
      CHECK_NEAR(engine.streamingAreas()[0].min.x, bounds->first.x - 3.0f, 1e-4f);
      CHECK(engine.streamingAreas()[0].min.x > 9.0f); // followed the move of 10
    }
    CHECK(editor.worldDirty()); // Save writes the box
    engine.undo(); // the move undone: the scene is as it was loaded
  });
  steps.step(2, [&engine]() {
    auto &editor = editorOf(engine);
    CHECK(!engine.isSceneDirty(kAreaA));
    editor.updateAutoBounds(engine); // the scene just stopped being dirty: its box follows it back
    const auto bounds = engine.sceneBounds(kAreaA);
    if (bounds)
      CHECK_NEAR(engine.streamingAreas()[0].min.x, bounds->first.x - 3.0f, 1e-4f); // back where it was before the move
  });
}

TEST_CASE(world_auto_bounds_ignore_a_script_moving_the_scene_while_testing) {
  auto root = std::make_shared<Entity>(-1);
  const std::string file = writeTestWorld("world_auto_play", ", \"autoBounds\": true, \"margin\": 3");
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, root, file]() {
                const int sceneId = sceneIdOf(engine, kAreaA);
                CHECK(engine.startStreaming(file));
                for (Entity entity : engine.getEntityManager().entitiesOf(sceneId))
                  if (!engine.getComponentManager().has<Parent>(entity) && engine.tryGet<Transform>(entity)) {
                    *root = entity;
                    break;
                  }
                CHECK(*root != -1);
              });
  steps.step(0, [&engine]() { engine.play(); });
  // Play forgets the streaming world (Engine resets it), so the world is started again while testing: the guard is what
  // is checked here, with a world that would follow the scene if the editor let it
  steps.step(2, [&engine, root, file]() {
    CHECK(engine.isTesting());
    if (!engine.isStreaming())
      CHECK(engine.startStreaming(file));
    CHECK(!engine.streamingAreas().empty());
    if (engine.streamingAreas().empty())
      return;
    Transform *transform = engine.tryGet<Transform>(*root);
    CHECK(transform != nullptr);
    if (!transform)
      return;
    transform->position.x += 10.0f; // what a script does while testing
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    CHECK_NEAR(engine.streamingAreas()[0].min.x, 0.0f, 1e-5f);
    CHECK(!editor.worldDirty());
    engine.stop();
  });
  steps.step(2, [&engine]() {
    CHECK(!engine.isTesting());
    auto &editor = editorOf(engine);
    editor.updateAutoBounds(engine);
    if (!engine.streamingAreas().empty()) // Stop forgets the world too
      CHECK_NEAR(engine.streamingAreas()[0].min.x, 0.0f, 1e-5f);
    CHECK(!editor.worldDirty()); // still clean after Stop
  });
}

TEST_CASE(world_manual_bounds_do_not_follow_the_scene) {
  auto sceneId = std::make_shared<int>(-1);
  const std::string file = writeTestWorld("world_manual_stay", "");
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAreaA);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
              [&engine, sceneId, file]() {
                *sceneId = sceneIdOf(engine, kAreaA);
                CHECK(engine.startStreaming(file));
                auto &editor = editorOf(engine);
                editor.moveSceneRoots(engine, engine.getComponentManager(), *sceneId,
                                      glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)));
                editor.updateAutoBounds(engine);
                CHECK_NEAR(engine.streamingAreas()[0].min.x, 0.0f, 1e-5f);
                CHECK_NEAR(engine.streamingAreas()[0].max.x, 1.0f, 1e-5f);
                CHECK(!editor.worldDirty());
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

TEST_CASE(world_new_world_creates_the_file_and_save_as_switches_to_it) {
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    const std::string dir = testing::tempDir("world_new");
    const std::string first = dir + "/first.json", second = dir + "/second.json";
    std::string error;
    CHECK(editor.createWorld(engine, first, &error));
    CHECK(std::filesystem::exists(first));
    CHECK(engine.isStreaming());
    CHECK(engine.streamingWorldPath() == first);
    CHECK(engine.streamingAreas().empty());
    CHECK(!editor.createWorld(engine, first, &error)); // an existing name is refused
    CHECK(!error.empty());
    CHECK(editor.saveWorldAs(engine, second, &error));
    CHECK(std::filesystem::exists(second));
    CHECK(engine.streamingWorldPath() == second);
    StreamingWorld reread;
    CHECK(readWorldFile(second, reread, error));
    CHECK_NEAR(reread.loadDistance, 40.0f, 1e-5f);
    CHECK_NEAR(reread.unloadDistance, 60.0f, 1e-5f);
  });
}

TEST_CASE(world_add_area_from_an_open_scene_fits_it_and_is_not_added_twice) {
  steps.step(0, [&engine]() {
    editorOf(engine);
    engine.loadSceneAdditive(kAssetScene);
  });
  steps.until([&engine]() { return sceneOpen(engine, kAssetScene); }, "asset scene to open", 120, [&engine]() {
    auto &editor = editorOf(engine);
    std::string error;
    CHECK(editor.createWorld(engine, testing::tempDir("world_add_area") + "/empty.json", &error));
    auto &systems = engine.getSystemManager();
    CHECK(editor.addWorldArea(engine, systems, engine.getComponentManager(), kAssetScene, &error));
    const auto areas = engine.streamingAreas();
    CHECK_EQ(areas.size(), size_t(1));
    const auto bounds = engine.sceneBounds(kAssetScene);
    CHECK(bounds.has_value());
    if (!areas.empty() && bounds)
      CHECK_NEAR(areas[0].min.x, bounds->first.x - 2.0f, 1e-4f); // the scene's bounds plus the default margin
    CHECK(!editor.addWorldArea(engine, systems, engine.getComponentManager(), kAssetScene, &error));
    CHECK(!error.empty());
  });
}

namespace {
const char *kWorldFile = "../tests/fixtures/streaming/world.json";
const char *kPinnedScene = "../tests/fixtures/streaming/area_a.json";

// The state of the world's area whose scene file name contains `name`
StreamingState stateNamed(Engine &engine, const char *name) {
  for (const StreamingArea &area : engine.streamingAreas())
    if (area.scene.find(name) != std::string::npos)
      return area.state;
  return StreamingState::Unloaded;
}
} // namespace

TEST_CASE(world_rows_list_every_area_and_a_pin_keeps_an_area_loaded_until_unpinned) {
  auto focus = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, focus]() {
    auto &editor = editorOf(engine);
    // Another scene is the active one, so area A is not protected as the active scene
    const int other = engine.getEntityManager().openScene("", "");
    engine.getEntityManager().setActiveScene(other);
    *focus = engine.create("Focus", Desc().at(-40, 0, 0)).id(); // 60 from area A's box: out of its unload distance
    CHECK(engine.startStreaming(kWorldFile, *focus));
    const auto rows = editor.worldRows(engine);
    CHECK_EQ(rows.size(), size_t(3));
    for (const EditorUISystem::WorldRow &row : rows) {
      CHECK(!row.open);
      CHECK(row.state == StreamingState::Unloaded);
      CHECK(!row.pinned);
    }
    editor.loadAndPinArea(engine, kPinnedScene); // the double click's path
  });
  steps.until([&engine]() { return stateNamed(engine, "area_a") == StreamingState::Loaded; }, "area A to load", 120,
              [&engine]() {
                CHECK(engine.isStreamingAreaPinned(kPinnedScene));
                const auto rows = editorOf(engine).worldRows(engine);
                CHECK(rows[0].pinned);
                CHECK(rows[0].open);
              });
  steps.step(60, [&engine]() { CHECK(stateNamed(engine, "area_a") == StreamingState::Loaded); }); // kept while pinned
  steps.step(0, [&engine]() { editorOf(engine).setAreaPinned(engine, kPinnedScene, false); });
  steps.until([&engine]() { return stateNamed(engine, "area_a") != StreamingState::Loaded; },
              "area A to unload once unpinned", 240);
}

TEST_CASE(world_selecting_an_area_clears_the_entity_and_scene_selection) {
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    CHECK(engine.startStreaming(kWorldFile));
    editor.worldRows(engine);
    const Entity probe = engine.create("Probe", Desc().at(0, 0, 0)).id();
    editor.selectOnly(probe);
    editor.selectWorldArea(1);
    CHECK(editor.selection().empty());
    CHECK_EQ(editor.selectedScene(), -1);
  });
}

namespace {
// The scene's roots turned by `radians` about Y through the origin: the change a scene gizmo turn makes
glm::mat4 turnY(float degrees) { return glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(0.0f, 1.0f, 0.0f)); }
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
  steps.until([&engine]() { return sceneOpen(engine, kAreaA); }, "area A to open", 120,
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
                *body = sceneEntity(engine, "MoveBody", Desc("box").at(-2, 5, 0).body(BodyType::Dynamic, BodyShape::Box, 1.0f)).id();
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

TEST_CASE(world_file_names_refuse_folders_windows_characters_and_empty_names) {
  steps.step(0, []() {
    std::string error;
    CHECK(EditorUISystem::worldFileOf("ok", error) == std::string("worlds/ok.json"));
    CHECK(error.empty());
    CHECK(EditorUISystem::worldFileOf("ok.json", error) == std::string("worlds/ok.json"));
    for (const char *bad : {"../x", "a/b", "a\\b", "", ".json", "a*b", "a?b", "a\"b", "a<b", "a>b", "a|b", "c:x"}) {
      error.clear();
      CHECK(EditorUISystem::worldFileOf(bad, error).empty());
      CHECK(!error.empty());
    }
  });
}

TEST_CASE(world_add_area_refuses_a_scene_outside_assets) {
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    std::string error;
    CHECK(editor.createWorld(engine, testing::tempDir("world_outside") + "/world.json", &error));
    auto &systems = engine.getSystemManager();
    CHECK(!editor.addWorldArea(engine, systems, engine.getComponentManager(), "/elsewhere/scene.json", &error));
    CHECK(error.find("outside assets/") != std::string::npos);
    CHECK(engine.streamingAreas().empty());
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
                *focus = engine.create("PinFocus", Desc().at(-40, 0, 0)).id(); // 40 from the box: past its unload distance
                CHECK(engine.startStreaming(file, *focus));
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
    CHECK(engine.startStreaming(file, *focus));
    CHECK(stateNamed(engine, "area_a") == StreamingState::Unloaded);
    editorOf(engine).setAreaPinned(engine, kAreaA, true);
    CHECK(stateNamed(engine, "area_a") == StreamingState::Loading);
  });
  steps.until([&engine]() { return stateNamed(engine, "area_a") == StreamingState::Loaded; }, "pinned area to load", 120);
}

// Pins: an area removed from the world takes its pin, and adding it back does not pin it again
TEST_CASE(world_removed_pinned_area_is_not_pinned_when_added_back) {
  steps.step(0, [&engine]() {
    const std::string file = writeTestWorld("world_pin_prune", "");
    CHECK(engine.startStreaming(file));
    engine.pinStreamingArea(kAreaA, true);
    CHECK(engine.isStreamingAreaPinned(kAreaA));
    StreamingWorld world = engine.streamingWorld();
    const std::vector<StreamingArea> saved = world.areas;
    world.areas.clear();
    std::string error;
    CHECK(engine.setStreamingWorld(world, &error));
    CHECK(!engine.isStreamingAreaPinned(kAreaA));
    world.areas = saved;
    CHECK(engine.setStreamingWorld(world, &error));
    CHECK(!engine.isStreamingAreaPinned(kAreaA));
  });
}

// Pins: another world forgets the pins of the one before
TEST_CASE(world_starting_another_world_forgets_the_pins) {
  steps.step(0, [&engine]() {
    const std::string file = writeTestWorld("world_pin_other", "");
    CHECK(engine.startStreaming(file));
    engine.pinStreamingArea(kAreaA, true);
    CHECK(engine.startStreaming(kWorldFile));
    CHECK(!engine.isStreamingAreaPinned(kAreaA));
  });
}

// The selected area goes with the streaming: no world, no area selected
TEST_CASE(world_stopping_streaming_clears_the_selected_area) {
  steps.step(0, [&engine]() {
    auto &editor = editorOf(engine);
    CHECK(engine.startStreaming(kWorldFile));
    editor.worldRows(engine);
    editor.selectWorldArea(1);
    CHECK_EQ(editor.selectedWorldArea(), 1);
    engine.stopStreaming(false);
    editor.worldRows(engine);
    CHECK_EQ(editor.selectedWorldArea(), -1);
  });
}
