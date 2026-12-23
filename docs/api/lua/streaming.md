<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# streaming

### StreamingArea

One area of the active scene.

| Field | Type | |
| --- | --- | --- |
| `scene` | `string` | The area's scene file path |
| `load` | `"always"\|"distance"\|"script"` | Load mode: with the scene, by distance from the focus, or via streaming.load/unload |
| `state` | `"unloaded"\|"loading"\|"loaded"\|"unloading"` |  |
| `distance` | `number` | From the focus to the area's box (0 inside it); -1 when there is no focus or no bounds |
| `min` | `vec3` |  |
| `max` | `vec3` |  |
| `loadDistance` | `number` |  |
| `unloadDistance` | `number` |  |

Area streaming for the active scene: a scene lists its areas (`areas` in the scene file, format version 3), each with a load mode:

- `"always"`: loaded with the scene (loading screen waits), never streamed out.
- `"distance"`: streamed in/out by distance from the scene's `focus` entity (or active camera) using its `bounds`

```
box (`engine.sceneBounds` measures one) and `loadDistance` / `unloadDistance`.
```

- `"script"`: never loaded by distance; only `streaming.load(area)` loads it and `streaming.unload(area)` (or its

```
owning entity being destroyed) unloads it.
```

The active scene, the scene the focus is in and, in the editor, an area with unsaved changes are never unloaded by distance. Nothing starts while the game is frozen in the editor. The game script gets `onAreaLoaded(scene)` and `onAreaUnloaded(scene)`.

### `streaming.start(world, focus)`

Starts streaming a legacy world file (relative to assets/), applying its areas to the current scene until the next scene switch. Distances are measured from `focus`, or from the camera without one. false when the file is not a valid world (streaming.error() says why; streaming already active goes on).

| Argument | Type | |
| --- | --- | --- |
| `world` | `string` |  |
| `focus` | `Entity` (optional) |  |

Returns `boolean`.

### `streaming.stop(unloadAreas)`

Stops distance streaming. Loaded areas stay open unless `unloadAreas` is true, in which case loaded `distance` areas unload (`always` areas and the active scene stay).

| Argument | Type | |
| --- | --- | --- |
| `unloadAreas` | `boolean` (optional) |  |

### `streaming.isActive()`

Whether area streaming is active for the current scene.

Returns `boolean`.

### `streaming.setFocus(focus)`

Measures distances from this entity from now on; nil goes back to the camera.

| Argument | Type | |
| --- | --- | --- |
| `focus` | `Entity` (optional) |  |

### `streaming.load(area)`

Loads a `script` area of the active scene. Returns false with a warning for `distance` or `always` areas (or unknown areas). When called from an entity's script, the area belongs to that entity and unloads automatically when the entity is destroyed; from the game script, C++ or `--script`, it is global until `streaming.unload` or a scene switch.

| Argument | Type | |
| --- | --- | --- |
| `area` | `string` | The area's scene path |

Returns `boolean`.

### `streaming.unload(area)`

Unloads a `script` area of the active scene. Returns false with a warning for `distance` or `always` areas (or if not loaded / is the active scene).

| Argument | Type | |
| --- | --- | --- |
| `area` | `string` | The area's scene path |

Returns `boolean`.

### `streaming.areas()`

The active scene's areas and where they stand now (empty when none).

Returns `StreamingArea[]`.

### `streaming.error()`

Why the last streaming start failed ("" after one that worked).

Returns `string`.
