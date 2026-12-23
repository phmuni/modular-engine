// The Scene Explorer's rows: the Game layer, the scene with its Environment, entities and areas, a scene a script
// loaded, what the game created, and the flat list of a search. Each is pressed by its place in the tree, so a row that
// is missing or under another fails. Set KEEP_TEST_SCREENSHOT to a path without extension to look at them.

#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "systems/sceneSerializer.h"
#include "systems/stateSystem.h"
#include "testing.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <string>
#include <vector>

namespace {
using Path = std::vector<std::string>; // the rows from the list's window down to one

std::string writeScene(const std::string &path, const std::string &body) {
  std::ofstream(path) << "{\"format\":\"keep-scene\",\"version\":3," << body << "}";
  return path;
}

ImGuiWindow *listWindow() {
  ImGuiWindow *list = nullptr;
  for (ImGuiWindow *window : ImGui::GetCurrentContext()->Windows)
    if (std::strstr(window->Name, "/Hierarchy"))
      list = window;
  CHECK(list != nullptr);
  return list;
}

ImGuiID rowId(const Path &path) {
  ImGuiWindow *list = listWindow();
  ImGuiID id = list ? list->ID : 0;
  for (const std::string &row : path)
    id = ImHashStr(row.c_str(), 0, id);
  return id;
}

// Opens or closes a row of the tree, which ImGui does in the next frame, and checks that it did
void toggle(testing::Steps &steps, const std::function<Path()> &path, bool opens) {
  steps.step(1, [path] { ImGui::ActivateItemByID(rowId(path())); });
  steps.step(3, [path, opens] {
    ImGuiWindow *list = listWindow();
    if (list && list->StateStorage.GetInt(rowId(path()), -1) != (opens ? 1 : 0))
      testing::fail(__FILE__, __LINE__, path().back() + " was not " + (opens ? "opened" : "closed"));
  });
}

void screenshot(testing::Steps &steps, Engine &engine, const char *name) {
  if (const char *prefix = std::getenv("KEEP_TEST_SCREENSHOT")) {
    const std::string file = std::string(prefix) + name + ".bmp";
    steps.step(2, [&engine, file] { engine.captureScreenshot(file, 0.0f, false); });
    steps.step(3, [] {});
  }
}

int sceneId(Engine &engine, const std::string &path) {
  return engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(path));
}
} // namespace

TEST_CASE(scene_explorer_draws_every_kind_of_row_in_its_place) {
  const std::string dir = testing::tempDir("scene_explorer");
  const std::string entity = R"({"name":"%","components":{"Transform":{}}})";
  auto named = [entity](const char *name) { return std::string(entity).replace(entity.find('%'), 1, name); };
  const std::string game = writeScene(dir + "/game.json", "\"entities\":[" + named("Hero") + "]");
  const std::string loaded =
      writeScene(dir + "/loaded.json", "\"kind\":\"area\",\"entities\":[" + named("AreaProp") + "," +
                                           R"({"name":"AreaPart","components":{"Transform":{},"Parent":{"parent":0}}})" + "]");
  const std::string unloaded =
      writeScene(dir + "/unloaded.json", "\"kind\":\"area\",\"entities\":[" + named("Far") + "]");
  const std::string script = writeScene(
      dir + "/script.json", "\"entities\":[" + named("ScriptProp") + "," +
                                R"({"name":"ScriptPart","components":{"Transform":{},"Parent":{"parent":0}}})" + "]");
  const std::string level = writeScene(
      dir + "/level.json",
      "\"loadDistance\":20,\"unloadDistance\":40,\"areas\":[{\"scene\":\"" + loaded + "\",\"load\":\"always\"},{\"scene\":\"" + unloaded +
          "\",\"load\":\"distance\",\"bounds\":{\"min\":[5000,0,0],\"max\":[5001,1,1]}}],\"entities\":[" +
          R"({"name":"Sky","components":{"Transform":{},"Skybox":{}}},
             {"name":"Sun","components":{"Transform":{},"Light":{"type":"directional","castShadows":true}}},
             {"name":"Second sun","components":{"Transform":{},"Light":{"type":"directional","castShadows":true}}},
             {"name":"Eye","components":{"Transform":{"position":[0,0,5]},"Camera":{"active":true}}},
             {"name":"Lamp","components":{"Transform":{},"Light":{"type":"point"}}},)" +
          named("Table") + R"(,{"name":"Cup","components":{"Transform":{},"Parent":{"parent":5}}}])");

  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  CHECK(engine.loadGame(game));
  engine.loadScene(level);
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("AreaProp") != -1; },
              "the level and its area to load", 300);
  steps.step(0, [&engine, script] { engine.loadSceneAdditive(script); });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.findEntity("ScriptProp") != -1; },
              "the script's scene to load", 300);
  steps.step(0, [&engine] {
    const Entity made = engine.create("Made").id();
    engine.create("Made part").setParent(GameEntity(engine, made));
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.setWindowSize(1500, 1100); // in the tests' small window the list has no room, and ImGui skips it
  });
  steps.step(5, [] {});

  auto tree = [&engine](const char *name) { return "###tree" + std::to_string(engine.findEntity(name)); };
  auto scene = [&engine, level] {
    return std::string("Scene: level") + (engine.isSceneDirty(level) ? "  *" : "") + "###scene" +
           std::to_string(sceneId(engine, level));
  };
  const std::string loadedRow = "Area: loaded   always   [loaded]###area0";
  auto scriptRow = [&engine, script] {
    return "Area: script   script   [loaded]###dynArea" + std::to_string(sceneId(engine, script));
  };
  const std::string runningRow = "Running (1)###runningEntities";

  toggle(steps, [=] { return Path{scene(), loadedRow}; }, true); // the areas start closed
  toggle(steps, [=] { return Path{scene(), scriptRow()}; }, true);
  screenshot(steps, engine, "-tree");
  // The rows with children, from the inside out, each where it should be
  toggle(steps, [=] { return Path{scene(), loadedRow, "AreaProp" + tree("AreaProp")}; }, false);
  toggle(steps, [=] { return Path{scene(), loadedRow}; }, false);
  toggle(steps, [=] { return Path{scene(), scriptRow(), "ScriptProp" + tree("ScriptProp")}; }, false);
  toggle(steps, [=] { return Path{scene(), scriptRow()}; }, false);
  toggle(steps, [=] { return Path{scene(), "Table" + tree("Table")}; }, false);
  toggle(steps, [=] { return Path{scene(), "Environment##sceneEnv"}; }, false);
  toggle(steps, [=] { return Path{runningRow, "Made" + tree("Made")}; }, false);
  toggle(steps, [=] { return Path{runningRow}; }, false);
  toggle(steps, [=] { return Path{"Game  (game.json)###gameLayer"}; }, false);
  screenshot(steps, engine, "-closed");

  // A copy (Ctrl+D) is selected, and the list opens the way to it: its parent's row is made open, which a row that is
  // only open by default does not record
  steps.step(1, [&engine, &editor] {
    editor.selectOnly(engine.findEntity("Cup"));
    editor.duplicateSelected(engine, engine.getSystemManager(), engine.getComponentManager());
  });
  steps.step(3, [&engine, scene, tree, level] {
    CHECK(engine.isSceneDirty(level)); // its row now says so, and what was closed in it stays closed
    if (ImGuiWindow *list = listWindow()) {
      CHECK_EQ(list->StateStorage.GetInt(rowId({scene(), "Table" + tree("Table")}), -1), 1);
      CHECK_EQ(list->StateStorage.GetInt(rowId({scene(), "Environment##sceneEnv"}), -1), 0);
    }
  });

  // An area that is not loaded is a row of its own kind; choosing it lets go of the entities
  steps.step(1, [&editor, scene] {
    CHECK_EQ(editor.selection().size(), size_t(1));
    ImGui::ActivateItemByID(rowId({scene(), "   Area: unloaded   distance   [unloaded]###area1"}));
  });
  steps.step(3, [&editor] { CHECK(editor.selection().empty()); });

  // A search is a flat list: its rows are the window's own
  steps.step(0, [&editor] { editor.setSceneFilter("part"); });
  screenshot(steps, engine, "-search");
  steps.step(3, [&engine] { ImGui::ActivateItemByID(rowId({"##flat" + std::to_string(engine.findEntity("ScriptPart"))})); });
  steps.step(3, [&engine, &editor] {
    CHECK_EQ(editor.selection().size(), size_t(1));
    CHECK_EQ(editor.selectedEntity, engine.findEntity("ScriptPart"));
    editor.selectOnly(-1);
    editor.setSceneFilter("");
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}
