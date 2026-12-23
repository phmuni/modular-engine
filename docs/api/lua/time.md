<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# time

Game time (what onUpdate's dt measures: it stands still while paused) and timers.

### `time.scale()`

The speed of time: 1 is normal, 0.5 slow motion, 0 stands still.

Returns `number`.

### `time.setScale(scale)`

Sets the speed of time: 1 is normal, 0.5 slow motion, 0 stands still.

| Argument | Type | |
| --- | --- | --- |
| `scale` | `number` |  |

### `time.isPaused()`

Whether the game is paused (like F7 and the pause menu).

Returns `boolean`.

### `time.setPaused(paused)`

Pauses or resumes the game.

| Argument | Type | |
| --- | --- | --- |
| `paused` | `boolean` |  |

### `time.elapsed()`

Seconds of game time since the game started.

Returns `number`.

### `time.delta()`

Seconds of game time this frame took (onUpdate's dt).

Returns `number`.

### `time.after(seconds, action)`

Calls a function once after some seconds of game time. From an entity script, the timer is cancelled when the entity goes.

| Argument | Type | |
| --- | --- | --- |
| `seconds` | `number` |  |
| `action` | `fun()` |  |

Returns `integer` handle For time.cancel.

### `time.every(seconds, action)`

Calls a function every so many seconds of game time. From an entity script, the timer is cancelled when the entity goes.

| Argument | Type | |
| --- | --- | --- |
| `seconds` | `number` |  |
| `action` | `fun()` |  |

Returns `integer` handle For time.cancel.

### `time.cancel(handle)`

Stops a timer (nothing for one that already ran).

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |
