<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# settings

The player's options, each by name: masterVolume, musicVolume, effectsVolume (0 to 1), resolution (a choice of window sizes, "1920 x 1080"), renderScale (0.5 to 2), dynamicResolution, targetFps (a choice: 30, 60, 90, 120, 144; dynamic resolution's), msaa (a choice: 0, 2, 4, 8), fxaa, taa, fsr, fsrSharpness (0 to 2), ssao, ssaoQuality (a choice: "low", "medium", "high"), ssaoMethod (a choice: "ssao", "gtao"), volumetricFog (a choice: "off", "low", "medium", "high"), ssr, ssrQuality (a choice: "low", "medium", "high"), ssrHalfResolution, lodBias (0 to 4; how soon far models take simplified meshes), occlusionCulling, fullscreen and vsync. Choices from the list are set by value or by their text (`settings.set("msaa", "MSAA 4x")`). What `set` applies is kept in the save data (the "engine.\*" keys), and the next run starts with it: it wins over project.json's defaults. The pause menu's document is built on these.

### `settings.names()`

Every setting's name.

Returns `string[]`.

### `settings.has(name)`

Whether there is a setting of that name.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `settings.get(name)`

The current value: a number, a boolean, or for a choice its value (nil for a name that is not a setting).

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `number|boolean|string|nil`.

### `settings.set(name, value)`

Applies a value and keeps it in the save data. A number is clamped and rounded to its step. False if the name is not a setting or the value does not fit.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `value` | `number\|boolean\|string` |  |

Returns `boolean`.

### `settings.step(name, direction)`

One step up (1) or down (-1): a number by its step (it stops at the ends), a choice to the next (around the ends), a boolean flips. Kept in the save data like `set`.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `direction` | `integer` (optional) | Defaults to 1 |

Returns `boolean`.

### `settings.choices(name)`

The texts of the choices of a list ("Off", "MSAA 2x"...), empty for a number or a boolean.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `string[]`.

### `settings.label(name)`

What to show for the current value: "MSAA 4x", "1920 x 1080", "75%", "On".

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `string`.

### `settings.enabled(name)`

Whether it matters now (FSR's sharpness while FSR is off or the scene is at full size, the window's size in fullscreen).

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `settings.kind(name)`

"number", "bool" or "choice".

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `string`.

### `settings.range(name)`

Min, max and step of a number (zeros for the others).

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `number` min, `number` max, `number` step.

### `settings.reset(name)`

Back to the game's default (project.json's, or the engine's) and out of the save data; with no name, all of them.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` (optional) |  |
