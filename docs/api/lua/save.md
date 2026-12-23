<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# save

Progress and settings that stay between runs. Values are numbers, strings, booleans or tables of those, nested.

### `save.set(key, value)`

Sets a value (anything else is reported as an error and not saved).

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `value` | `number\|string\|boolean\|table` |  |

### `save.get(key, fallback)`

A saved value, or `fallback` when there is none.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `fallback` | `any` (optional) |  |

Returns `any`.

### `save.has(key)`

Whether a key has a value.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |

Returns `boolean`.

### `save.remove(key)`

Forgets a key.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |

### `save.write()`

Writes the saved data to disk, and the save slot in use (noting the active scene in it); returns whether it worked. Both are also written when the game closes, if they changed.

Returns `boolean`.

### `save.useSlot(slot)`

Picks save slot `slot` (1, 2, ...): one playthrough each, in its own file. A slot holds its own values (setSlotValue), the scene entities the game destroyed and the entities' state (Entity:setSavedState). Pick it before loading the level: with the game running the entities it says were destroyed leave the open scenes too, but those another slot destroyed do not come back. With autosave (setAutosave) the slot in use before is written first if it changed; without it, what it did not save is dropped. Until a slot is picked nothing is recorded: scenes load as their files have them. The save.set/get values belong to the whole game, not to slots.

| Argument | Type | |
| --- | --- | --- |
| `slot` | `integer` |  |

Returns `boolean`.

### `save.slot()`

The save slot in use, or nil before useSlot.

Returns `integer|nil`.

### SaveSlotInfo

| Field | Type | |
| --- | --- | --- |
| `slot` | `integer` |  |
| `scene` | `string` | the active scene when it was written |
| `savedAt` | `number` | when it was written, in seconds since 1970 (UTC) |
| `playTime` | `number` | seconds played in it |

### `save.slots()`

The save slots that exist, by number: for a Continue or Load menu.

Returns `SaveSlotInfo[]`.

### `save.deleteSlot(slot)`

Deletes a save slot's file; deleting the one in use starts its progress over.

| Argument | Type | |
| --- | --- | --- |
| `slot` | `integer` |  |

Returns `boolean`.

### `save.setSlotValue(key, value)`

Sets a value of the save slot in use (souls, the last bonfire, the player's place). nil forgets it.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `value` | `number\|string\|boolean\|table\|nil` |  |

### `save.slotValue(key, fallback)`

A value of the save slot in use, or `fallback`.

| Argument | Type | |
| --- | --- | --- |
| `key` | `string` |  |
| `fallback` | `any` (optional) |  |

Returns `any`.

### `save.respawn()`

Forgets the destruction and state of the entities that respawn (Entity.respawns), as resting at a bonfire does. Load the scene again to bring them back: save.respawn(); engine.loadScene(...).

### `save.setAutosave(enabled)`

Autosave (on by default): the save slot writes itself about a second after something in it changes, and when the game closes, as in Dark Souls. Off: only save.write() saves the slot (at bonfires, checkpoints); quitting or switching slots drops what was not saved. An editor Play session never autosaves.

| Argument | Type | |
| --- | --- | --- |
| `enabled` | `boolean` |  |

### `save.autosave()`

Whether the save slot saves itself (see setAutosave).

Returns `boolean`.

### `save.playTime()`

Seconds played in the save slot (real time while the game runs, not paused).

Returns `number`.
