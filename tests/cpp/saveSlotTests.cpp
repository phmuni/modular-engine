// Save games in slots (GameProgress, Engine::useSaveSlot) and the save ids scene entities carry (SaveId): destroyed
// scene entities stay gone in the slot, respawn brings back the ones marked so, per-entity state and slot values, and
// slot files on disk. Tests run deterministic, so slots live in memory unless a test points the save folder elsewhere.

#include "components/saveId.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/gameProgress.h"
#include "systems/saveData.h"
#include "systems/sceneSerializer.h"
#include "testing.h"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>

namespace {
const char *kScene = "../tests/fixtures/save_slot_scene.json";

// The scene's name in save slots: its path relative to the executable's folder
std::string sceneName() { return EngineConfig::relativePath(SceneSerializer::sceneKey(kScene)); }

void load(Engine &engine, testing::Steps &steps, const std::string &path = kScene) {
  steps.step(0, [&engine, path] { engine.loadScene(path); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
}

int countNamed(Engine &engine, const char *name) {
  int count = 0;
  for (Entity entity : engine.getEntityManager().entities())
    if (engine.entity(entity).name() == name)
      ++count;
  return count;
}

Entity withId(Engine &engine, const std::string &id) {
  for (Entity entity : engine.getEntityManager().entities())
    if (engine.entity(entity).saveId() == id)
      return entity;
  return -1;
}

std::string goblinId(Engine &engine, float x) {
  for (Entity entity : engine.getEntityManager().entities()) {
    GameEntity goblin = engine.entity(entity);
    if (goblin.name() == "Goblin" && goblin.position().x == x)
      return goblin.saveId();
  }
  return {};
}
} // namespace

static std::string firstLoadId;

TEST_CASE(save_ids_come_from_the_file_or_its_names) {
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK_EQ(engine.entity(engine.findEntity("Chest")).saveId(), std::string("chest001"));
    CHECK(engine.entity(engine.findEntity("Chest")).respawns() == false);
    CHECK(engine.entity(withId(engine, "goblin01")).respawns());
    // The two goblins the file gives no id get one each, different, 8 hex digits
    const std::string second = goblinId(engine, 3.0f), third = goblinId(engine, 4.0f);
    CHECK_EQ(second.size(), size_t(8));
    CHECK_EQ(third.size(), size_t(8));
    CHECK(second != third);
    CHECK(second != "goblin01");
    firstLoadId = second; // compared with the next load's
  });
  // Loading the same file again gives the same ids
  load(engine, steps);
  steps.step(1, [&engine] { CHECK_EQ(goblinId(engine, 3.0f), firstLoadId); });
}

TEST_CASE(save_slot_keeps_destroyed_entities_gone) {
  load(engine, steps);
  steps.step(1, [&engine] {
    // Without a slot nothing is recorded: a game that does not use slots reloads its scenes whole
    engine.destroyEntity(withId(engine, "chest001"));
    CHECK(!engine.progress().isDestroyed(sceneName(), "chest001"));
  });
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK_EQ(countNamed(engine, "Chest"), 1);
    CHECK(engine.useSaveSlot(1));
    CHECK_EQ(engine.progress().slot(), 1);
    engine.destroyEntity(engine.findEntity("Chest"));
    engine.destroyEntity(withId(engine, "goblin01"));
    engine.destroyEntity(withId(engine, "door0001")); // its child, the key, goes with it and is recorded too
    CHECK(engine.progress().isDestroyed(sceneName(), "chest001"));
    CHECK(engine.progress().isDestroyed(sceneName(), "key00001"));
  });
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK_EQ(countNamed(engine, "Chest"), 0);
    CHECK_EQ(countNamed(engine, "Goblin"), 2); // the other two are still there
    CHECK_EQ(countNamed(engine, "Door"), 0);
    CHECK_EQ(countNamed(engine, "Key"), 0);
    // A bonfire rest: the goblin that respawns is back after the next load, the chest is not
    engine.progress().respawn();
    CHECK(!engine.progress().isDestroyed(sceneName(), "goblin01"));
    CHECK(engine.progress().isDestroyed(sceneName(), "chest001"));
  });
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK_EQ(countNamed(engine, "Goblin"), 3);
    CHECK_EQ(countNamed(engine, "Chest"), 0);
    CHECK(engine.writeSave());
    // Another slot is another playthrough: the scene comes whole
    CHECK(engine.useSaveSlot(2));
    CHECK(!engine.progress().isDestroyed(sceneName(), "chest001"));
  });
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK_EQ(countNamed(engine, "Chest"), 1);
    // Back to slot 1 with the game running: what it destroyed leaves the open scene at once
    CHECK(engine.useSaveSlot(1));
    CHECK_EQ(countNamed(engine, "Chest"), 0);
    CHECK_EQ(countNamed(engine, "Door"), 0);
    // Only slot 1 was written (slot 2 never changed)
    const std::vector<SaveSlotInfo> slots = engine.progress().slots();
    CHECK_EQ(slots.size(), size_t(1));
    if (!slots.empty()) {
      CHECK_EQ(slots[0].slot, 1);
      CHECK_EQ(slots[0].scene, sceneName());
      CHECK(slots[0].savedAt > 1.7e9); // after 2023
    }
    // Deleting the slot in use starts it over
    CHECK(engine.progress().deleteSlot(1));
    CHECK(!engine.progress().isDestroyed(sceneName(), "chest001"));
    CHECK(engine.progress().slots().empty());
    CHECK(!engine.useSaveSlot(0));
  });
}

TEST_CASE(save_slot_keeps_entity_state_and_values) {
  load(engine, steps);
  steps.step(1, [&engine] {
    GameEntity door = engine.entity(engine.findEntity("Door"));
    CHECK(!door.setSavedState("open", true)); // no slot yet
    CHECK(engine.useSaveSlot(4));
    CHECK(door.setSavedState("open", true));
    CHECK(door.setSavedState("hits", nlohmann::json::array({1, 2})));
    GameEntity goblin = engine.entity(withId(engine, "goblin01"));
    CHECK(goblin.setSavedState("health", 30));
    CHECK(door.savedState("open") == true);
    CHECK(door.savedState("missing").is_null());
    door.setSavedState("hits", nullptr); // forgotten
    CHECK(door.savedState("hits").is_null());
    // What the game made has no save id, and no state
    GameEntity made = engine.create("Made", {});
    CHECK(made.saveId().empty());
    CHECK(!made.setSavedState("x", 1));

    engine.progress().set("souls", 1200);
    engine.progress().set("bonfire", "Firelink");
    CHECK(engine.progress().get("souls") == 1200);
    CHECK(engine.progress().has("bonfire"));
    engine.progress().set("bonfire", nullptr);
    CHECK(!engine.progress().has("bonfire"));
    CHECK(engine.writeSave());
  });
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK(engine.entity(engine.findEntity("Door")).savedState("open") == true);
    CHECK(engine.entity(withId(engine, "goblin01")).savedState("health") == 30);
    engine.progress().respawn(); // the goblin respawns: its state goes, the door's stays
    CHECK(engine.entity(withId(engine, "goblin01")).savedState("health").is_null());
    CHECK(engine.entity(engine.findEntity("Door")).savedState("open") == true);
    // Changes not written are thrown away by a reload (what Stop does); the written ones stay
    engine.progress().set("souls", 5);
    engine.progress().reload();
    CHECK(engine.progress().get("souls") == 1200);
    CHECK(engine.entity(withId(engine, "goblin01")).savedState("health") == 30);
  });
}

TEST_CASE(save_slot_files_on_disk) {
  const std::string folder = testing::tempDir("slots");
  engine.saveData().setFolder(folder);
  GameProgress &progress = engine.progress();
  CHECK(progress.slots().empty());
  CHECK(progress.useSlot(3));
  progress.set("souls", 42);
  progress.markDestroyed("scenes/a.json", "abc", false);
  progress.addPlayTime(12.5);
  CHECK(!std::filesystem::exists(folder + "/slot_3.json")); // nothing until written
  CHECK(progress.write("scenes/a.json"));
  CHECK(std::filesystem::exists(folder + "/slot_3.json"));
  CHECK(!std::filesystem::exists(folder + "/slot_3.json.tmp"));
  {
    std::ofstream(folder + "/slot_x.json") << "{}";              // not a slot's name
    std::ofstream(folder + "/slot_7.json") << "not json";        // unreadable: not listed
    std::ofstream(folder + "/slot_99999999999999.json") << "{}"; // a number too long: skipped, no exception
  }

  // What the next run of the game sees
  GameProgress next(engine.saveData());
  const std::vector<SaveSlotInfo> slots = next.slots();
  CHECK_EQ(slots.size(), size_t(1));
  if (!slots.empty()) {
    CHECK_EQ(slots[0].slot, 3);
    CHECK_EQ(slots[0].scene, std::string("scenes/a.json"));
    CHECK_NEAR(static_cast<float>(slots[0].playTime), 12.5f, 1e-4f);
  }
  CHECK(next.useSlot(3));
  CHECK(next.get("souls") == 42);
  CHECK(next.isDestroyed("scenes/a.json", "abc"));
  CHECK(!next.isDirty());
  // An unreadable slot starts empty and its file is kept aside
  CHECK(next.useSlot(7));
  CHECK(!next.has("souls"));
  CHECK(std::filesystem::exists(folder + "/slot_7.json.corrupt"));
  CHECK(next.deleteSlot(3));
  CHECK(!std::filesystem::exists(folder + "/slot_3.json"));
  CHECK(!next.deleteSlot(3)); // already gone
}

TEST_CASE(save_ids_are_written_with_the_scene) {
  const std::string folder = testing::tempDir("saveids");
  const std::string path = folder + "/scene.json";
  std::filesystem::copy_file(EngineConfig::resolvePath(kScene), path);
  load(engine, steps, path);
  steps.step(1, [&engine, path] {
    const std::string second = goblinId(engine, 3.0f);
    // What the editor makes gets an id when the scene is saved; a copy (paste, duplicate) is another entity
    engine.getEntityManager().setCreatingRuntime(false);
    GameEntity made = engine.create("Made", {});
    engine.getEntityManager().setCreatingRuntime(true);
    CHECK(made.saveId().empty());
    auto &serializer = engine.getSceneSerializer();
    const std::vector<Entity> pasted = serializer.pasteFromJson(serializer.copyToJson(withId(engine, "goblin01")));
    CHECK_EQ(pasted.size(), size_t(1));
    if (!pasted.empty()) {
      CHECK(engine.entity(pasted[0]).saveId().empty());
      CHECK(engine.entity(pasted[0]).respawns()); // keeps being one that respawns
    }
    CHECK(engine.saveScene(path));
    CHECK_EQ(made.saveId().size(), size_t(8));

    std::ifstream stream(path);
    const nlohmann::json file = nlohmann::json::parse(stream);
    std::set<std::string> ids;
    for (const nlohmann::json &entry : file["entities"]) {
      CHECK(entry.contains("id"));
      ids.insert(entry.value("id", std::string()));
    }
    CHECK_EQ(ids.size(), file["entities"].size()); // all different
    CHECK(ids.count("chest001") == 1);
    CHECK(ids.count(second) == 1); // the id given at load is the one written
    CHECK(!engine.isSceneDirty());
  });
}

TEST_CASE(save_slot_applies_at_play_and_stop_forgets_what_was_not_written) {
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK(engine.useSaveSlot(1));
    // Recorded in the slot without the entity going: the scene open now still has it
    engine.progress().markDestroyed(sceneName(), "door0001", false);
    CHECK(engine.writeSave());
    CHECK_EQ(countNamed(engine, "Door"), 1);
    engine.play(); // Play: what the slot says was destroyed leaves the scene
  });
  steps.step(2, [&engine] {
    CHECK(engine.isTesting());
    CHECK_EQ(countNamed(engine, "Door"), 0);
    CHECK_EQ(countNamed(engine, "Key"), 0); // with its child
    engine.destroyEntity(withId(engine, "goblin01"));
    CHECK(engine.progress().isDestroyed(sceneName(), "goblin01"));
    engine.stop(); // the test host resumes at once
  });
  steps.step(3, [&engine] {
    CHECK(!engine.isTesting());
    // The scene as it was at Play, and the slot as it was last written
    CHECK_EQ(countNamed(engine, "Door"), 1);
    CHECK_EQ(countNamed(engine, "Goblin"), 3);
    CHECK(!engine.progress().isDestroyed(sceneName(), "goblin01"));
    CHECK(engine.progress().isDestroyed(sceneName(), "door0001"));
  });
}

TEST_CASE(save_slot_switched_during_play_is_put_back_at_stop) {
  load(engine, steps);
  steps.step(1, [&engine] {
    CHECK(engine.useSaveSlot(1));
    engine.play();
  });
  steps.step(2, [&engine] {
    CHECK(engine.useSaveSlot(5));
    engine.stop();
  });
  steps.step(3, [&engine] { CHECK_EQ(engine.progress().slot(), 1); });
}

TEST_CASE(save_slot_autosaves_unless_switched_off) {
  const std::string folder = testing::tempDir("autosave");
  engine.saveData().setFolder(folder);
  load(engine, steps);
  steps.step(1, [&engine, folder] {
    CHECK(engine.autosave()); // on by default
    CHECK(engine.useSaveSlot(1));
    engine.destroyEntity(engine.findEntity("Chest"));
    CHECK(!std::filesystem::exists(folder + "/slot_1.json")); // not at once: about a second later
  });
  steps.step(70, [&engine, folder] {
    CHECK(std::filesystem::exists(folder + "/slot_1.json"));
    CHECK(!engine.progress().isDirty());
    // Off: only an explicit save writes, and switching slots drops what was not saved
    engine.setAutosave(false);
    CHECK(engine.useSaveSlot(2));
    engine.destroyEntity(engine.findEntity("Door"));
  });
  steps.step(70, [&engine, folder] {
    CHECK(!std::filesystem::exists(folder + "/slot_2.json"));
    CHECK(engine.useSaveSlot(1));
    CHECK(engine.useSaveSlot(2));
    CHECK(!engine.progress().isDestroyed(sceneName(), "door0001")); // dropped
    CHECK(engine.progress().slots().size() == 1);
    engine.destroyEntity(engine.findEntity("Door"));
    CHECK(engine.writeSave()); // a bonfire
    CHECK(std::filesystem::exists(folder + "/slot_2.json"));
  });
}
