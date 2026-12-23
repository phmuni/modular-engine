// The Assets panel: what a file is (from the folder it is in, at any depth) and what a kind shown alone lists.

#include "systems/editor/assetBrowser.h"
#include "testing.h"
#include <algorithm>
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
