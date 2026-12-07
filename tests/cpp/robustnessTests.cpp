// What a crash review found: files edited by hand with values of the wrong type, numbers a script passes, the editor's
// selection of an entity the game destroyed. Each must be refused or shrugged off, the engine going on.

#include "describe.h"
#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "systems/gameProgress.h"
#include "systems/inputSystem.h"
#include "systems/saveData.h"
#include "systems/stateSystem.h"
#include "testing.h"
#include <filesystem>
#include <fstream>

namespace {
std::string writeScene(const char *name, const std::string &text) {
  const std::string path = testing::tempDir("robust_scenes") + "/" + name;
  std::ofstream(path) << text;
  return path;
}
} // namespace

TEST_CASE(scene_file_with_a_format_of_the_wrong_type_is_refused) {
  GameEntity keep = engine.create("Keep", Desc("box"));
  engine.loadScene(writeScene("format.json", R"({"format": 5, "version": "2", "entities": []})"));
  steps.step(5, [&engine, keep]() {
    CHECK(keep.valid()); // the scene it could not read leaves the current one alone
    CHECK(engine.find("Keep").valid());
  });
}

TEST_CASE(scene_file_with_entries_of_the_wrong_type_loads_what_it_can) {
  const std::string path = writeScene("entries.json", R"({"format": "modular-engine-scene", "version": "two",
    "entities": [5, {"name": 7, "respawn": "yes", "components": 3},
                 {"name": "Ok", "components": {"Transform": {"position": [1, 2, 3]}}}]})");
  engine.loadScene(path);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene", 120);
  steps.step(2, [&engine]() {
    GameEntity ok = engine.find("Ok");
    CHECK(ok.valid());
    if (ok.valid())
      CHECK_NEAR(ok.position(), glm::vec3(1, 2, 3), 1e-4f);
  });
}

TEST_CASE(save_slot_with_values_of_the_wrong_type_is_listed_without_them) {
  const std::string folder = testing::tempDir("robust_slots");
  engine.saveData().setFolder(folder);
  std::ofstream(folder + "/slot_4.json") << R"({"format": "modular-engine-save", "scene": 1, "savedAt": "x", "playTime": []})";
  std::ofstream(folder + "/slot_5.json") << R"({"format": 3})"; // not a slot: skipped
  const std::vector<SaveSlotInfo> slots = engine.progress().slots();
  CHECK_EQ(slots.size(), size_t(1));
  if (!slots.empty()) {
    CHECK_EQ(slots[0].slot, 4);
    CHECK_EQ(slots[0].scene, std::string());
    CHECK_NEAR(static_cast<float>(slots[0].playTime), 0.0f, 1e-6f);
  }
}

TEST_CASE(mouse_buttons_past_the_known_ones_read_as_up) {
  InputSystem &input = engine.getSystemManager().getSystem<InputSystem>();
  for (int button : {-1, 6, 99, 1000000}) {
    CHECK(!input.isMouseButtonDown(static_cast<MouseButton>(button)));
    CHECK(!input.wasMouseButtonPressed(static_cast<MouseButton>(button)));
    CHECK(!input.wasMouseButtonReleased(static_cast<MouseButton>(button)));
  }
}

TEST_CASE(editor_selection_lets_go_of_an_entity_the_game_destroyed) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0));
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(2, [&engine, target]() {
    engine.getSystemManager().getSystem<EditorUISystem>().selectOnly(target.id());
    engine.destroyEntity(target.id());
  });
  steps.step(2, [&engine]() { CHECK_EQ(engine.getSystemManager().getSystem<EditorUISystem>().selectedEntity, -1); });
}
