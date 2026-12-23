// The editor's File menu: the names Save As accepts, the recent list, saving under a name, New Scene, and the menu
// bar taking the top of the window. The dialogs themselves are not driven (they are ImGui popups); what they call is.

#include "components/camera.h"
#include "components/light.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFiles.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <sstream>

namespace {
EditorUISystem &editorOf(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }

// What the engine's tests write into assets/scenes is removed again, under a name no other run shares
struct SavedScene {
  std::string name = "zz_menu_test_" + std::to_string(std::random_device{}());
  std::string path() const {
    return EngineConfig::resolvePath(std::string(EngineConfig::SCENES_DIR) + "/" + name + ".json");
  }
  ~SavedScene() {
    std::error_code ignored;
    std::filesystem::remove(path(), ignored);
  }
};

// An entity of the scene, as the editor makes them (the game's own are not saved, so changing one is not an unsaved
// change)
GameEntity sceneBox(Engine &engine) {
  engine.getEntityManager().setCreatingRuntime(false);
  GameEntity box = engine.create("Box", Desc("box"));
  engine.getEntityManager().setCreatingRuntime(true);
  return box;
}

// One edit the history sees, so the scene is dirty
void makeDirty(Engine &engine, GameEntity &entity) {
  engine.editing().beginCheckpoint();
  entity.setPosition(glm::vec3(3.0f, 0.0f, 0.0f));
  engine.editing().endCheckpoint();
}
} // namespace

TEST_CASE(scene_file_names) {
  std::string error;
  CHECK_EQ(sceneFiles::fileName("level", &error), std::string("level.json"));
  CHECK_EQ(sceneFiles::fileName("  level.json ", &error), std::string("level.json"));
  CHECK_EQ(sceneFiles::fileName("Level.JSON", &error), std::string("Level.JSON"));
  CHECK_EQ(sceneFiles::fileName("level.", &error), std::string("level.json"));
  CHECK_EQ(sceneFiles::fileName("my level 2", &error), std::string("my level 2.json"));
  for (const char *bad :
       {"", "   ", ".json", "../x", "..", "a/b", "a\\b", "/etc/x", "C:x", "x..y", ".hidden", "a?b", "a|b"}) {
    error.clear();
    CHECK(sceneFiles::fileName(bad, &error).empty());
    CHECK(!error.empty());
  }
}

TEST_CASE(scene_recent_list) {
  std::vector<std::string> recent;
  sceneFiles::pushRecent(recent, "a");
  sceneFiles::pushRecent(recent, "b");
  sceneFiles::pushRecent(recent, "c");
  CHECK_EQ(recent.size(), size_t(3));
  CHECK_EQ(recent[0], std::string("c")); // newest first
  sceneFiles::pushRecent(recent, "a");   // again: moves up, no duplicate
  CHECK_EQ(recent.size(), size_t(3));
  CHECK_EQ(recent[0], std::string("a"));
  CHECK_EQ(recent[2], std::string("b"));
  for (int i = 0; i < 20; ++i)
    sceneFiles::pushRecent(recent, "s" + std::to_string(i));
  CHECK_EQ(recent.size(), sceneFiles::kMaxRecent);
  CHECK_EQ(recent[0], std::string("s19"));
}

TEST_CASE(scene_save_as_writes_under_assets_scenes) {
  auto scene = std::make_shared<SavedScene>();
  auto box = std::make_shared<GameEntity>(sceneBox(engine));
  auto &editor = editorOf(engine);
  makeDirty(engine, *box);
  CHECK(engine.editing().isSceneDirty());

  // Names that would leave assets/scenes write nothing and change nothing
  std::string error;
  CHECK(!editor.saveSceneAs(engine, "../" + scene->name, &error));
  CHECK(!error.empty());
  CHECK(!std::filesystem::exists(scene->path()));
  CHECK(engine.editing().isSceneDirty());
  CHECK(editor.recentScenes().empty());

  CHECK(editor.saveSceneAs(engine, scene->name, &error));
  CHECK(std::filesystem::exists(scene->path()));
  CHECK(!engine.editing().isSceneDirty()); // saved
  CHECK_EQ(EngineConfig::relativePath(EngineConfig::resolvePath(engine.activeScene())),
           std::string(EngineConfig::SCENES_DIR) + "/" + scene->name + ".json");
  CHECK_EQ(editor.recentScenes().size(), size_t(1));

  // Save writes back to the same file, and the recent list does not repeat it
  std::filesystem::remove(scene->path());
  editor.requestSave(engine);
  CHECK(std::filesystem::exists(scene->path()));
  CHECK_EQ(editor.recentScenes().size(), size_t(1));
  steps.step(1, [scene, box]() {}); // keeps the file's owner alive until the test ends
}

TEST_CASE(scene_new_scene_has_a_camera_and_no_file) {
  auto scene = std::make_shared<SavedScene>();
  auto box = std::make_shared<GameEntity>(sceneBox(engine));
  auto &editor = editorOf(engine);
  CHECK(editor.saveSceneAs(engine, scene->name));
  CHECK(!engine.activeScene().empty());
  makeDirty(engine, *box);

  // Unsaved changes: New asks first, and nothing happens until it is answered
  editor.requestScene(engine, EditorUISystem::SceneAction::Kind::New);
  CHECK(editor.hasPendingSceneAction());
  engine.editing().newScene(); // as the dialog's "Start new without saving" does
  steps.step(2, [&engine, scene, box]() {
    CHECK(engine.activeScene().empty());
    CHECK(!engine.editing().isSceneDirty());
    CHECK(!engine.isLoadingScene());
    CHECK(engine.activeCamera() != nullptr);
    CHECK(!engine.entity(box->id()).valid());
    size_t cameras = 0, directional = 0, all = 0;
    for (Entity entity : engine.getEntityManager().entities()) {
      ++all;
      cameras += engine.getComponentManager().has<Camera>(entity) ? 1 : 0;
      if (const Light *light = engine.getComponentManager().tryGet<Light>(entity))
        directional += light->type == LightType::Directional ? 1 : 0;
    }
    CHECK_EQ(cameras, size_t(1));
    CHECK_EQ(directional, size_t(1));
    CHECK_EQ(all, size_t(3)); // the camera, the sun and a Sky holding the scene ambient (lights have none of their own)
    // The scene's own entities, so saving it keeps them
    CHECK(!engine.entity(*engine.getEntityManager().entities().begin()).isRuntime());
  });
}

TEST_CASE(scene_menu_bar_takes_the_top_of_the_window) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(6, [&engine]() {
    auto &editor = editorOf(engine);
    const glm::vec4 rect = editor.gameViewRect();
    CHECK(rect.y > 4.0f); // below the bar
    // Maximized: the bar goes with the panels and the game gets the whole window
    editor.setMaximized(true);
  });
  steps.step(4, [&engine]() {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    CHECK_NEAR(rect.x, 0.0f, 0.01f);
    CHECK_NEAR(rect.y, 0.0f, 0.01f);
  });
}

TEST_CASE(scene_renamed_file_in_json) {
  const auto inScenes = [](const std::string &path) { return path.find("other/") == std::string::npos; };
  const std::string text = R"({ "scene": "scenes/a.json",  "b":"a.json", "far": "scenes/other/a.json",
  "not": "scenes/aa.json", "quoted \" a.json": "x a.json", "same": "a" })";
  CHECK_EQ(sceneFiles::withRenamedFile(text, "a.json", "new.json", inScenes),
           std::string(R"({ "scene": "scenes/new.json",  "b":"new.json", "far": "scenes/other/a.json",
  "not": "scenes/aa.json", "quoted \" a.json": "x a.json", "same": "a" })"));
  CHECK_EQ(sceneFiles::withRenamedFile("{\"cut off", "off", "on", inScenes), std::string("{\"cut off"));
}

namespace {
// A project of its own over assets/: a level with two areas, the project file and a script that name the level
struct Project {
  std::string dir;
  explicit Project(const char *name) : dir(testing::tempDir(name)) {
    write("scenes/zzlevel.json", R"({"format": "keep-scene", "version": 3,
  "areas": [{"scene": "scenes/zzlevel/one.json", "load": "script"}, {"scene": "scenes/zzlevel/two.json", "load": "script"}],
  "entities": [{"name": "Thing", "components": {"Transform": {"position": [0, 0, 0]}}}]})");
    for (const char *area : {"one", "two"})
      write(std::string("scenes/zzlevel/") + area + ".json",
            R"({"format": "keep-scene", "version": 3, "kind": "area",
  "entities": [{"name": "Thing)" +
                std::string(area) + R"(", "components": {"Transform": {"position": [0, 0, 0]}}}]})");
    write("games/mine/project.json", R"({"name": "Mine",   "scene": "../../scenes/zzlevel.json"})");
    write("games/a_stale/project.json", R"({"scene": "nowhere/zzlevel.json"})"); // of nothing: left alone
    write("scripts/go.lua", "engine.loadScene('scenes/zzlevel.json')");
    EngineConfig::assetsOverlay() = dir;
  }
  ~Project() { EngineConfig::assetsOverlay().clear(); }
  void write(const std::string &file, const std::string &text) const {
    std::filesystem::create_directories(std::filesystem::path(dir + "/" + file).parent_path());
    std::ofstream(dir + "/" + file) << text;
  }
  std::string read(const std::string &file) const {
    std::ifstream in(dir + "/" + file);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }
  bool has(const std::string &file) const { return std::filesystem::exists(dir + "/" + file); }
};
bool contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }
} // namespace

TEST_CASE(scene_rename_is_followed) {
  auto project = std::make_shared<Project>("scene_rename");
  engine.loadScene("scenes/zzlevel.json");
  steps.step(5, [&engine]() { engine.loadSceneAdditive("scenes/zzlevel/one.json"); });
  steps.step(5, [&engine, project]() {
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK(!engine.editing().isSceneDirty());
    std::string error;
    std::vector<std::string> scripts;
    // Refused, with nothing changed: not a plain name, one that is taken, a file that is not there
    CHECK(!engine.editing().renameScene("scenes/zzlevel/one.json", "two", &error));
    CHECK(contains(error, "already exists"));
    CHECK(!engine.editing().renameScene("scenes/zzlevel/one.json", "../one", &error));
    CHECK(!engine.editing().renameScene("scenes/zznone.json", "some", &error));
    CHECK(project->has("scenes/zzlevel/one.json"));
    // Nor when a file that names it cannot be written
    namespace fs = std::filesystem;
    const fs::path level = project->dir + "/scenes/zzlevel.json";
    fs::permissions(level, fs::perms::owner_read, fs::perm_options::replace);
    CHECK(!engine.editing().renameScene("scenes/zzlevel/one.json", "uno", &error));
    fs::permissions(level, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
    CHECK(project->has("scenes/zzlevel/one.json") && !project->has("scenes/zzlevel/uno.json"));
    CHECK(!project->has("scenes/zzlevel.json.renaming"));
    CHECK(contains(project->read("scenes/zzlevel.json"), "zzlevel/one.json"));

    // An area that is open: its scene lists it under the new name, on disk and here, with nothing left to save
    CHECK(engine.editing().renameScene("scenes/zzlevel/one.json", "uno", &error, &scripts));
    CHECK(scripts.empty());
    CHECK(project->has("scenes/zzlevel/uno.json") && !project->has("scenes/zzlevel/one.json"));
    CHECK(contains(project->read("scenes/zzlevel.json"), "scenes/zzlevel/uno.json"));
    const EntityManager &entities = engine.getEntityManager();
    CHECK_EQ(entities.findScene(entities.activeScene())->world.areas[0].scene, std::string("scenes/zzlevel/uno.json"));
    CHECK(entities.findSceneByKey(SceneSerializer::sceneKey("scenes/zzlevel/uno.json")) != -1);
    CHECK(!engine.editing().isSceneDirty());
    // One that is not open
    CHECK(engine.editing().renameScene("scenes/zzlevel/two.json", "dos", &error));
    CHECK(contains(project->read("scenes/zzlevel.json"), "scenes/zzlevel/dos.json"));

    // The scene: the project file follows, the script is only named
    CHECK(engine.editing().renameScene("scenes/zzlevel.json", "zzworld", &error, &scripts));
    CHECK_EQ(scripts.size(), size_t(1));
    CHECK(contains(project->read("scripts/go.lua"), "zzlevel.json"));
    CHECK_EQ(project->read("games/mine/project.json"),
             std::string(R"({"name": "Mine",   "scene": "../../scenes/zzworld.json"})"));
    CHECK_EQ(engine.activeScene(), std::string("scenes/zzworld.json"));
    CHECK(engine.find("Thing").valid() && engine.find("Thingone").valid());
    CHECK(!engine.editing().isSceneDirty());

    // Saving goes to the new file, and what is not saved stays so
    engine.getEntityManager().setCreatingRuntime(false);
    GameEntity box = engine.create("Box", Desc("box"));
    engine.getEntityManager().setCreatingRuntime(true);
    makeDirty(engine, box);
    CHECK(engine.editing().renameScene("scenes/zzworld.json", "ZZWorld", &error)); // only the capitals
    CHECK(engine.editing().isSceneDirty("scenes/ZZWorld.json"));
    editorOf(engine).requestSave(engine);
    CHECK(!engine.editing().isSceneDirty());
    CHECK(contains(project->read("scenes/ZZWorld.json"), "Box"));
    CHECK(!project->has("scenes/zzlevel.json"));
  });
}

TEST_CASE(scene_duplicate_stays_in_its_folder) {
  auto project = std::make_shared<Project>("scene_duplicate");
  engine.loadScene("scenes/zzlevel.json");
  steps.step(5, [&engine, project]() {
    std::string error;
    CHECK(!editorOf(engine).duplicateScene(engine, "zzlevel", &error)); // taken
    CHECK(editorOf(engine).duplicateScene(engine, "zzcopy", &error));
    CHECK(project->has("scenes/zzlevel.json") && project->has("scenes/zzcopy.json"));
    CHECK_EQ(SceneSerializer::sceneKey(engine.activeScene()), SceneSerializer::sceneKey("scenes/zzcopy.json"));
  });
}

TEST_CASE(scene_delete_area_unloads_it) {
  auto project = std::make_shared<Project>("scene_delete_area");
  engine.loadScene("scenes/zzlevel.json");
  steps.step(5, [&engine]() { engine.loadSceneAdditive("scenes/zzlevel/one.json"); });
  steps.step(5, [&engine]() {
    CHECK(engine.find("Thingone").valid());
    editorOf(engine).deleteArea(engine, "scenes/zzlevel/one.json"); // open
    editorOf(engine).deleteArea(engine, "scenes/zzlevel/two.json"); // not open
  });
  steps.step(5, [&engine, project]() {
    const EntityManager &entities = engine.getEntityManager();
    CHECK(entities.findScene(entities.activeScene())->world.areas.empty());
    CHECK_EQ(engine.loadedScenes().size(), size_t(1)); // not left open as a plain scene
    CHECK(!engine.find("Thingone").valid() && engine.find("Thing").valid());
    CHECK(project->has("scenes/zzlevel/one.json") && project->has("scenes/zzlevel/two.json"));
    CHECK(engine.editing().isSceneDirty());
  });
}

TEST_CASE(scene_delete_dirty_area_asks_first) {
  auto project = std::make_shared<Project>("scene_delete_dirty");
  engine.loadScene("scenes/zzlevel.json");
  steps.step(5, [&engine]() { engine.loadSceneAdditive("scenes/zzlevel/one.json"); });
  steps.step(5, [&engine, project]() {
    GameEntity thing = engine.find("Thingone");
    makeDirty(engine, thing);
    editorOf(engine).deleteArea(engine, "scenes/zzlevel/one.json");
    CHECK(editorOf(engine).hasPendingSceneAction());
    const EntityManager &entities = engine.getEntityManager();
    CHECK_EQ(entities.findScene(entities.activeScene())->world.areas.size(), size_t(2)); // until it is answered
  });
}

TEST_CASE(scene_rename_dialog_opens) {
  auto project = std::make_shared<Project>("scene_rename_dialog");
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.loadScene("scenes/zzlevel.json");
  steps.step(6, [&engine]() { editorOf(engine).openRenameScene("scenes/zzlevel.json"); });
  steps.step(3, [&engine]() {
    CHECK(editorOf(engine).isNamingScene());
    editorOf(engine).openDuplicateScene("scenes/zzlevel.json");
  });
  steps.step(3, [&engine, project]() { CHECK(editorOf(engine).isNamingScene()); });
}
