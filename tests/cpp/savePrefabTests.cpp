// Save as Prefab (the inspector's button and the Explorer's menu): a name suggested from the entity, the file written
// in assets/prefabs, and the entity linked to it as an instance (a part of another instance is written but not linked).

#include "components/prefabInstance.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/editorUISystem.h"
#include "testing.h"
#include <chrono>
#include <filesystem>
#include <string>

namespace {
EditorUISystem &editorOf(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }

// A name no other run uses, and its file gone afterwards
struct TempPrefab {
  std::string file;
  std::string path;
  explicit TempPrefab(const std::string &stem) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    file = stem + "_" + std::to_string(now) + ".json";
    path = EngineConfig::resolvePath(std::string(EditorUISystem::kPrefabFolder) + file);
  }
  ~TempPrefab() {
    std::error_code error;
    std::filesystem::remove(path, error);
  }
};
} // namespace

TEST_CASE(save_prefab_suggests_the_entity_name_and_links_it) {
  GameEntity post = engine.create("Lamp Post", Desc("box"));
  GameEntity bulb = engine.create("Bulb", Desc("box").at(0, 2, 0));
  CHECK(bulb.setParent(post));
  EditorUISystem &editor = editorOf(engine);

  editor.openSavePrefab(engine, post.id());
  CHECK_EQ(editor.savePrefabName(), std::string("Lamp_Post")); // spaces made file-friendly

  TempPrefab prefab("save_prefab_test");
  CHECK(editor.savePrefabAs(engine, post.id(), prefab.file));
  std::error_code error;
  CHECK(std::filesystem::exists(prefab.path, error));
  const PrefabInstance *instance = engine.tryGet<PrefabInstance>(post.id());
  CHECK(instance != nullptr);
  if (instance)
    CHECK(instance->path.find(prefab.file) != std::string::npos);

  // The bulb is a part of that instance now: saving it writes a prefab of its own, and leaves it a part
  TempPrefab part("save_prefab_part_test");
  CHECK(editor.savePrefabAs(engine, bulb.id(), part.file));
  CHECK(std::filesystem::exists(part.path, error));
  CHECK(engine.tryGet<PrefabInstance>(bulb.id()) == nullptr);
}

TEST_CASE(save_prefab_suggests_a_name_for_an_unnamed_entity) {
  const Entity unnamed = engine.getEntityManager().createEntity();
  EditorUISystem &editor = editorOf(engine);
  editor.openSavePrefab(engine, unnamed);
  CHECK_EQ(editor.savePrefabName(), std::string("Prefab"));
}

TEST_CASE(save_prefab_again_replaces_the_file_and_keeps_the_link) {
  GameEntity crate = engine.create("Crate", Desc("box"));
  EditorUISystem &editor = editorOf(engine);
  TempPrefab prefab("save_prefab_replace_test");
  CHECK(editor.savePrefabAs(engine, crate.id(), prefab.file));
  std::error_code error;
  const auto firstSize = std::filesystem::file_size(prefab.path, error);

  // A child added, then saved under the same name: the file holds it, and the crate is still an instance of it
  GameEntity lid = engine.create("Lid", Desc("box").at(0, 1, 0));
  CHECK(lid.setParent(crate));
  CHECK(editor.savePrefabAs(engine, crate.id(), prefab.file));
  CHECK(std::filesystem::file_size(prefab.path, error) > firstSize);
  const PrefabInstance *instance = engine.tryGet<PrefabInstance>(crate.id());
  CHECK(instance != nullptr);
  if (instance)
    CHECK(instance->path.find(prefab.file) != std::string::npos);
}
