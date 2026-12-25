<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# input

Actions and axes (assets/input.json) and raw keys, named as SDL names them ("Space", "Left Shift").

### `input.axis(name)`

The strongest value of an axis's bindings.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `number`.

### `input.down(name)`

Whether an action is held down.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.pressed(name)`

Whether an action went down this frame.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.released(name)`

Whether an action was let go this frame.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.key(name)`

Whether a key is held down (false for a name SDL does not know).

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.keyPressed(name)`

Whether a key went down this frame.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.keyReleased(name)`

Whether a key came up this frame.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `input.mouse()`

The cursor's position in window pixels (top-left origin).

Returns `number` x, `number` y.

### `input.click(button)`

Whether a mouse button went down this frame.

| Argument | Type | |
| --- | --- | --- |
| `button` | `integer` (optional) | 1 left, 2 middle, 3 right. Defaults to 1 |

Returns `boolean`.

### `input.mouseReleased(button)`

Whether a mouse button came up this frame.

| Argument | Type | |
| --- | --- | --- |
| `button` | `integer` (optional) | 1 left, 2 middle, 3 right. Defaults to 1 |

Returns `boolean`.

### `input.mouseDown(button)`

Whether a mouse button is held down.

| Argument | Type | |
| --- | --- | --- |
| `button` | `integer` (optional) | 1 left, 2 middle, 3 right. Defaults to 1 |

Returns `boolean`.

### `input.wheel()`

How far the wheel turned this frame (positive: away from you).

Returns `number`.

### `input.mouseDelta()`

How far the mouse moved this frame, in pixels (zero while a menu has the input): for mouse-look, with the mouse captured so it never reaches the window's edge.

Returns `number` dx To the right, `number` dy Down.

### `input.captureMouse(captured)`

Captures the mouse (hidden, held in the window, delta keeps moving) for mouse-look, or frees it for clicking menus. The same switch as Settings' "Cursor lock" (Right Alt), so the editor and the player can still flip it; the pause menu frees it while open and puts back what you asked for after. The engine starts with it captured. While captured, the game UI and the editor get no mouse.

| Argument | Type | |
| --- | --- | --- |
| `captured` | `boolean` |  |

### `input.isMouseCaptured()`

Whether the mouse is captured.

Returns `boolean`.

### `input.showCursor(visible)`

Shows or hides the cursor while the mouse is free (a game that draws its own). It is shown anyway while the pause menu is open and the editor panels (F2) are.

| Argument | Type | |
| --- | --- | --- |
| `visible` | `boolean` |  |

### `input.isCursorVisible()`

Whether the cursor is meant to be shown.

Returns `boolean`.

### `input.startText(initial, maxLength)`

Starts text entry, e.g. a name: typed characters (and Backspace, UTF-8 aware) go to input.text() instead of the game. While it is on, keys and actions read as idle (W does not walk while a name is typed), except Backspace, Delete, Enter, Escape, Tab, the arrows, Home, End and the F keys, which input.keyPressed still sees (Enter to finish).

| Argument | Type | |
| --- | --- | --- |
| `initial` | `string` (optional) | The text to start from. Defaults to "" |
| `maxLength` | `integer` (optional) | Most characters allowed. Defaults to no limit |

### `input.stopText()`

Ends text entry; input.text() keeps what was typed until the next start.

### `input.isTextActive()`

Whether text entry is on.

Returns `boolean`.

### `input.text()`

The text typed so far, with Backspace applied.

Returns `string`.

### `input.setText(text)`

Replaces the text typed so far.

| Argument | Type | |
| --- | --- | --- |
| `text` | `string` |  |

### `input.typed()`

Only what was typed this frame, for a buffer of your own.

Returns `string`.

### `input.rumble(low, high, seconds)`

Rumbles the connected gamepads: `low` is the big motor (a deep rumble), `high` the small one (a buzz), 0 to 1 each, for some seconds of real time (a pause does not hold it). A new call replaces the one running.

| Argument | Type | |
| --- | --- | --- |
| `low` | `number` |  |
| `high` | `number` |  |
| `seconds` | `number` (optional) | Defaults to 0.2 |

Returns `boolean` taken Whether a gamepad that can rumble took it (false with none connected).

### `input.stopRumble()`

Stops the rumble.

### `input.simulateKey(name, down)`

Simulates a key going down (or up with `down = false`), for tests, demos and automation. It is pushed as an SDL event and read by the next frame like a real key press, so actions (`input.pressed`), `input.key`, the game UI and the editor's panels all react as they do to the keyboard. A key stays down until you simulate its release.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` | SDL's key name: "Space", "Left Shift", "A", "Escape" |
| `down` | `boolean` (optional) | Defaults to true |

### `input.simulateMouseButton(button, down)`

Simulates a mouse button going down or up, at the position the last input.simulateMouseMove left the cursor (for tests, demos and automation; the next frame reads it like a real click, so a UI button under the cursor is clicked).

| Argument | Type | |
| --- | --- | --- |
| `button` | `integer` (optional) | 1 left (the default), 2 middle, 3 right |
| `down` | `boolean` (optional) | Defaults to true |

### `input.simulateMouseMove(x, y)`

Simulates the mouse moving to a position in window pixels (for tests, demos and automation).

| Argument | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `y` | `number` |  |

### `input.simulateGamepad(name, value)`

Simulates a gamepad's button or axis (for tests, demos and automation; the next frame reads it like a real one). A gamepad counts as connected from the first call on, and a button stays down until it is set to 0.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` | As in a bindings file, without "gamepad:": "south", "start", "dpup", "leftx", "righttrigger" |
| `value` | `number` (optional) | 0 lets go of a button; an axis goes from -1 to 1. Defaults to 1 |

### `input.device()`

What the player used last, for the prompts of a HUD ("Press E" or "Press A"): a key, the mouse (a click or a movement) or a gamepad (a button, or a stick or trigger past half way).

Returns `"keyboard"|"mouse"|"gamepad"`.

### InputControl

A line of a Controls screen: something the player can choose a key or a button for.

| Field | Type | |
| --- | --- | --- |
| `id` | `string` | For input.rebind: an action's name; an axis has two, its name with "-" and with "+" |
| `label` | `string` | From the bindings file's "labels", else made from the name |
| `keyboard` | `string` | The key or mouse button it reads now ("" for none) |
| `gamepad` | `string` | The gamepad's button, named as on the one connected ("" for none) |

### `input.controls()`

What the player can choose keys and buttons for: the two ways of each axis with keys, then the actions. A menu's Controls screen needs none of this (docs/ui.md): it is for a screen of your own.

Returns `InputControl[]`.

### `input.rebind(control)`

Waits for the next key or button and gives it to a control, in place of the one it had on that device; the control that had it gets this one's. What is pressed meanwhile reaches neither the game nor a menu. Escape and Start give up, and so does a button on an axis, which takes keys only. The choice is saved.

| Argument | Type | |
| --- | --- | --- |
| `control` | `string` | The control's id |

Returns `boolean` found False if there is no such control.

### `input.rebinding()`

The id of the control waiting for its key, or nil.

Returns `string|nil`.

### `input.cancelRebind()`

Stops waiting, with nothing changed.

### `input.resetBindings()`

Puts every control back to the game's own keys and buttons.

### `input.label(name)`

What to press for an action or an axis, on what the player used last ("E", "A / D", "Left stick"); "" for a name that has nothing there. For prompts: `ui.text("hint", input.label("use") .. " to open")`.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `string`.

### `input.bindings(path)`

Loads actions, axes and their labels from a JSON file; false if it cannot be read.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

Returns `boolean`.
