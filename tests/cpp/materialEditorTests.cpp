// The Material section of the inspector draws a part on a material file, an entity's own copy of one, and a model
// file's own material, with a custom shader's values and texture pictures. Set KEEP_TEST_SCREENSHOT=/path.bmp to
// look at it by hand.

#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "systems/app/stateSystem.h"
#include "testing.h"
#include <cstdlib>
#include <fstream>

TEST_CASE(material_inspector_draws) {
  const std::string file = testing::tempDir("material_inspector") + "/stone.mat.json";
  std::ofstream(file)
      << R"({"shader":"shaders/examples/water.glsl","textures":{"diffuse":"../tests/fixtures/pbr/orm.png"},)"
         R"("roughness":0.6})";
  GameEntity shared = engine.create("Shared", Desc("box"));
  CHECK(shared.setMaterial(file));
  GameEntity own = engine.create("Own", Desc("box").at(3, 0, 0));
  CHECK(own.setMaterial(file));
  own.setRoughness(0.1f);
  GameEntity plain = engine.create("Plain", Desc("box").at(6, 0, 0));

  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  editor.selectedEntity = shared.id();
  steps.step(1, [&engine]() {
    if (std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.setWindowSize(1500, 1300);
  });
  steps.step(8, [&engine]() {
    if (const char *path = std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.captureScreenshot(path, 0.0f, false);
  });
  steps.step(3, [&editor, own]() { editor.selectedEntity = own.id(); });
  steps.step(3, [&editor, plain]() { editor.selectedEntity = plain.id(); });
  steps.step(3, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false); });
}

TEST_CASE(editor_asks_before_quitting_with_unsaved_changes) {
  const std::string scene = testing::tempDir("quit_prompt") + "/scene.json";
  std::ofstream(scene) << R"({"format":"keep-scene","version":4,"entities":[)"
                          R"({"name":"Child","components":{"Transform":{"position":[0,0,0]}}},)"
                          R"({"name":"Parent","components":{"Transform":{"position":[2,0,0]}}}]})";
  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(0, [&engine, &editor] {
    CHECK(!editor.askBeforeQuit(engine)); // nothing to lose: closes at once
    CHECK(!editor.quitPromptOpen());
    engine.editing().beginCheckpoint();
    CHECK(engine.find("Child").setParent(engine.find("Parent")));
    engine.editing().endCheckpoint();
    CHECK(engine.editing().isSceneDirty());
    Engine::setDeveloperTools(false);
    CHECK(!editor.askBeforeQuit(engine)); // a game for players just closes
    Engine::setDeveloperTools(true);
    CHECK(!editor.quitPromptOpen());
    CHECK(editor.askBeforeQuit(engine)); // stays open and asks
    CHECK(editor.quitPromptOpen());
  });
  steps.step(3, [&engine] { // the question is drawn
    if (const char *path = std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.captureScreenshot(path, 0.0f, false);
  });
  steps.step(3, [&engine, &editor] {
    CHECK(engine.editing().saveAllScenes());
    CHECK(!editor.askBeforeQuit(engine));
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}
