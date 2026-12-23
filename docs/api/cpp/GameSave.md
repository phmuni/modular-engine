<!-- Written by tools/generate_api_docs.py from src/engine/gameSave.h: edit the comments there, not this file. -->

# GameSave

Declared in [`engine/gameSave.h`](../../../src/engine/gameSave.h).

The game API for what stays between runs: the saved values and the numbered save slots with their autosave. Lua's `save` table is this class (see scripting/lua), reached from C++ as engine.save().

### `values`

Progress and settings that stay between runs, whatever the slot (see SaveData and Engine::setGameName)

```cpp
SaveData &values();
```

### `slots`

Save games (engine/gameProgress.h): one playthrough per numbered slot, with the slot's own values, the scene entities the game destroyed (recorded by GameEntity::destroy while the game runs; scenes loaded later come without them) and per-entity state (GameEntity::setSavedState). slots() is the slot in use. Until a game picks a slot nothing is recorded.

```cpp
GameProgress &slots();
```

### `useSlot`

Picks the slot (from 1) and reads it; with autosave the one in use is written first if it changed, without it its unsaved changes are dropped. With the game running, the entities the slot says were destroyed leave the open scenes too (pick the slot before loading the level: the ones another slot destroyed do not come back). False for a slot below 1.

```cpp
bool useSlot(int slot);
```

### `kAutosaveSeconds`, `setAutosave`, `autosave`

Autosave, on by default: the slot saves itself as in Dark Souls, written within kAutosaveSeconds (real time, while the game runs) of a change, and when the game quits. Off: only write() writes it (bonfires, checkpoints), and quitting or switching slots without saving loses what changed since. An editor test session (Play) never autosaves: Stop throws its progress away.

```cpp
static constexpr float kAutosaveSeconds = 1.0f;
void setAutosave(bool enabled);
bool autosave() const;
```

### `write`

Writes the saved data (save.json) and the slot in use, noting the active scene in the slot; true if both worked (no slot in use counts as worked)

```cpp
bool write();
```
