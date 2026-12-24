// The Assets panel: what a file is (from the folder it is in, at any depth) and what a kind shown alone lists.

#include "editor/assetBrowser.h"
#include "testing.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace {
using Kind = AssetBrowser::Kind;

bool has(const std::vector<std::string> &paths, const std::string &path) {
  return std::find(paths.begin(), paths.end(), path) != paths.end();
}
} // namespace

// The nearest "scenes", "prefabs" or "animators" folder says what a .json is: a game's own folders count as the top
// ones
TEST_CASE(asset_browser_kind_from_the_nearest_folder) {
  CHECK(AssetBrowser::classify("scenes/a.json") == Kind::Scene);
  CHECK(AssetBrowser::classify("games/knight/scenes/character.json") == Kind::Scene);
  CHECK(AssetBrowser::classify("games/knight/scenes/streaming/area_a.json") == Kind::Scene);
  CHECK(AssetBrowser::classify("prefabs/coin.json") == Kind::Prefab);
  CHECK(AssetBrowser::classify("games/aliens/prefabs/alien.json") == Kind::Prefab);
  CHECK(AssetBrowser::classify("scenes/prefabs/door.json") == Kind::Prefab); // the nearest wins
  CHECK(AssetBrowser::classify("games/knight/animators/knight.json") == Kind::Animator);
  CHECK(AssetBrowser::classify("games/knight/game.json") == Kind::Other);
  CHECK(AssetBrowser::classify("prefabs/stone.mat.json") == Kind::Material); // a material wherever it is
  CHECK(AssetBrowser::classify("scenesx/a.json") == Kind::Other);            // a whole folder name, not a prefix
  CHECK(AssetBrowser::classify("scenes/notes.txt") == Kind::Other);
}

// A material inside a model is named by the model's path and its index there
TEST_CASE(asset_browser_names_the_materials_of_a_model) {
  const std::string path = AssetBrowser::modelMaterialPath("models/tree/oak_b.glb", 12);
  CHECK(AssetBrowser::classify(path) == Kind::Material);
  const auto material = AssetBrowser::modelMaterialOf(path);
  CHECK(material.has_value());
  CHECK_EQ(material->model, std::string("models/tree/oak_b.glb"));
  CHECK_EQ(material->index, 12);
  for (const char *other : {"models/oak.glb", "models/oak.glb#", "models/oak.glb#1a", "models/oak.glb#99999999999",
                            "sounds/a.wav#1", "materials/a#1.mat.json", "#1", ""})
    CHECK(!AssetBrowser::modelMaterialOf(other));
  CHECK(AssetBrowser::classify("materials/a#1.mat.json") == Kind::Material); // a file with the mark in its name
}

// An open model lists its materials below it, also in a search or a kind shown alone, until it is closed
TEST_CASE(asset_browser_open_model_lists_its_materials) {
  AssetBrowser browser;
  bool ready = false;
  int asked = 0;
  browser.modelMaterials = [&](const std::string &) -> std::optional<std::vector<AssetBrowser::MaterialName>> {
    ++asked;
    if (!ready)
      return std::nullopt;
    return std::vector<AssetBrowser::MaterialName>{{0, "bark"}, {2, "leaves"}};
  };
  const std::string oak = "models/tree/oak_b.glb";
  const std::vector<std::string> closed = browser.shownRows("models/tree", -1);
  CHECK_EQ(asked, 0); // no model is read before it is opened
  browser.setOpen(oak, true);
  CHECK(browser.shownRows("models/tree", -1) == closed); // still being read
  ready = true;
  const std::vector<std::string> open = browser.shownRows("models/tree", -1);
  CHECK_EQ(open.size(), closed.size() + 2);
  const auto at = std::find(open.begin(), open.end(), oak);
  CHECK(open.end() - at > 2);
  CHECK_EQ(at[1], oak + "#0");
  CHECK_EQ(at[2], oak + "#2");
  CHECK(has(browser.shownRows("", static_cast<int>(Kind::Model)), oak + "#2"));
  CHECK(has(browser.shownRows("", -1, "oak_b"), oak + "#2"));
  CHECK_EQ(asked, 2); // and read once
  browser.setOpen(oak, false);
  CHECK(browser.shownRows("models/tree", -1) == closed);
}

// A kind shown alone lists its files in the folder and every folder below it (no folders to click through); with no
// kind, a folder lists what is directly in it
TEST_CASE(asset_browser_kind_filter_looks_into_the_folders_below) {
  AssetBrowser browser;
  const std::vector<std::string> scenes = browser.shownRows("", static_cast<int>(Kind::Scene));
  CHECK(has(scenes, "games/knight/scenes/character.json"));
  CHECK(has(scenes, "scenes/dungeon.json"));
  CHECK(!has(scenes, "games"));
  CHECK(!has(scenes, "games/knight/game.json"));

  const std::vector<std::string> knight = browser.shownRows("games/knight", static_cast<int>(Kind::Scene));
  CHECK(has(knight, "games/knight/scenes/character.json"));
  CHECK(!has(knight, "scenes/dungeon.json"));                                  // outside the folder looked at
  CHECK(browser.shownRows("games/kn", static_cast<int>(Kind::Scene)).empty()); // a folder, not a name's start
  // A search still looks everywhere, whatever folder is open
  CHECK(has(browser.shownRows("games/knight", -1, "dungeon"), "scenes/dungeon.json"));

  const std::vector<std::string> top = browser.shownRows("", -1);
  CHECK(has(top, "games"));
  CHECK(!has(top, "games/knight/scenes/character.json"));
}
