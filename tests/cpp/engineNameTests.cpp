// What the engine wrote when it was called modular-engine is still read: file formats, scenes, save slots and the
// folder of the user's preferences.

#include "foundation/core/engine.h"
#include "foundation/core/engineName.h"
#include "systems/gameProgress.h"
#include "systems/saveData.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {
void put(const fs::path &file, const std::string &text) {
  fs::create_directories(file.parent_path());
  std::ofstream(file) << text;
}

std::string read(const fs::path &file) {
  std::ifstream stream(file);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
} // namespace

TEST_CASE(engine_name_formats_of_both_names_are_known) {
  CHECK(EngineName::isFormat("keep-scene", "scene"));
  CHECK(EngineName::isFormat("modular-engine-scene", "scene"));
  CHECK(!EngineName::isFormat("keep-material", "scene"));
  CHECK(!EngineName::isFormat("keep-scene2", "scene"));
  CHECK(!EngineName::isFormat("other-scene", "scene"));
  CHECK(!EngineName::isFormat("scene", "scene"));
  CHECK(!EngineName::isFormat("", "scene"));
}

TEST_CASE(engine_name_old_scene_and_save_slot_are_read) {
  const std::string folder = testing::tempDir("old_name");
  put(folder + "/old.json", R"({"format": "modular-engine-scene", "version": 4, "entities": [{"name": "FromOld",
    "components": {"Transform": {"position": [1, 2, 3]}}}]})");
  put(folder + "/slot_2.json", R"({"format": "modular-engine-save", "version": 1, "values": {"coins": 7}})");

  engine.saveData().setFolder(folder);
  CHECK_EQ(engine.progress().slots().size(), size_t(1));
  CHECK(engine.progress().useSlot(2));
  CHECK_NEAR(static_cast<float>(engine.progress().get("coins").get<double>()), 7.0f, 1e-6f);

  engine.loadScene(folder + "/old.json");
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the old scene", 120);
  steps.step(2, [&engine]() { CHECK(engine.find("FromOld").valid()); });
}

TEST_CASE(engine_name_old_preferences_are_copied_once) {
  const fs::path root = testing::tempDir("old_preferences");
  const fs::path old = root / "modular-engine" / "Game", current = root / "Keep" / "Game";
  put(old / "save.json", "{\"best\": 3}");
  put(old / "nested" / "slot_1.json", "{}");
  put(old / "cache" / "big.bin", "x");
  fs::create_directories(current);

  EngineName::adoptOldPreferences(current.generic_string() + "/"); // as SDL gives it
  CHECK_EQ(read(current / "save.json"), std::string("{\"best\": 3}"));
  CHECK(fs::exists(current / "nested" / "slot_1.json"));
  CHECK(!fs::exists(current / "cache"));
  CHECK(fs::exists(old / "save.json")); // the old folder is left alone

  // What the player has now is not replaced, and what they delete does not come back
  put(current / "save.json", "{\"best\": 9}");
  EngineName::adoptOldPreferences(current.generic_string() + "/");
  CHECK_EQ(read(current / "save.json"), std::string("{\"best\": 9}"));
  fs::remove(current / "save.json");
  fs::remove_all(current / "nested");
  EngineName::adoptOldPreferences(current.generic_string());
  CHECK(!fs::exists(current / "save.json"));

  // A copy cut short (no ".adopted" yet) is finished the next time, without replacing what is there
  const fs::path half = root / "Keep" / "Half";
  put(root / "modular-engine" / "Half" / "save.json", "old");
  put(root / "modular-engine" / "Half" / "slot_1.json", "whole");
  put(half / "save.json", "new");
  put(half / "slot_1.json.copying", "wh");
  EngineName::adoptOldPreferences(half.generic_string() + "/");
  CHECK_EQ(read(half / "save.json"), std::string("new"));
  CHECK_EQ(read(half / "slot_1.json"), std::string("whole"));
  CHECK(!fs::exists(half / "slot_1.json.copying"));

  // A file that cannot be copied (a folder is in its way) leaves the rest copied and the marker unwritten
  const fs::path blocked = root / "Keep" / "Blocked";
  put(root / "modular-engine" / "Blocked" / "a.json", "a");
  put(root / "modular-engine" / "Blocked" / "b.json", "b");
  put(blocked / "a.json.copying" / "x", "");
  EngineName::adoptOldPreferences(blocked.generic_string() + "/");
  CHECK_EQ(read(blocked / "b.json"), std::string("b"));
  CHECK(!fs::exists(blocked / ".adopted"));
  fs::remove_all(blocked / "a.json.copying");
  EngineName::adoptOldPreferences(blocked.generic_string() + "/");
  CHECK_EQ(read(blocked / "a.json"), std::string("a"));
  CHECK(fs::exists(blocked / ".adopted"));

  // No old folder: nothing happens
  const fs::path fresh = root / "Keep" / "Fresh";
  fs::create_directories(fresh);
  EngineName::adoptOldPreferences(fresh.generic_string() + "/");
  CHECK(fs::is_empty(fresh));
}
