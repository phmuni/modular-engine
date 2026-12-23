// Additive scenes: several scene files open at once, every entity in one of them, one of them the active scene.

#include "components/parent.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace {
const char *kFixtureA = "../tests/fixtures/additive_a.json";
const char *kFixtureB = "../tests/fixtures/additive_b.json";

// Copies of the fixtures in a folder of their own, so saving never touches the originals
struct Files {
  std::string a, b, c;
};

Files copies(const char *name) {
  const std::string folder = testing::tempDir(name);
  Files files{folder + "/a.json", folder + "/b.json", folder + "/c.json"};
  std::filesystem::copy_file(EngineConfig::resolvePath(kFixtureA), files.a);
  std::filesystem::copy_file(EngineConfig::resolvePath(kFixtureB), files.b);
  // A third scene, with names of its own
  std::ifstream in(EngineConfig::resolvePath(kFixtureB));
  std::stringstream text;
  text << in.rdbuf();
  std::string content = text.str();
  for (size_t at = content.find("\"B "); at != std::string::npos; at = content.find("\"B ", at))
    content.replace(at, 3, "\"C ");
  std::ofstream(files.c) << content;
  return files;
}

std::string readFile(const std::string &path) {
  std::ifstream stream(path);
  std::stringstream text;
  text << stream.rdbuf();
  return text.str();
}

bool has(const std::string &text, const char *name) {
  return text.find(std::string("\"") + name + "\"") != std::string::npos;
}

int sceneId(Engine &engine, const std::string &path) {
  return engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(path));
}

int sceneOfName(Engine &engine, const char *name) {
  const Entity entity = engine.find(name).id();
  return entity == -1 ? -2 : engine.getEntityManager().sceneOf(entity);
}

// What the editor does: the entities made are the scene's
GameEntity makeSceneEntity(Engine &engine, const char *name) {
  engine.getEntityManager().setCreatingRuntime(false);
  GameEntity entity = engine.create(name, Desc());
  engine.getEntityManager().setCreatingRuntime(true);
  return entity;
}

Entity activeCameraEntity(Engine &engine) {
  return engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera();
}

// Load A, then add B (and wait for both)
void openBoth(Engine &engine, testing::Steps &steps, const Files &files) {
  engine.loadScene(files.a);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "A to load", 300);
  steps.step(0, [&engine, files] { engine.loadSceneAdditive(files.b); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load", 300);
}

// An edit the history sees
void reparent(Engine &engine, const char *child, const char *parent) {
  engine.editing().beginCheckpoint();
  CHECK(engine.find(child).setParent(engine.find(parent)));
  engine.editing().endCheckpoint();
}
} // namespace

TEST_CASE(additive_scenes_load_and_membership) {
  const Files files = copies("additive_load");
  engine.loadScene(files.a);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "A to load", 300);
  steps.step(0, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
    CHECK_EQ(engine.activeScene(), files.a);
    CHECK(!engine.editing().isSceneDirty());
    engine.loadSceneAdditive(files.b);
    engine.loadSceneAdditive(files.b); // asked twice while waiting: once
    CHECK(engine.isLoadingScene());
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load", 300);
  steps.step(0, [&engine, files] {
    const std::vector<std::string> open = engine.loadedScenes();
    CHECK_EQ(open.size(), size_t(2));
    CHECK_EQ(open[0], files.a); // in the order they were opened
    CHECK_EQ(open[1], files.b);
    CHECK_EQ(engine.activeScene(), files.a);
    CHECK_EQ(engine.activeScene(), files.a); // keeps meaning the active scene
    const int a = sceneId(engine, files.a), b = sceneId(engine, files.b);
    CHECK(a != -1 && b != -1 && a != b);
    CHECK_EQ(sceneOfName(engine, "A Box"), a);
    CHECK_EQ(sceneOfName(engine, "A Child"), a);
    CHECK_EQ(sceneOfName(engine, "B Box"), b);
    CHECK_EQ(sceneOfName(engine, "B Wall"), b);
    CHECK(!engine.editing().isSceneDirty());
    // Both cameras are marked active in their files; the first scene's keeps the view
    CHECK_EQ(activeCameraEntity(engine), engine.find("A Camera").id());
    // The second file's collision layers are in effect
    CHECK(engine.physics().layers().indexOf("zz_additive_layer") != -1);

    // A file already open is not loaded again, not even spelled another way
    engine.loadSceneAdditive(std::filesystem::path(files.b).parent_path().string() + "/./b.json");
    engine.loadSceneAdditive(files.b);
  });
  steps.step(3, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK_EQ(engine.findAll("B Box").size(), size_t(1));

    // Made by the editor: the active scene's
    const int a = sceneId(engine, files.a), b = sceneId(engine, files.b);
    GameEntity first = makeSceneEntity(engine, "Made in A");
    CHECK_EQ(engine.getEntityManager().sceneOf(first.id()), a);
    CHECK(!first.isRuntime());
    CHECK(!engine.setActiveScene("nowhere.json"));
    CHECK(engine.setActiveScene(files.b));
    CHECK_EQ(engine.activeScene(), files.b);
    GameEntity second = makeSceneEntity(engine, "Made in B");
    CHECK_EQ(engine.getEntityManager().sceneOf(second.id()), b);
    // What the game makes is in none
    GameEntity runtime = engine.create("Game made", Desc());
    CHECK(runtime.isRuntime());
    CHECK_EQ(engine.getEntityManager().sceneOf(runtime.id()), -1);
    // A copy pasted goes to the active scene, children with it
    const std::string text = engine.getSceneSerializer().copyToJson(std::vector<Entity>{engine.find("A Parent").id()});
    engine.getEntityManager().setCreatingRuntime(false);
    const std::vector<Entity> pasted = engine.getSceneSerializer().pasteFromJson(text);
    engine.getEntityManager().setCreatingRuntime(true);
    CHECK_EQ(pasted.size(), size_t(2));
    for (Entity entity : pasted)
      CHECK_EQ(engine.getEntityManager().sceneOf(entity), b);
  });
}

TEST_CASE(additive_scenes_save_each_file_with_its_own) {
  const Files files = copies("additive_save");
  openBoth(engine, steps, files);
  steps.step(0, [&engine, files] {
    // Moving by parenting: A Box under B's wall goes to B, B Box under A's parent goes to A (and so do their children)
    CHECK(!engine.editing().isSceneDirty());
    reparent(engine, "A Box", "B Wall");
    CHECK(engine.editing().isSceneDirty());
    CHECK_EQ(engine.editing().dirtyScenes().size(), size_t(2)); // both files changed
    reparent(engine, "B Box", "A Parent");
    CHECK_EQ(sceneOfName(engine, "A Box"), sceneId(engine, files.b));
    CHECK_EQ(sceneOfName(engine, "B Box"), sceneId(engine, files.a));
    CHECK(engine.editing().saveAllScenes());
    CHECK(!engine.editing().isSceneDirty());
    CHECK(engine.editing().dirtyScenes().empty());
    const std::string a = readFile(files.a), b = readFile(files.b);
    CHECK(has(a, "A Camera") && has(a, "A Parent") && has(a, "A Child") && has(a, "B Box"));
    CHECK(!has(a, "A Box") && !has(a, "B Wall") && !has(a, "B Camera"));
    CHECK(has(b, "B Camera") && has(b, "B Wall") && has(b, "A Box"));
    CHECK(!has(b, "B Box") && !has(b, "A Parent") && !has(b, "A Camera"));

    // Only the scene that changed is dirty, and saving it alone cleans it
    engine.editing().beginCheckpoint();
    engine.find("B Wall").setPosition(glm::vec3(9, 9, 9));
    engine.editing().endCheckpoint();
    CHECK(engine.editing().isSceneDirty());
    CHECK(engine.editing().isSceneDirty(files.b));
    CHECK(!engine.editing().isSceneDirty(files.a));
    CHECK_EQ(engine.editing().dirtyScenes().size(), size_t(1));
    CHECK(engine.editing().saveOpenScene(files.b));
    CHECK(!engine.editing().isSceneDirty());

    // Save As on the active scene is that scene's; another open scene's file is refused
    CHECK(!engine.editing().saveScene(files.b));
    CHECK(engine.editing().saveScene(files.c));
    CHECK_EQ(engine.activeScene(), files.c);
    const std::vector<std::string> open = engine.loadedScenes();
    CHECK_EQ(open[0], files.c);
    CHECK(has(readFile(files.c), "A Parent") && !has(readFile(files.c), "B Wall"));
    CHECK(!engine.editing().isSceneDirty());
  });
}

TEST_CASE(additive_scenes_unload) {
  const Files files = copies("additive_unload");
  // B first, so its camera is the view; A joins and does not take it
  engine.loadScene(files.b);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load", 300);
  steps.step(0, [&engine, files] { engine.loadSceneAdditive(files.a); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "A to load", 300);
  steps.step(0, [&engine, files] {
    CHECK_EQ(activeCameraEntity(engine), engine.find("B Camera").id());
    const size_t before = engine.getEntityManager().entities().size();
    CHECK(engine.physics().layers().indexOf("zz_additive_layer") != -1);
    CHECK(!engine.unloadScene("nowhere.json"));
    CHECK(engine.unloadScene(files.b));
    CHECK_EQ(engine.getEntityManager().entities().size(), before); // takes effect at the end of the frame
  });
  steps.step(1, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
    CHECK_EQ(engine.activeScene(), files.a); // the active one moved off the scene that went
    CHECK_EQ(engine.find("B Box").id(), -1);
    CHECK_EQ(engine.find("B Camera").id(), -1);
    CHECK(engine.find("A Box").id() != -1);
    CHECK_EQ(engine.getEntityManager().entities().size(), size_t(4));
    // The view moved to the camera that is left
    CHECK_EQ(activeCameraEntity(engine), engine.find("A Camera").id());
    CHECK(engine.physics().layers().indexOf("zz_additive_layer") == -1); // its layers went with it
    CHECK(!engine.unloadScene(files.a));                                 // the only one stays
    engine.loadSceneAdditive(files.b);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load again", 300);
  steps.step(0, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK(engine.setActiveScene(files.b));
    // A parent and its children go together
    CHECK(engine.unloadScene(files.a));
  });
  steps.step(1, [&engine, files] {
    CHECK_EQ(engine.find("A Parent").id(), -1);
    CHECK_EQ(engine.find("A Child").id(), -1);
    CHECK_EQ(engine.activeScene(), files.b);
    CHECK_EQ(engine.getEntityManager().entities().size(), size_t(3));
  });
}

TEST_CASE(additive_scenes_load_scene_replaces_everything) {
  const Files files = copies("additive_replace");
  openBoth(engine, steps, files);
  steps.step(0, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    engine.loadScene(files.b);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load", 300);
  steps.step(0, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
    CHECK_EQ(engine.activeScene(), files.b);
    CHECK_EQ(engine.find("A Box").id(), -1);
    CHECK(engine.find("B Box").id() != -1);
    CHECK_EQ(engine.getEntityManager().entities().size(), size_t(3));
    CHECK(!engine.editing().isSceneDirty());
    // loadScene then loadSceneAdditive in one frame: in that order
    engine.loadScene(files.a);
    engine.loadSceneAdditive(files.b);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "both to load", 300);
  steps.step(0, [&engine, files] {
    const std::vector<std::string> open = engine.loadedScenes();
    CHECK_EQ(open.size(), size_t(2));
    CHECK(open.size() == 2 && open[0] == files.a && open[1] == files.b);
    // A new scene replaces them all too
    engine.editing().newScene();
  });
  steps.step(2, [&engine] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
    CHECK_EQ(engine.activeScene(), std::string());
    CHECK(!engine.editing().isSceneDirty());
    CHECK_EQ(engine.find("A Box").id(), -1);
  });
}

TEST_CASE(additive_scenes_play_stop_and_undo) {
  const Files files = copies("additive_play");
  openBoth(engine, steps, files);
  steps.step(0, [&engine, files] {
    CHECK(engine.setActiveScene(files.b));
    engine.editing().play();
  });
  steps.step(2, [&engine, files] {
    CHECK(engine.editing().playMode() == EngineEditing::PlayMode::Testing);
    // While testing: scenes change, entities move between them, the active one changes
    CHECK(engine.setActiveScene(files.a));
    CHECK(engine.find("B Box").setParent(engine.find("A Parent")));
    CHECK_EQ(sceneOfName(engine, "B Box"), sceneId(engine, files.a));
    engine.find("A Box").destroy();
    engine.loadSceneAdditive(files.c);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "C to load", 300);
  steps.step(0, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(3));
    CHECK(engine.find("C Box").id() != -1);
    engine.editing().stop(); // the test host resumes at once
  });
  steps.step(3, [&engine, files] {
    CHECK(engine.editing().playMode() == EngineEditing::PlayMode::Running);
    // Everything as at Play: the two scenes, the active one, who belongs to which
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK_EQ(engine.activeScene(), files.b);
    CHECK_EQ(engine.find("C Box").id(), -1);
    CHECK_EQ(sceneOfName(engine, "A Box"), sceneId(engine, files.a));
    CHECK_EQ(sceneOfName(engine, "B Box"), sceneId(engine, files.b));
    CHECK_EQ(sceneOfName(engine, "A Child"), sceneId(engine, files.a));
    CHECK(!engine.editing().isSceneDirty());

    // Undo and redo keep membership
    reparent(engine, "A Box", "B Wall");
    CHECK_EQ(sceneOfName(engine, "A Box"), sceneId(engine, files.b));
    CHECK(engine.setActiveScene(files.a)); // not an edit: undo leaves it
    engine.editing().undo();
  });
  steps.step(2, [&engine, files] {
    CHECK_EQ(sceneOfName(engine, "A Box"), sceneId(engine, files.a));
    CHECK_EQ(engine.activeScene(), files.a);
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK(!engine.editing().isSceneDirty()); // back to what is saved
    engine.editing().redo();
  });
  steps.step(2, [&engine, files] {
    CHECK_EQ(sceneOfName(engine, "A Box"), sceneId(engine, files.b));
    CHECK(engine.editing().isSceneDirty(files.a) && engine.editing().isSceneDirty(files.b));
    CHECK_EQ(engine.activeScene(), files.a);
  });
}

// The editor's side of it: the Scene Explorer and the menu bar draw with several scenes (set KEEP_TEST_SCREENSHOT
// to a .bmp path to look at them), and the commands behind the menus do their job. The dialogs, the right-click menu
// and the drags are ImGui interactions this does not drive.
TEST_CASE(additive_scenes_editor_commands) {
  const Files files = copies("additive_editor");
  openBoth(engine, steps, files);
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(0, [&engine, files] {
    engine.create("Game made", Desc()); // in no scene: listed apart
    if (std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.setWindowSize(1500, 900);
  });
  steps.step(6, [&engine] {
    if (const char *path = std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.captureScreenshot(path, 0.0f, false);
  });
  steps.step(3, [&editor] { editor.setSceneFilter("box"); }); // a search: a flat list that names the scene
  steps.step(3, [&editor] { editor.setSceneFilter(""); });

  // Save writes every scene with changes, not only the active one
  steps.step(0, [&engine, &editor, files] {
    engine.editing().beginCheckpoint();
    engine.find("A Box").setPosition(glm::vec3(7, 0, 0));
    engine.find("B Wall").setPosition(glm::vec3(8, 0, 0));
    engine.editing().endCheckpoint();
    CHECK_EQ(engine.editing().dirtyScenes().size(), size_t(2));
    editor.requestSave(engine);
    CHECK(!engine.editing().isSceneDirty());
    CHECK(readFile(files.b).find("8.0") != std::string::npos || readFile(files.b).find("8,") != std::string::npos);
    // Unloading a scene with unsaved changes asks first; a clean one just goes
    engine.editing().beginCheckpoint();
    engine.find("B Wall").setPosition(glm::vec3(9, 0, 0));
    engine.editing().endCheckpoint();
    editor.requestScene(engine, EditorUISystem::SceneAction::Kind::Unload, files.b);
    CHECK(editor.hasPendingSceneAction());
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
  });
  steps.step(2, [&engine, files] {
    // Answered "Unload without saving"
    engine.unloadScene(files.b);
  });
  steps.step(2, [&engine, &editor, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(1));
    // Add opens next to it, with nothing to ask
    editor.requestScene(engine, EditorUISystem::SceneAction::Kind::Add, files.b);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "B to load again", 300);
  steps.step(1, [&engine, files] {
    CHECK_EQ(engine.loadedScenes().size(), size_t(2));
    CHECK(!engine.editing().isSceneDirty());
    // Dragging an entity onto another scene's header
    CHECK(engine.editing().moveToScene(engine.find("A Child").id(), files.b));
    CHECK_EQ(sceneOfName(engine, "A Child"), sceneId(engine, files.b));
    CHECK(!engine.getComponentManager().has<Parent>(engine.find("A Child").id())); // detached from A Parent
    CHECK(engine.editing().moveToScene(engine.find("A Parent").id(), files.b));
    CHECK(!engine.editing().moveToScene(engine.find("A Parent").id(), "nowhere.json"));
    CHECK(!engine.editing().moveToScene(engine.find("Game made").id(), files.b)); // the game's own belong to no scene
  });
  steps.step(3, [&engine] { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false); });
}
