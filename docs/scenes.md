# Scenes and streaming

Scene files, layers, and worlds loaded by distance. Part of the [documentation](README.md).

- [Scenes](#scenes)
- [Scene files](#scene-files)
- [Streaming](#streaming)

## Scenes

A scene file is JSON with one object per entity: its name and its components. Missing fields take the component's defaults, so files can be short and written by hand ([`examples/assets/scenes/playground.json`](../examples/assets/scenes/playground.json); [`point_shadows.json`](../examples/assets/scenes/point_shadows.json) shows two lights with cube-map shadows):

```json
{
  "format": "keep-scene",
  "version": 3,
  "entities": [
    {
      "name": "Red Box",
      "components": {
        "Transform": { "position": [-1.6, 0.25, 0.0], "rotation": [0.0, 25.0, 0.0] },
        "Model": { "path": "../assets/models/box/box.obj", "parts": [{ "part": 0, "color": [0.85, 0.2, 0.2] }] },
        "Collision": {}
      }
    }
  ]
}
```

```cpp
engine.editing().saveScene("../assets/scenes/level1.json");  // now
engine.loadScene("../assets/scenes/level2.json");  // reads its models in the background, then replaces every entity

// Called after a load: handles to the old entities are gone, so look up what the game needs again
void onSceneLoaded(Engine& engine, const std::string& path) override { /* ... */ }
```

A running game is made of three layers:

- **Game** (`game.json`, named by `project.json`'s `"game"`, or `engine.loadGameLayer(path)` / `Engine::loadGameLayer`): what the
  whole game keeps, such as the player, the camera, the HUD and the managers. It is loaded once, before the first scene,
  and `loadScene` leaves it alone; `engine.unloadGameLayer()` takes it away and `engine.gameLayerPath()` says which file it is.
- **Scene**: the place. `loadScene` replaces it, with its areas (see [Streaming](#streaming)). Its **Environment** (the Skybox, with
  the sky, fog and ambient light, and the sun) is the one used, not that of an area or of another scene open
  additively. Without a Skybox of its own, one the game created while running is used, else the Game layer's; the sky
  setters (`setSkyColor`, `setFog`...) then give the scene a sky of its own, a copy of that one, and leave the Game
  layer's alone.
- **Running**: what the game creates while it runs (see [Play and Stop](editor.md#play-and-stop)). It is never saved, and it goes with a scene
  switch and with Stop.

Stop in the editor puts all three back as they were at Play. Format 1 and 2 files load (the old `"world"` key is
converted into `areas`); saving writes version 4, keeping top-level keys the engine does not know.

Saved: `Transform`, `Model` (the file plus per-part color, textures, emission, metallic and roughness changes), `Light`, `Camera` (and which one is active), `Collision`, `ParticleEmitter`, `Trail`, `GravityLens`, `AudioSource`, `Skybox`, `Hidden` and the links of prefab instances (see [Hierarchy and prefabs](editor.md#hierarchy-and-prefabs)). Runtime state such as live particles is not. Game components are saved once registered; plain data only needs `to_json`/`from_json`:

```cpp
#include "systems/scene/sceneSerializer.h"

struct Health { float current = 100.0f; float max = 100.0f; };
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Health, current, max)

engine.getSceneSerializer().registerComponent<Health>("Health");
```

A component can instead be described by its fields, which gives it saving and a widget per field in the editor's
Properties panel, and puts it in "Add Component" (it needs a default constructor). Fields are `float`, `int`, `bool`,
`std::string`, `glm::vec2`, `glm::vec3` and `glm::vec4` (another type does not compile); a `vec3` named like a color gets
a color picker. In a scene file the component is a JSON object of its fields, and fields a file lacks keep their defaults:

```cpp
struct Player { float speed = 6.0f; float jumpSpeed = 6.5f; glm::vec3 tint{1.0f}; };

engine.registerComponent<Player>("Player")   // once, in setup: before the scenes that hold it
    .field("speed", &Player::speed)
    .field("jumpSpeed", &Player::jumpSpeed)
    .field("tint", &Player::tint);
```

Components with handles or links to systems use `SceneSerializer::registerComponent(key, save, load)` instead (see [`src/systems/scene/sceneSerializer.h`](../src/systems/scene/sceneSerializer.h)). In the debug UI (`F2`), the Settings panel saves and loads scenes and lists those in `assets/scenes` to switch with a click. `loadScene` reads the new scene's models on worker threads while the current one keeps running (`isLoadingScene()` tells when it is waiting), then switches at the end of a frame. Only uploading to the GPU stays on the main thread.

## Scene files

**File > Save** (`Ctrl` + `S`) saves everything that changed: the scene, its loaded areas and the Game layer. Right-click a
scene in the Scene Explorer to **Rename** it (also Enter) or **Duplicate** it (a copy under another name, which opens); on
an area, **Rename** or **Delete** (also the Delete key), which takes it out of the scene and unloads it, its file staying.
A rename changes the file's name, and the scenes, worlds and `project.json` files that name it follow; scripts that have the
old name are listed, not changed.

## Streaming

A game made of areas next to each other (a castle, a forest, a cave) does not need them all in memory: with streaming,
the areas near the player load while it plays, and the far ones unload, with no loading screen. Each area is a scene
file of its own, and the scene they belong to lists them in its `areas` (format version 3):

```json
{
  "format": "keep-scene", "version": 3,
  "focus": "Knight", "loadDistance": 30, "unloadDistance": 50,
  "areas": [
    { "scene": "games/knight/scenes/streaming/hub.json", "load": "always" },
    { "scene": "games/knight/scenes/streaming/area_a.json", "load": "distance",
      "bounds": { "min": [-15, -0.5, -60], "max": [15, 5, -20] } },
    { "scene": "games/knight/scenes/streaming/area_b.json", "load": "distance", "autoBounds": true, "margin": 2,
      "bounds": { "min": [-15, -0.5, -100], "max": [15, 5, -60] }, "loadDistance": 50, "unloadDistance": 70 },
    { "scene": "games/knight/scenes/vault.json", "load": "script" }
  ],
  "entities": [ ... ]
}
```

Each area has a **load mode**:

| `load` | Loads | Unloads |
|---|---|---|
| `always` | with the scene (the loading screen waits for it) | with the scene |
| `distance` | when the focus comes within `loadDistance` of its `bounds` | past `unloadDistance` |
| `script` | only on `streaming.load(area)` | on `streaming.unload(area)`, when the entity whose script loaded it goes, or with the scene |

Without `load`, an area with `bounds` is `distance` and one without is `always`; a `distance` area with no `bounds` is
treated as `script`, with a warning. Distances default to the scene's top-level ones; `unloadDistance` must be greater
than `loadDistance`: the gap keeps an area from loading and unloading as the player stands at its edge. `focus` names
the entity the distances are measured from (none, or a name no entity has, and the active camera is used). Paths are
like any scene's (relative to `assets/`).

**The active scene owns the areas.** When a scene becomes the active one (the game's first load, `loadScene`, the
editor's Open, `setActiveScene`, or restored by Stop), its areas start; the areas of the scene before go with it.
Additive scenes (`loadSceneAdditive`) keep their `areas`, but only the active scene's are used.

```lua
function onAreaLoaded(scene) print(scene .. " is there") end    -- game script: the area's entities exist
function onAreaUnloaded(scene) end

streaming.load("games/knight/scenes/vault.json")   -- a script area; from an entity's script it is that entity's
streaming.setFocus(engine.find("Knight"))          -- nil: back to the camera
for _, area in ipairs(streaming.areas()) do        -- scene, load, state, distance, min, max, distances
  print(area.scene, area.state)
end
```

```cpp
engine.streaming().load("games/knight/scenes/vault.json");   // and unloadArea: script areas only (false and a warning otherwise)
engine.streaming().setFocus(knight.id());
engine.streaming().onAreaLoaded([](const std::string &scene) { /* ... */ });
engine.streaming().onAreaUnloaded([](const std::string &scene) { /* ... */ });
for (const StreamingArea &area : engine.streaming().areas())
  ...
```

Each frame the distance from the focus to each `distance` area's box decides. An unloaded area within `loadDistance`
starts loading, the nearest first and at most one start per frame; a loaded one past `unloadDistance` unloads (the
farthest first, one a frame, not in a frame that started a load). States are `unloaded`, `loading`, `loaded` and
`unloading`.

- **Never half an area.** An area loads like `engine.loadSceneAdditive`: its file is read and parsed, and its models
  read, on worker threads; its entities are all made in one step at the end of a frame (and destroyed in one), so the
  game sees an area complete or not at all. A streamed load is not counted by `engine.isLoadingScene()` and does not
  show the loading screen, and `App::onSceneLoaded` is not called for it (`onAreaLoaded` is). At the scene's start the
  loading screen waits for the `always` areas and for the `distance` ones around the focus.
- **Never unloaded by distance:** the active scene, the scene the focus entity is in, and, with the editor open, a scene
  with unsaved changes (warned of once in the log).
- **Sky and sun come from the active scene.** The Environment (Skybox and the sun) of an area is not used; to change
  the light as the player walks in, give the area an `environment` (below).
- **While the editor has the game frozen** (editing, paused) streaming starts nothing; what was asked for finishes.
  Stop puts the scenes back as they were at Play.
- **Navigation:** with a navigation map built (`nav.build` over the whole place), the tiles under an area's bounds are
  made again after it loads or unloads, a few milliseconds a frame (a tile each frame at least). The map only covers what
  `nav.build` was given, so build it over the areas' extent.
- **Cost.** What a load takes on the main thread is making the entities (about 1 ms for 350 entities with models, bodies
  and 45 lights, in a release build; their physics bodies are made by the frame's physics step) plus what the first
  frame does to draw new models.

**Bounds.** An area with `"autoBounds": true` (the default for areas made in the editor) keeps its box at the scene's
content plus `margin` (2 by default) while the scene is loaded, and the file keeps that box, so the game never needs the
scene loaded to know where it is. Moving the box by hand turns auto bounds off; moving the box does not move the
content. From code, `engine.sceneBounds(path)` returns the box that holds an open scene's models (`{ min, max }`, nil
for a scene that is not open). Settings > Rendering > **Show streaming areas** draws each box colored by state (grey
unloaded, yellow loading, green loaded, orange unloading), and the performance overlay shows how many are loaded.

**Area environment.** An area can change the sky color, sky image (panorama and image-based lighting), ambient light,
fog, sun (with optional shadows when the scene has no sun of its own) and music while the focus (the camera, while
editing or without one) is inside its box. The change blends in over the last `blendDistance` before the box's faces
(smoothly, full inside), and where areas overlap the higher `priority` is mixed in last, over the others:

```json
{ "scene": "scenes/crypt.json", "load": "distance", "bounds": { "min": [0, -5, 0], "max": [20, 5, 30] },
  "environment": {
    "blendDistance": 4, "priority": 1,
    "skyColor": [0.02, 0.02, 0.03],
    "sky": { "path": "textures/skybox/crypt_sky.hdr", "intensity": 1.0, "rotation": 0.0 },
    "ambient": { "color": [0.4, 0.45, 0.6], "intensity": 0.15, "environmentIntensity": 0.3 },
    "fog": { "enabled": true, "mode": "exponential", "color": [0.1, 0.1, 0.12], "density": 0.04 },
    "sun": { "color": [1, 0.9, 0.8], "intensity": 0.2, "direction": [0.3, -1, 0.2], "shadows": true },
    "music": { "path": "sounds/crypt.ogg", "volume": 0.8, "fade": 2 }
  } }
```

Each group is optional, and what an area leaves out stays as the active scene has it. The music goes on the music stack
(see [Audio](audio.md)) and the one below comes back when the focus leaves. Limits: at most two skies at once (when three or more
overlap, the two strongest are blended); light bakes (lightmaps and light probe volumes) still use only the scene's sky;
volumetric fog is not changed by areas; SSR's fallback uses the blended sky automatically.

**Editing.** The Scene Explorer shows the open scene with its **Environment** and its **Areas (n)**: a loaded area lists
its entities, an unloaded one is greyed, with Load and Unload. Selecting a scene or an area shows its section in
Properties (Save, Save As, Unload; the area's load mode, distances, auto bounds and margin, and environment), and its
gizmo moves it: a scene's roots, or an area with its content (its box and its loaded scene together, both files
marked to save; Alt+drag moves the box alone, R resizes it; an unloaded area moves its box only). One undo step per drag. Right-click an area to Rename or Delete it (its
file stays). Opening an area's file on its own asks whether to open its scene instead or **Edit Area Alone**. A new area
stays in memory until its scene is saved.

**Loading without a hitch.** What a streamed area brings is spread over the next frames: its navigation tiles are built on
another thread, its cubemaps go in one per frame, its light probes are read in the background and its impostor images are
drawn a few rows per frame. Its entities are still created in one frame (about 4 ms for 1000 to 1400 of them).
`--deterministic` runs and scenes that replace the current one do everything at once.

**Teleport.** `entity:teleport(position, { rotation, wait })` (C++ `entity.teleport`) moves an entity somewhere else in the
world (a bonfire warp, a door, a respawn) with no speed left from a fall. While a world streams, the game holds until the
areas around the destination are loaded: the clock stops, the loading screen shows when it takes longer than its delay,
and `onTeleported` is called when it is over (`engine.isTeleporting()` until then). A scene switch or Stop cancels it.

**Older files.** Format 2 scenes, with a `"world"` file (`assets/worlds/*.json`, with `always` and `areas`) and
`"worldFocus"`, are converted on load; saving writes version 4. `streaming.start(world, focus)`
still reads a world file and applies its areas to the scene until the next scene switch, and
`streaming.stop(unloadAreas)` ends them.

[`examples/assets/games/knight/scenes/streaming.json`](../examples/assets/games/knight/scenes/streaming.json) is a small
example: a hub with the knight of the [animation example](animation.md#animation-layers), and four areas along a path (the `streaming/` folder next to
it). Run `./bin/engine scene ../examples/assets/games/knight/scenes/streaming.json` and walk the knight down the path
with WASD: the areas ahead appear and the ones behind go.
