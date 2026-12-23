# Saved data

Values that stay between runs, and save slots. Part of the [documentation](README.md).

A small key-value store keeps a game's progress (level reached, best score, unlocked items) and settings between runs.
It is a JSON file, `save.json`, in the user's preferences folder for the game (on macOS
`~/Library/Application Support/Keep/<game>/`; SDL picks the folder on each system). Name the game once at
start-up (`setGameName`; the Lua runner uses `project.json`'s `name`), because the folder follows the name. Changes are
kept in memory and written when the game quits and on `write()`; the file is replaced atomically (a temp file, then a
rename), so a crash cannot leave half of it. Runs with `--deterministic` keep the data in memory and never touch the
file, so regression tests stay repeatable.

```cpp
void setup(Engine& engine) override {
    engine.setGameName("MyGame");
    auto& save = engine.save().values();
    best = static_cast<int>(save.getNumber("bestScore", 0));
}

void onGameOver(Engine& engine) {
    auto& save = engine.save().values();
    if (score > best)
        save.set("bestScore", score);   // numbers, bools and strings
    save.set("player", nlohmann::json{{"level", 3}, {"items", {"key", "map"}}});   // structured, with systems/scene/saveData.h
    save.write();                        // now, not just when the game closes
}
```

`getNumber`, `getBool` and `getString` take a fallback for a missing key; `has`, `remove` and `clear` do what they say.
Structured values go through `setJson` / `getJson` (include `<nlohmann/json.hpp>` for those; `engine.h` does not pull
the JSON library in). In Lua:

```lua
game.best = save.get("bestScore", 0)               -- the default when nothing was saved yet
save.set("bestScore", 12)
save.set("player", { level = 3, items = { "key", "map" } })   -- tables, nested; 1..n tables are arrays
if save.has("player") then print(save.get("player").level) end
save.remove("player")
save.write()                                       -- now, not just when the game closes
```

Lua tables hold numbers, strings, booleans and other tables; anything else (functions, userdata) is refused with an
error in the log. Whole numbers come back as integers (`12`, not `12.0`). The engine keeps its own settings (the pause
player settings) under keys that start with `engine.`: avoid that prefix.

## Save slots

A game with playthroughs (Continue, Load, New Game) keeps each in a **save slot**: a file `slot_<n>.json` next to
`save.json`. A slot holds its own values, the scene entities the game destroyed, and the state the entities kept.
Until a slot is picked nothing is recorded, and scenes load as their files have them.

```lua
save.useSlot(1)                              -- before loading the level
save.setSlotValue("souls", 1200)             -- save.slotValue("souls", 0)
self:setSavedState("opened", true)           -- in an entity's script; read back with self:savedState("opened", false)
for _, info in ipairs(save.slots()) do       -- slot, scene, savedAt, playTime: for a Continue or Load menu
  print(info.slot, info.scene, info.playTime)
end
save.respawn(); engine.loadScene(save.slotValue("bonfire", "scenes/level.json"))   -- a bonfire rest
```

- **Ids.** Each entity of a scene file has a stable `"id"` (`entity.saveId`): from the file, or else made from its name
  and order. The editor writes one into every entity on the first Save of an older scene; copies get new ones.
  Entities the game creates while it runs have none, and slots do not track them.
- **Destroyed stays destroyed.** With a slot picked and the game running, destroying an entity (`entity:destroy()`) records it, and scenes
  loaded later come without it. An entity with **Respawn** (`"respawn": true`, `entity.respawns`) comes back after
  `save.respawn()` and the next load, its state forgotten.
- **Autosave** (on by default): the slot writes itself about a second after it changes and when the game quits.
  `save.setAutosave(false)` leaves it to `save.write()` (bonfires, checkpoints); quitting then drops what was not saved.
  An editor Play session never autosaves, and Stop puts the slot back as it was at Play.
- `save.deleteSlot(n)`, `save.slot()`, `save.playTime()` (seconds played in the slot). In C++: `engine.save()`
  ([`GameSave`](../src/engine/gameSave.h)), with `slots()` (`GameProgress`), and `GameEntity::setSavedState`. The `save.get` / `save.set` values belong to
  the whole game, not to slots.
