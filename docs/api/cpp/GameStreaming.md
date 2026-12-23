<!-- Written by tools/generate_api_docs.py from src/engine/gameStreaming.h: edit the comments there, not this file. -->

# GameStreaming

Declared in [`engine/gameStreaming.h`](../../../src/engine/gameStreaming.h).

The game API for streaming scenes by distance: the world that is streaming and its areas. Lua's `streaming` table is this class (see scripting/lua), reached from C++ as engine.streaming(). StreamingSystem does the work; this also starts and stops the world the active scene says it has.

### `load`, `unload`

Loads or unloads an area of the active scene (used for `script` areas)

```cpp
bool load(std::string_view scene);
bool unload(std::string_view scene);
```

### `start`

Streaming of scenes by distance (see streamingSystem.h and the README): a world file lists areas (scene files with a bounding box), and while it is on, the areas near the focus are loaded (as additive scenes, in the background, with no loading screen) and the far ones unloaded. `worldPath` is relative to assets/ like a scene path (worlds/demo.json). The focus is an entity, or the active camera when -1. False, with the reason in error() and in the log, when the file is not a valid world (the world that was streaming goes on). App::onSceneLoaded is not called for a streamed area (onAreaLoaded is its callback).

```cpp
bool start(std::string_view worldPath, Entity focus = -1);
```

### `stop`, `isActive`

Stops. What is loaded stays open as plain additive scenes; with `unloadAreas` the streamed areas that are loaded go (not the world's always scenes, and not the active scene)

```cpp
void stop(bool unloadAreas = false);
bool isActive() const;
```

### `setFocus`

Measures distances from this entity from now on (-1: the active camera)

```cpp
void setFocus(Entity focus);
```

### `areas`

The world's areas now: their scene, state, distance from the focus, bounds and distances; empty when not streaming

```cpp
std::vector<StreamingArea> areas() const;
```

### `error`

Why the last start failed ("" after one that worked)

```cpp
const std::string &error() const;
```

### `onAreaLoaded`, `onAreaUnloaded`

Calls `listener` with the area's scene when it finished loading (its entities are there), and when it is gone, in the frame it happened. Also for an area opened or closed by someone else. Lua: onAreaLoaded(scene) and onAreaUnloaded(scene) in the game script.

```cpp
void onAreaLoaded(std::function<void(const std::string &)> listener);
void onAreaUnloaded(std::function<void(const std::string &)> listener);
```
