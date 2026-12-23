<div align="center">

<h1>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/keep-logo-dark.svg">
    <img src="docs/images/keep-logo-light.svg" alt="Keep" width="360">
  </picture>
</h1>

### Build worlds that stand.

**A complete 3D engine, built in C++.**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![C++](https://img.shields.io/badge/C%2B%2B-Modern-00599C?logo=c%2B%2B)](https://isocpp.org/)
[![CMake](https://img.shields.io/badge/CMake-3.14%2B-064F8C?logo=cmake)](https://cmake.org/)
[![OpenGL](https://img.shields.io/badge/OpenGL-Rendering-5586A4?logo=opengl)](https://www.opengl.org/)

Shape your world in the editor, bring it to life in Lua or C++, and export a game of your own.<br/>
Rendering, physics, animation, audio, navigation and UI come in the box. Open source, under the MIT License.

[Features](#features) · [Architecture](#architecture) · [Installation](#installation) · [Usage](#usage) · [Contributing](#contributing)

<br/>

<img src="docs/images/black-hole.png" alt="Black hole example: a lensed particle accretion disk" width="100%"/>

<sub>The black hole example: 86k particles on Keplerian orbits, bent by a point-mass gravitational lens.</sub>

</div>

---

## Documentation

- [Getting started](docs/getting-started.md), and a first game [in Lua](docs/first-game-lua.md) or [in C++](docs/first-game-cpp.md)
- [How a game is put together](docs/concepts.md)
- [API reference](docs/api/README.md), Lua and C++
- This page: each system in depth

## Table of Contents

- [Features](#features)
- [Architecture](#architecture)
- [Prerequisites](#prerequisites)
- [Installation](#installation)
- [Project Structure](#project-structure)
- [Building](#building)
- [Usage](#usage)
- [Technologies](#technologies)
- [Contributing](#contributing)
- [License](#license)

---

<a id="features"></a>

## Features

| Category                   | Description                                                                    |
| -------------------------- | ------------------------------------------------------------------------------ |
| **ECS Architecture**       | Sparse-set component pools: O(1) lookups, packed iteration, stable component addresses |
| **App Base Class**         | A game is one class with `setup()` and `update()` |
| **Generic Components**     | Any plain struct works as a component, with no base class |
| **OpenGL Rendering**       | A forward renderer on OpenGL 4.1, on macOS, Windows and Linux, with your own GLSL shaders where you want them |
| **Instanced Rendering**    | Models sharing mesh and material are drawn in one call, in the main and shadow passes |
| **Levels of Detail**       | Meshes of 1000 triangles or more get up to three simplified versions when they load (meshoptimizer, kept in the mesh cache), and each model is drawn with the coarsest one whose error is under about a pixel on screen, in every pass; skinned models too. `engine.setLodBias`, `Model::lod`; see Levels of detail |
| **Baked Lighting**         | A CPU path tracer bakes lightmaps (bounced light, direction, shadow masks) and light probe volumes from the static models; lights are Realtime, Mixed or Baked, and baked light follows flickering lights; see Baked lighting |
| **Screen-space Effects**   | Ambient occlusion (SSAO or GTAO), reflections on opaque and transparent surfaces, refraction, volumetric fog |
| **Antialiasing & Upscaling** | MSAA, FXAA, TAA with TAAU upscaling, FSR 1, dynamic resolution |
| **Terrain & Open Worlds**  | Terrain with sculpt, paint and scatter brushes, impostors and far models for distant objects |
| **Decals**                 | Pictures stuck on surfaces, animated models included, from the scene (`Decal`) or at run time (`engine.addDecal`) |
| **Frustum Culling**        | Models outside the camera are skipped using their mesh's bounding sphere       |
| **Occlusion Culling**      | Models completely hidden behind large opaque geometry (walls, floors, pillars) are skipped in the camera's passes via a conservative CPU depth buffer, without affecting shadows or probes; `engine.setOcclusionCulling`, `Model::occluder`, `Model::occludable`; see Occlusion culling |
| **PBR Material System**    | Per-submesh metallic-roughness materials (Cook-Torrance GGX) with base color, metallic-roughness, occlusion, normal, emission and height maps (parallax occlusion mapping); shared material files (`.mat.json`) with thumbnails, Make unique, Extract from glTF and texture sets matched by file name; see Material files |
| **Shader Graph**           | A node editor for surface shaders (`.shadergraph.json`): about 45 nodes, edits shown live in the scene, Export GLSL; see Shader graph |
| **Solid Color Fallback**   | A model without a texture is drawn in a plain color, so a prototype needs no art |
| **Resource Caching**       | Each texture is loaded once and shared through handles |
| **Shadow Mapping**         | Cascaded sun shadows that follow the camera (3 cascades out to 80 units) and cube-map shadows for up to 8 point/spot lights at a time (`Light::castShadows`; each frame the most important visible ones get them), re-rendered only when something within the light's range moves; hardware-filtered PCF |
| **Asset Loading**          | OBJ (Tiny_Obj) and glTF/GLB (tinygltf) with named parts, shared materials, background loading (`preloadModel`) and a binary mesh cache (`bin/cache/meshes`) |
| **Texture Streaming**      | Textures converted once to GPU-compressed BC1/BC3 (BC5 for normal maps) with mipmaps, cached in `bin/cache/textures`, and uploaded over several frames, smallest mip first |
| **Normal Maps**            | Tangent-space normal maps on OBJ and glTF models; tangents read from glTF or generated from UVs |
| **Skybox**                 | Equirectangular panorama (png/jpg/hdr) behind the scene: `withSkybox(path, intensity, rotation)`, plus the scene's fog and ambient light; saved in scene files, editable in the Properties panel |
| **HDR & Bloom**            | Lighting rendered in HDR, highlights rolled off instead of clipped, and bloom around emission and strong highlights (`F10`) |
| **glTF Materials**         | Base color tint, alpha modes (opaque, mask, blend), double-sided and unlit (`KHR_materials_unlit`) materials |
| **Camera System**          | Perspective camera with quaternion rotations, driven from code, Lua or the editor |
| **Camera Follow**          | A `CameraRig` component (or `camera.follow(entity, options)`) trails an entity from behind, with offset, look-ahead, smoothing and optional mouse / right-stick orbit; moved after physics so it does not jitter |
| **Tags**                   | Labels on entities (`addTag`, `engine.findTagged`), saved in scenes and prefabs and edited in the Properties panel |
| **Tweens & Coroutines**    | Animate position, rotation, scale or color (or a number) with easing curves in C++ and Lua; Lua also has `wait` inside coroutines (`engine.run`, `self:run`), all on game time |
| **Input System**           | Keyboard, mouse and gamepads (SDL3), named actions and axes with bindings in code or a JSON file, gamepad rumble, text entry, mouse capture for mouse-look |
| **Lighting System**        | Directional (up to 4), point, and spotlight types with intensity and cutoff controls, gamma-correct by default; clustered forward lighting handles up to 256 visible point/spot lights, each with a `range` (inverse-square-like falloff that is exactly 0 at the range); like Unity, Godot and Unreal a light is placed and aimed by its entity (its direction and offset are local, so a spot on a child entity turns with its parent) and has no ambient of its own |
| **Transparency & Sorting** | Transparent objects are drawn back to front, each with its own opacity |
| **Audio**                  | 3D positioned sounds following the camera, one-shots, streamed music with a priority stack and crossfades, volume buses, sounds muffled behind walls, reverb zones (miniaudio); effects pause with `F7` |
| **Game UI**                | Menus and HUD as RmlUi documents (HTML/CSS-like RML/RCSS) with data binding, transitions and animations; `F9` opens its debugger |
| **Pause Menu**             | A ready-made menu (Resume, Options, Quit) on `Escape`, a document of your project written on the generic `pause_menu` data model: `engine.ui().pauseMenu(true)`, or `ui.pauseMenu(true)` in Lua; the player's options are the `settings` service |
| **Menus & Screens**        | Any RmlUi document as a menu (`ui.menu(path, options)` / `engine.ui().menu(path, options)`): a stack where only the top one takes input, options for pausing, the cursor and `Escape`, buttons that reach the game with `action('name')`; the pause menu is one of them. A loading screen for slow scene loads (`ui.loadingScreen()`). New projects ship a main menu, Options, game over and loading screens |
| **Saved Data**             | A per-game key-value store for progress and settings in the user's preferences folder, written atomically: `engine.save().values()`, or `save.get` / `save.set` in Lua. Save slots with stable entity ids, destroyed entities that stay gone, respawn and autosave (`save.useSlot`); see Saved data |
| **Lua Scripting**          | Entity and game scripts with hot reload, the engine's API, and C++ functions handed to them (Lua 5.4, sol2) |
| **Project Launcher**       | Creates Lua, C++ or C++ + Lua projects, builds, plays and exports them, opens them in VS Code |
| **Skeletal Animation**     | glTF skins and clips (linear, step, cubic spline), crossfades, rigid parts following their nodes, animated shadows; state machines (JSON: states, blends, parameters, transitions) |
| **Physics**                | Jolt: static, dynamic and kinematic bodies (box, sphere, capsule, convex hull, mesh), a character controller that rides moving platforms, impulses, raycasts and contact events, collision layers with a matrix, interpolation between steps |
| **Joints**                 | Hinge, slider, fixed, distance and configurable (six degrees of freedom) joints with motors, limits, springs and break forces (`setJoint`, `onJointBroken`), edited with handles in the view; see Joints |
| **Navigation**             | A tiled navigation mesh (Recast and Detour) built from the physics world: bridges, floors above floors, stairs, ramps and ceilings, paths around obstacles (`engine.navigation().findPath`, `nav.path` in Lua), tiles rebuilt on demand (`rebuild`, `nav.rebuild`), links to jump, climb or drop over (`setNavLink`), drawn by the editor's "Show navigation" |
| **Play / Stop**            | Freeze the game, edit, Play from there and Stop back to the saved state, game components included (`Ctrl+P`) |
| **Hierarchy & Prefabs**    | Parent/child entities (`setParent`, `withParent`) and prefabs (`savePrefab`, `spawn`, nested prefabs), saved in scenes and edited in the editor |
| **Bone sockets & hitboxes** | Entities that follow a bone of an animated model (`attachTo`, `socket` in `create`, a Bone picker in the editor), swept weapon capsules that hit each target once per swing (`setHitbox`, `sweep`, drawn by "Show hitboxes"), per-part visibility (`setVisible(false, part)`) |
| **Spring Bones**           | Capes, hair and flags that swing (`SpringBones`, with sphere and capsule colliders) |
| **Lock-on**                | The follow camera keeps a target in view, switching by mouse flick or stick (`camera.lockOn`) |
| **Linked Prefabs**         | Instances remember their prefab file and follow it when it changes (in the editor or on disk), keeping what they changed themselves; Apply, Revert and Unpack in the Properties panel (undoing an Apply puts the prefab file back too) |
| **Asset Browser**          | The editor's Assets panel lists `assets/` by kind with a search box: drag models and prefabs into the view, scripts and sounds onto entities, double-click to open; files and folders dropped from the Finder or Explorer are copied into the project |
| **AI Assistants (MCP)**    | Development builds serve an MCP server on 127.0.0.1 so a coding assistant can read and edit the open scene, run Lua, play and stop and take screenshots; new projects ship its configuration and an `AGENTS.md`; see AI assistants and MCP |
| **Multi-select**           | Ctrl/Cmd+click, Shift+click ranges and a box in the view select several entities; the gizmo, Properties, duplicate, copy, paste and delete work on all of them |
| **Collisions**             | Axis-aligned boxes (`withCollision`, or fitted to the model with `withModelCollision`), queried by component pair (`forEachCollision<Bullet, Enemy>`) and by ray (`raycast<Enemy>`) |
| **Particle System**        | Advanced emitter with cone/sphere/box/ring shapes, attraction, and recycling   |
| **Trails**                 | A `Trail` component leaves a fading ribbon behind an edge that moves: a blade, a projectile, a dash |
| **Gravitational Lensing**  | `GravityLens` component bends particles behind it into primary and secondary images |
| **Performance Overlay**    | `F5` shows FPS, frame time, work time before the buffer swap and the worst frame |
| **Frame Profiler**         | CPU time per engine stage and GPU time per render pass, as a tree: the editor's Profiler panel (View menu), the F5 overlay, `engine.profile()` / `Engine::profile()` and `--benchmark --profile`; off unless one of them asks. See Profiling |
| **VSync & Pause**          | `F6` toggles vsync; `F7` pauses the simulation while the camera keeps moving |
| **Scenes**                 | JSON scene files (format 4) in three layers: the Game layer (player, camera, HUD; survives scene switches), the Scene (the place, with its environment and areas) and what the game creates while running; additive scenes (`loadSceneAdditive`); see Scenes |
| **Streaming**              | A scene's areas (scene files with bounds) load `always`, by `distance` from the player or by `script`, in the background with no loading screen (`streaming.load`, `onAreaLoaded`/`onAreaUnloaded`); each area can change the sky, ambient, fog, sun and music as the player walks in; what an area brings is spread over several frames; `teleport` waits for the areas at its destination (a bonfire warp); see Streaming |
| **Screenshots**            | `F12` (or `--screenshot`) saves the current frame as a BMP                     |
| **UI Integration**         | ImGui-based editor (`F2`) with click-to-select in the scene, move/rotate/scale gizmos (ImGuizmo), material inspector, light tweaks, entity hierarchy and a settings panel |
| **Behavior Tests**         | `tools/run_tests.py` runs Lua and C++ tests of the game API (entities, tags, timers, coroutines, tweens, camera, physics, navigation, saves, UI, input) in CI, headless under xvfb |
| **Regression Tests**       | `tools/regression.py` compares screenshots and frame times of every example and scene with references, on repeatable `--deterministic` runs |
| **Settings Panel**         | Every toggle with its key (`F1`–`F10`), time scale, camera FOV/speed, audio volumes, screenshots and render stats (draw calls, culled meshes, particles) |
| **Scene Management**       | Entities are created, composed from components and destroyed through one API, in C++ and Lua |

---

<a id="architecture"></a>

## Architecture

Keep is an **Entity-Component-System (ECS)** engine: components hold the data, systems hold the logic, and an entity is whatever components you give it.

```
┌────────────────────────────────────────────────────────┐
│                        Engine                          │
│  ┌─────────────┐  ┌──────────────┐  ┌───────────────┐  │
│  │  ECS Core   │  │   Renderer   │  │  Input/Window │  │
│  │  (Entities, │  │  (OpenGL,    │  │  (SDL3)       │  │
│  │  Components,│  │  Shaders,    │  │               │  │
│  │  Systems)   │  │  Shadows)    │  │               │  │
│  └─────────────┘  └──────────────┘  └───────────────┘  │
│  ┌─────────────┐  ┌──────────────┐  ┌───────────────┐  │
│  │  Resources  │  │  Scenes      │  │  Editor UI    │  │
│  │  (OBJ/glTF, │  │  (Lifecycle, │  │  (ImGui:      │  │
│  │  mesh and   │  │  JSON save/  │  │  inspector,   │  │
│  │  texture    │  │  load and    │  │  hierarchy,   │  │
│  │  caches)    │  │  switching)  │  │  settings)    │  │
│  └─────────────┘  └──────────────┘  └───────────────┘  │
│  ┌─────────────┐  ┌──────────────┐                     │
│  │  Audio      │  │  Game UI     │                     │
│  │  (miniaudio,│  │  (RmlUi:     │                     │
│  │  3D sound)  │  │  menus, HUD) │                     │
│  └─────────────┘  └──────────────┘                     │
└────────────────────────────────────────────────────────┘
```

### Directory Organization

| Directory   | Purpose                                             |
| ----------- | --------------------------------------------------- |
| `src/`      | Source and header files organized by engine module  |
| `external/` | Third-party dependencies and libraries              |
| `assets/`   | Game assets — models, shaders, sounds, scenes and game UI documents |

---

<a id="prerequisites"></a>

## Prerequisites

- **CMake** 3.14+
- **C++17 compiler**
- **OpenGL 4.1** graphics driver
- **Git**

---

<a id="installation"></a>

## Installation

**Clone the repository:**

```bash
git clone https://github.com/phmuni/keep.git
cd keep
```

Bundled dependencies (ImGui, glad, stb_image, Tiny_Obj, tinygltf) live in `external/`. SDL3, GLM, nlohmann/json, miniaudio, RmlUi and FreeType are fetched automatically by CPM at configure time (internet required on first build).

---

<a id="project-structure"></a>

## Project Structure

```
keep/
├── src/                        # Source and header files
│   ├── foundation/             # What everything uses: ECS, config, logger, profiler, worker threads
│   ├── components/             # ECS component definitions and their JSON form for scene files
│   ├── rendering/              # Renderer and resources: meshes, materials, texture conversion and streaming
│   ├── systems/                # ECS systems by area: animation, app, audio, physics, render, scene, ui
│   ├── engine/                 # Engine and the API games use: entities, camera, time, tweens, UI, menus, settings
│   ├── scripting/              # Lua scripts, and the bindings in lua/
│   ├── editor/                 # The editor (F2)
│   └── mcp/                    # The editor's MCP server
├── examples/                   # Example apps: Space Aliens (a few lines that start its Lua game), Black Hole, Stress, a model viewer and a scene browser
├── cmake/                      # CPM package manager script
├── external/                   # Bundled third-party dependencies
├── assets/                     # Models, shaders, sounds, scenes (JSON) and game UI (RML/RCSS)
├── tests/                      # Behavior tests: Lua scripts (lua/), C++ cases (cpp/), fixtures; tests/regression/ is local
├── tools/                      # Python tools: regression.py, run_tests.py, packaging, API checks
├── bin/                        # Compiled binaries
├── build/                      # CMake build output
└── CMakeLists.txt              # Build configuration
```

---

<a id="building"></a>

## Building

**1. Generate build files:**

```bash
cmake -S . -B build                              # Release (default)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug     # Debug, without optimizations
```

**2. Compile the engine:**

```bash
cmake --build build
```

**3. Run:**

```bash
./bin/engine              # opens in the editor (Play, Ctrl+P, starts the game; --play starts it at once): Space Aliens (a Lua game, examples/assets/games/aliens/)
./bin/engine blackhole    # Black hole
./bin/engine stress       # 2500 lit, shadowed boxes (for benchmarking)
./bin/engine view path/to/model.glb   # any OBJ or glTF/GLB, framed automatically
./bin/engine scene [file.json]        # scene files in examples/assets and assets/scenes; [ and ] switch between them
```

In Space Aliens a chase camera follows the ship: `W` `A` `S` `D` or the arrows (or a gamepad's left stick) fly up, down and sideways, `Space` fires, `Esc` pauses, and four waves of aliens fly in from the far end into formations, shoot at the ship and dive at it.

**Space Aliens is the reference for making a game with the engine**, and it is written the way a new game is: in Lua, with no C++ of its own (`examples/spaceAliens.h` only loads the scene and starts the game script, as the Lua runner does). Everything is in [`examples/assets/games/aliens/`](examples/assets/games/aliens/):

| File | What it shows |
| --- | --- |
| [`scene.json`](examples/assets/games/aliens/scene.json) | The scene file: camera, sky, three directional lights, a particle starfield, the ship and the reticle (an entity with four children), and the collision layers that keep aliens and shots from hitting each other |
| [`scripts/game.lua`](examples/assets/games/aliens/scripts/game.lua) | The game script: formations, waves as a coroutine (`engine.run`, `wait`), dives and enemy fire, score and lives, the menus (`ui.menu`, `ui.pauseMenu`, `onMenuAction`), the HUD, saved best score (`save`), sounds and music |
| [`scripts/ship.lua`](examples/assets/games/aliens/scripts/ship.lua), [`alien.lua`](examples/assets/games/aliens/scripts/alien.lua), [`shot.lua`](examples/assets/games/aliens/scripts/shot.lua), [`explosion.lua`](examples/assets/games/aliens/scripts/explosion.lua), [`camera.lua`](examples/assets/games/aliens/scripts/camera.lua) | Entity scripts with `properties` (tunable in the editor's Properties panel), input actions and axes, tweens (`tween.value` flies an alien into its slot), collision events (`onOverlap`), ray tests against collision boxes (`physics.raycastBoxes`) and `camera.lookAt` (with an `up` that banks the chase camera with the ship) |
| [`prefabs/`](examples/assets/games/aliens/prefabs/) | The alien, the two kinds of shot and the explosion (one prefab for every color and size: its emitter is set from Lua and burst), spawned with `engine.spawn` |
| [`ui/`](examples/assets/games/aliens/ui/) | The HUD (a data model made with `ui.model`: `{{ score }}`, `data-class-*`) and the main menu, pause menu, Options and game over documents, built on the generic menu data model |
| [`input.json`](examples/assets/games/aliens/input.json) | The actions and axes, for keys and a gamepad |

[`tools/smoke/aliens.lua`](tools/smoke/aliens.lua) plays it from the main menu to the game over screen, and [`tests/lua/aliens.lua`](tests/lua/aliens.lua) tests its rules.

In the black hole example and the model viewer the camera orbits on its own: `←` `→` orbit, `↑` `↓` change the elevation and `W` `S` zoom.

**Controls (all examples):**

| Key | Action |
| --- | --- |
| `F1` | Wireframe |
| `F2` | Debug UI (scene explorer, properties, settings), docked at the sides so the middle of the view stays free; it gives the cursor back, and the cursor lock returns when it closes |
| `F3` | Shadows |
| `F4` | Free camera up/down: with the free camera on, `Q` (up) and `E` (down) also move it vertically |
| `F5` | Performance overlay |
| `F6` | VSync |
| `F7` | Pause the simulation |
| `F8` | Gamma-correct lighting |
| `F9` | Game UI (RmlUi) debugger |
| `F10` | Bloom |
| `F12` | Screenshot (`bin/screenshot.bmp`) |
| `Escape` | The pause menu, in games that enable it |
| `Right Alt` / `Right Option` | Cursor lock |
| Hold the right mouse button in the view | Editor camera, while editing (**Edit**): the mouse looks, `W` `A` `S` `D` fly (`Q` up, `E` or `Ctrl` down, `Shift` faster, the wheel changes the speed). The game gets none of it, and `W` `E` `R` `T` keep their gizmo meaning off the button. With the free camera on (Settings) it works in any mode |
| `W` `A` `S` `D`, `Q` up, `E` down, `Shift` faster + mouse | Free camera with the cursor locked (`Right Alt`), when it is on in Settings or while editing |
| `Tab` | Editor: hide or show every panel; the editor stays on (selecting, the gizmo, the camera). Settings > Interface has the UI scale (75 % to 200 %, automatic from the display by default, kept in `imgui.ini`) |
| Left click in the scene | Editor: select the model under the cursor (empty space clears the selection; debug UI shown, cursor unlocked) |
| `Ctrl` + `P` | Editor: freeze the game to edit the scene, Play from there, Stop to put the scene back (also the bar at the top) |
| `Ctrl` + `Z` / `Ctrl` + `Shift` + `Z` or `Ctrl` + `Y` | Editor: undo / redo the last scene edit (also the Undo and Redo buttons in the bar at the top) |
| `W` / `E` / `R` / `T` | Editor gizmo on the selected entity: move / rotate / scale / resize (cursor unlocked; `Ctrl` snaps; **Resize** puts a handle on each face, and dragging one moves that face alone; **Solid** in the Properties panel stops it where its triangles touch another model's, and it slides along; **Align to surface** makes the move gizmo place it on the surface under the cursor, tilted to its slope) |

To save a frame without a window manager screenshot, pass `--screenshot <file.bmp> [seconds]`; the engine waits that long (3 seconds by default), saves the frame and exits:

```bash
./bin/engine blackhole --screenshot black-hole.bmp 4
```

| Space Aliens | Black Hole |
| --- | --- |
| <img src="docs/images/space-aliens.png" alt="Space Aliens example"/> | <img src="docs/images/black-hole.png" alt="Black hole example"/> |

To turn what an example builds into a scene file, pass `--save-scene <file.json> [seconds]`; the engine runs that long (0 by default), saves and exits:

```bash
./bin/engine blackhole --save-scene ../examples/assets/scenes/black_hole.json 0.5
```

### Regression tests

`tools/regression.py` runs every example and scene with `--deterministic` (fixed 1/60 s frames, seeded randomness, scene switches and texture uploads that do not depend on background threads), so a build renders the same pixels every time. It compares a screenshot of each with a reference PNG and a short benchmark with a stored baseline, and fails on changed pixels, warnings in the log, or frames more than 20 % slower:

```bash
python3 tools/regression.py --update   # record references and baselines from a build you trust
python3 tools/regression.py            # after a change: exit code 1 on a regression
python3 tools/regression.py --only aliens --images-only
```

References and baselines describe this machine's GPU, speed and build type, so they live in `tests/regression/` and are not committed; changed screenshots and diff images (changes in red) go to `tests/regression/out/`. Python's standard library is enough.

### Behavior tests

`tests/` holds tests of the game API itself (entity handles, `engine.create`, prefabs, tags, timers, `wait`, tweens, the camera rig, physics, navigation, saved data, UI helpers, text and mouse input). Each one is a start of `bin/engine_tests`, which opens a window, runs the test on fixed 1/60 s frames (`--deterministic`) and exits non-zero when a check fails or the test hangs. Lua tests are scripts in `tests/lua`; C++ tests are `TEST_CASE`s in `tests/cpp` that drive `Engine` through the same facades.

```bash
cmake -B build -DKEEP_BUILD_TESTS=ON && cmake --build build --target engine_tests
python3 tools/run_tests.py                 # all of them, in parallel (the CPU count, at most 8): exit code 1 if any fails, failures print their output
python3 tools/run_tests.py tags camera     # only tests whose name contains one of these words
python3 tools/run_tests.py -j 1 -v         # one at a time, with the output of passing tests too
./bin/engine_tests ../tests/lua/tags.lua   # one Lua test; ./bin/engine_tests --list names the C++ ones
```

CI also runs them built with AddressSanitizer and UndefinedBehaviorSanitizer, which fail a test that touches freed memory or overflows. The same on macOS or Linux, in a folder of its own:

```bash
cmake -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DKEEP_SANITIZERS=ON -DKEEP_BUILD_TESTS=ON -DKEEP_BIN_DIR="$PWD/build-asan"
cmake --build build-asan -j 8 --target engine_tests
python3 tools/run_tests.py --binary build-asan/engine_tests --timeout 240
```

They need a window with OpenGL 4.1, but not a GPU: on Linux without a screen, install `xvfb` and Mesa's software driver (`libgl1-mesa-dri`) and run `xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/run_tests.py`, as CI does. On Windows, CI puts Mesa's `opengl32.dll` and `libgallium_wgl.dll` (llvmpipe, from pal1000/mesa-dist-win) next to `bin/engine_tests.exe` and sets `GALLIUM_DRIVER=llvmpipe`; you can do the same on a machine without a GPU. The engine's systems all start together with the window and the GL context, so there is no logic-only mode; a small window and software rendering keep the whole suite under a few minutes. Tests keep the save data in memory or in a temporary folder, never in the real save folder.

The C++ code is formatted by clang-format, and CI fails when a file is not: run `python3 tools/format.py` before a commit (`--check` only lists the files). It uses one version of clang-format, which it names at its top and gets by itself when [uv](https://docs.astral.sh/uv) is installed. `git config blame.ignoreRevsFile .git-blame-ignore-revs` makes `git blame` skip the commit that formatted everything, as GitHub does.

The folders of `src/` are layers: `foundation` ← `components` ← `rendering` ← `systems` ← `engine`, `scripting`, `editor` and `mcp`. A file includes only its own folder and the ones before it (the last four may include each other), and CI runs `python3 tools/check_includes.py` to keep it so.

`tools/smoke_templates.py` creates a project of each kind with the launcher (Lua, C++, C++ + Lua, each as the example game and as an empty project), runs every game with `--deterministic` and `--script tools/smoke/<example|empty>.lua`, and clicks through its screens like a player (`ui.click`): main menu, Options, Play, pause menu, game over. `--script <file.lua>` works on any game: it runs a Lua script beside the game's own (onStart, onUpdate, `engine.run`). The C++ projects are built against the checkout first (minutes); `--cpp none` runs only the Lua ones in seconds.

To add a Lua test, create `tests/lua/<name>.lua`; the runner finds it. The global `test` helper reports failures with their line and lets the script go on:

```lua
-- tests/lua/pickups.lua
test.run(function()                      -- engine.run, then test.done() when it returns; it may wait()
  local coin = engine.create("Coin", { model = "sphere", tags = { "pickup" } })
  test.eq(#engine.findTagged("pickup"), 1)
  test.near(coin.position, vec3(0, 0, 0), 0.01)
  tween.to(coin, "position", vec3(0, 3, 0), 1)
  wait(1.1)                              -- game time: 66 fixed frames
  test.near(coin.position.y, 3, 0.001)
end)
```

`test.ok`, `test.eq` (also tables and vec3s), `test.near`, `test.expectError("part of a message")` (for a script error the test provokes on purpose; any other reported script error fails the test), `test.frame()` and `test.done()` are in `tests/lua/test.lua`. A test that never calls `test.done()` fails after 1200 frames. Files it needs go in `tests/fixtures` (paths like `../tests/fixtures/turret.json` work from the executable's folder).

To add a C++ test, add a `TEST_CASE` to a file in `tests/cpp` (the build picks up new files after a CMake re-run). The body runs once at the start and queues later checks with `steps`, since the engine owns the loop:

```cpp
TEST_CASE(coin_spins) {
  GameEntity coin = engine.create("Coin", Desc("sphere").at(0, 1, 0).tags({"pickup"}));
  CHECK_EQ(engine.findTagged("pickup").size(), size_t(1));
  steps.seconds(1.0f, [coin]() { CHECK_NEAR(coin.position(), glm::vec3(0, 1, 0), 0.01f); });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
}
```

`CHECK`, `CHECK_EQ` and `CHECK_NEAR` record a failure and go on; `testing::tempDir("name")` gives a temporary folder removed at exit; `Desc` (`tests/cpp/describe.h`) writes an `EntityDesc` in a line. Events can be pushed with `SDL_PushEvent` (see `uiInputTests.cpp`); the engine reads them at the start of the next frame.

### Benchmarking

`--benchmark [seconds]` (10 by default) turns vsync off, skips a 1 s warm-up and logs frame-time statistics before exiting:

```bash
./bin/engine stress --benchmark 8
# [Benchmark] 21040 frames | avg 0.380 ms (2630 FPS) | p50 0.346 | p95 0.400 | p99 1.164 | max 3.526 ms
```

Average frame time on an Apple M5 at 1280×720, 8 s runs:

| Scene | Debug | Release | Release + optimizations |
| --- | ---: | ---: | ---: |
| Space Aliens | 0.50 ms | 0.27 ms | 0.27 ms |
| Black Hole | 16.04 ms | 0.98 ms | 0.78 ms |
| Stress | 24.18 ms | 6.32 ms | 0.38 ms |

### Profiling

The frame profiler times the CPU side of every stage of the frame (input, scripts, physics, animation, the render passes...) with `PROFILE_SCOPE("name")` scopes, and the GPU side of each render pass (sun and point shadows, probe captures, SSAO, opaque, sky, transparent, resolve, bloom, FXAA/FSR, composite, the game UI, the editor's draw) with GL timer queries. The rows form a tree (`frame` holds `update`, `render` and `swap`, the wait for the buffer swap, which does not count as work); each has a moving average and the worst of the last 120 frames. It records only while something shows it, so a shipped game pays one branch per scope (nothing measurable):

- **Editor:** View > Profiler (or Settings > Performance > Profiler panel, or the Lua toggle `showProfiler`) opens a dockable panel with a graph of the last 512 frames (CPU work and the GPU's `render` span) and the table; Freeze keeps what it shows so a spike can be read.
- **F5 overlay:** total CPU work, total GPU time and the three dearest GPU passes.
- **Code:** `engine.setProfiling(true)` (Lua) / `engine.setProfiling(true)` (C++) turns it on; `engine.profile()` returns the rows (`name`, `path`, `depth`, `cpuMs`, `cpuMax`, and `gpuMs`/`gpuMax` where a pass was timed). `setProfiling(true, false)` times the CPU only. The scope macros are in [`profiler.h`](src/foundation/profiler.h).
- **Command line:** `--benchmark 8 --profile` logs the table averaged over the measured frames after the statistics line; `--profile-cpu` leaves the GPU timers out.

```bash
./bin/engine scene ../examples/assets/games/knight/scenes/character.json --deterministic --benchmark 4 --profile-cpu
# [Profile]                                  cpu avg   cpu max   gpu avg   gpu max
# [Profile] frame                              1.211     6.536         -         -
# [Profile]   update                           0.090     0.374         -         -
# [Profile]   render                           0.460     0.640         -         -
# [Profile]     game ui                        0.108     0.230         -         -
# [Profile]   swap                             0.610     3.200         -         -
```

GPU times are read a few frames after the frames they time (a ring of 4 frames of queries; a frame whose queries are not ready is skipped, never waited for), so the newest rows lag. Drivers with timestamp queries get one `GL_TIMESTAMP` pair per pass; macOS's OpenGL has none, so each pass there is a `GL_TIME_ELAPSED` query that pauses while a pass inside it runs. Two things to know on macOS: the queries cost real time (about 0.7 to 0.9 ms a frame on the scenes above, against nothing measurable for the CPU scopes), so use `--profile-cpu` when the frame time itself is what you are comparing; and the GPU is tile-based, so work can show up in the pass where the tile is flushed (the sky row, say) rather than where it was drawn. A GPU row is the time between the GPU reaching a pass's first command and finishing its last, so a pass that waits for the CPU to submit it includes the wait. Where a row has no GPU time (it is not a pass, or the driver cannot time the GPU) the GPU columns show `-` (`gpuMs` is nil in Lua).

The optimizations are instanced drawing for opaque models and shadows, sparse-set component storage, frustum culling, hardware shadow PCF, allocation-free uniform lookups and reused particle buffers.

---

<a id="usage"></a>

## Usage

The engine exposes an `App` base class — override `setup()` and `update()` to implement your game logic. [`examples/`](examples/) contains four examples, a complete game (Space Aliens, written in Lua: see [Run](#building)), a black hole scene, a stress scene for benchmarking and a model viewer, all launched from [`examples/main.cpp`](examples/main.cpp) (`./bin/engine --help` lists them).

### Creating a game

A game is its own project, in one of three kinds:

| Kind | The game's code | Build |
| --- | --- | --- |
| **Lua** | Scripts in `assets/scripts/` | None: the engine's prebuilt runner plays it, and scripts reload when saved |
| **C++** | `src/*.cpp`, against the engine as a library | CMake |
| **C++ + Lua** | Both: C++ hands functions to the scripts | CMake for the C++; scripts reload when saved |

The **launcher** creates, builds and opens them. Build the engine once, then open it:

```bash
cmake -B build && cmake --build build -j 8
./bin/launcher/launcher
```

**New project** asks for a name, a folder, the kind and what to start from (the example game or an empty project); each project in the list then has **Open** (the editor, with
the game stopped until Play; a C++ project builds what changed first), **Build**, **VS Code** and **Folder**. From a terminal, the same:

```bash
./bin/launcher/launcher --create ~/Games/Asteroids lua     # or cpp, mixed
python3 tools/new_game.py ~/Games/Asteroids --type lua     # the same, in Python (asks the kind when left out)
./bin/launcher/launcher --create ~/Games/Asteroids lua --empty   # an empty project (new_game.py has --empty too)
```

By default each kind starts as the same small game (walk, jump, push the crates, collect coins: [`templates/`](templates/)),
whose level is a scene file you edit in the game with `F2`. An **empty project** (`--empty`) is the same kind without
the game: a level with a camera, a light, a sky and a floor, a game script or `main.cpp` with the lifecycle functions
stubbed and commented, `project.json`, the input bindings, the Lua types and VS Code settings, and the pause menu's
files (`assets/ui/pauseMenu.rml`, off until the code calls `ui.pauseMenu(true)`). It builds, runs and opens in the
editor. It is made from the example template's files listed in [`templates/empty/keep.txt`](templates/empty/keep.txt)
with `templates/empty/<lua|cpp|mixed>` over them, so the example's other files never end up in it.

A Lua project is `project.json` (its name, start scene, game script and input file, and optionally its collision `layers` and `window`), `assets/`, and `bin/` with the
runner named after the game. A C++ project's `CMakeLists.txt` points at this checkout (`KEEP_DIR`; left
empty, the engine is downloaded from GitHub) and builds `src/*.cpp` with `keep_add_game(...)`. Either way
`bin/` holds `bin/engine-assets` (the engine's shaders, fonts and basic models) and SDL's library, asset paths are
written relative to `assets/` (`"prefabs/coin.json"`, in C++ and Lua alike; the older `"../assets/..."`, relative to the
executable, works too), and the folder is the whole game, runnable from anywhere. Every game
gets `--edit` (open in the editor), `--screenshot`, `--benchmark`, `--deterministic` and `--save-scene` on its command line.

Setting the `CPM_SOURCE_CACHE` environment variable to a folder shares the dependency downloads (SDL, RmlUi...)
between C++ projects.

**Export** (a button per project, or `./bin/launcher/launcher --export ~/Games/Asteroids ~/Desktop`) makes the game
to give to players: only the program, SDL's library, `engine-assets` and the project's `assets/` (and `project.json`),
without sources, build folders or caches. A C++ project is built in Release first, in its own `build-release/`, so
your Debug `build/` and `bin/` are left alone. A Lua project gets the engine's player runner, `bin/runner-player`
(built with the engine, and by Export itself in a checkout that has not built it yet).

An exported game is the one players get: it has no editor (F2), no debug keys but `F5` (stats) and `F12` (a
screenshot), no script error banner (errors still go to the log) and takes no engine options on its command line
(`--script`, `--benchmark`, `--edit`...: they are all left to the game). A C++ game is built with
`-DKEEP_DEVELOPER_TOOLS=OFF`; a Lua game runs on `runner-player`, which has them off whatever its
`project.json` says (the development runner reads `"developerTools": false` there, which Export writes too). Games can do the
same with their own cheats: `engine.developerTools()` (C++ `Engine::developerTools()`) is false there. On Windows the
program opens no console window. On macOS the result is `<Name>.app` (the program and SDL in
`Contents/MacOS`, `assets/` and `project.json` in `Contents`, `engine-assets` in `Contents/Resources`, which is where
SDL says an app's files are); elsewhere a `<Name>/` folder with `bin/` and `assets/`.
The texture and mesh caches normally go in `bin/cache`; inside an `.app` they go to
`~/Library/Application Support/Keep/<Name>/cache` instead. The app is signed ad hoc, enough to run on this
Mac; to give it to others it needs your own Apple signing and notarization.

**Without a compiler**: `python3 tools/package_engine.py` builds the launcher and runner in Release and gathers
`dist/keep-<platform>/` (`bin/launcher`, `bin/runner`, `templates`, this README and the LICENSE). Whoever gets
that folder creates, plays and exports Lua projects with its launcher, with no toolchain and no sources. A C++ project
made from it has an empty `KEEP_DIR`, so it downloads the engine from GitHub when built.

C++ builds need CMake and a compiler. The launcher looks for `cmake` on the `PATH`, then in the usual places (Homebrew,
CMake.app, `C:\Program Files\CMake`), so it also works when opened from the Finder, which does not pass the shell's
`PATH`. If something is missing, it says what to install (macOS: `xcode-select --install` and `brew install cmake`;
Windows: Visual Studio Build Tools with C++ and CMake; Linux: compiler, git and cmake from the package manager). Lua
projects need none of it.

### AI assistants and MCP

Development builds (not exported games) serve an [MCP](https://modelcontextprotocol.io) server on 127.0.0.1 only, so a
coding assistant (Claude Code, Cursor, VS Code) can work with the running editor. Its tools: `get_state`,
`list_entities`, `get_entity`, `set_components` (a JSON merge patch; `null` removes a component), `create_entity`,
`delete_entity`, `select`, `run_lua`, `play_control` (play, pause, stop), `scene` (open, open additive, save, undo,
redo), `get_log` and `screenshot` (the Game view or the window). Tools run at the start of a frame; edits made while
frozen are one undo step each.

Each new project gets a port of its own (21000 to 29999), written to `.mcp.json`, `.vscode/mcp.json` and
`.cursor/mcp.json`; without that file the engine uses 47621 or one of the next nine. `--no-mcp` turns it off,
`--mcp-port` picks the port, and test runs (`--deterministic`, `--screenshot`...) never start it. New projects also
ship an `AGENTS.md` (and a `CLAUDE.md` that includes it) explaining the project and how to check a change with
`--deterministic --script ... --screenshot`.

### Lua scripts

An entity's `Script` component names a Lua file (`scripts/coin.lua`, relative to `assets/`) that gives it its behavior.
A game script (`scripts().runGameScript(...)`, or `project.json`'s `script`) runs for the whole game; the shared `game`
table is seen by every script. Saved scripts reload while the game runs, keeping each entity's state, and errors show
on screen with their file and line without stopping the game. A value of the wrong type is such an error, also where it
could have been left out: `camera.shake(1, "long")`, or `mass = "heavy"` in the options of `engine.create`.

```lua
-- scripts/coin.lua
properties = {                               -- tunable values, see below
  spin = 120,
}
function onStart(self)                       -- once; fields on self are this entity's own state
  self.score = 0
end
function onUpdate(self, dt)                  -- every frame
  local rotation = self.rotation
  rotation.y = rotation.y + self.spin * dt
  self.rotation = rotation
end
function onOverlap(self, other)              -- its Collision box overlaps another; also onContact(self, other, point,
  if other.name == "Player" then             --   normal) and onContactEnd(self, other) for physics bodies, and onReload(self) after an edit
    game.score = game.score + 1
    sound.play("sounds/coin.wav")
    self:destroy()
  end
end
```

A script's `properties` table lists the values worth tuning: numbers, booleans, strings and `vec3`s (a name with
"color" in it gets a color picker). They show in the editor's Properties panel under the entity's Script, with the
script's value as the default, and each entity can override them there (a `reset` button returns one to the default).
Before `onStart` every property is a field of `self` (`self.spin`), with the entity's value if it has one. Editing one
while the game runs updates `self` at once, and so does saving the script with a new default. Overrides are saved in
scene files as `"Script": {"path": "scripts/coin.lua", "properties": {"spin": 200}}`. A property the script stops
declaring disappears from the panel, but its override stays in the file in case the script declares it again. The panel
lists them by name, and reads the file (running its top level once) even while the game is not running.

What scripts can use:

| | |
| --- | --- |
| `vec3(x, y, z)` | `+ - * /`, `:length()`, `:normalized()`, `:dot(v)`, `:cross(v)`, `:distance(v)`, `:lerp(v, t)` |
| Entities (`self`, `other`) | `name`, `position`, `rotation`, `scale`, `forward`, `right`, `transform`, `light`, `particles`, `valid`, `visible`, `:destroy()`, `:has("RigidBody")` (or a game component's name), `:parent()`, `:setParent(e)`, `:children()`, `:setColor(c)`, `:setEmission(c, strength)`, `:setVisible(b, part)`, `:isVisible(part)`, `:attachTo(e, bone, opts)`, `:detach()`, `:attachedBone()`, `:bones()`, `:setHitbox(opts)`, `:sweep(active)`, `:setTexture(slot, path)`, `:setMetallic(n)`, `:setRoughness(n)`; bodies: `velocity`, `:impulse(v)`, `:force(v)`; characters: `:move(v)`, `:jump(speed)`, `onGround`; agents: `:moveTo(p)`, `:stopMoving()`, `:agentState()`, `:agentVelocity()`, `:setAgentSpeed(s)`, `:canSee(e, opts)`, `:distanceTo(e)`; `layer` (collision layer, by name); `:play(clip, fade, loop)`, `:clips()`, `:sound(path, volume, pitch)`; particles: `:addParticles()`, `:removeParticles()`, `:burst(count)`, `:clearParticles()` and the emitter's fields in `particles` (see Particles from scripts); tags: `:addTag(t)`, `:removeTag(t)`, `:hasTag(t)`, `:tags()`; its `AudioSource`: `:playAudio()`, `:stopAudio()`, `:pauseAudio()`, `audioPlaying`, `audioVolume`, `audioPitch`, `audioLoop`; `:color()`; `:run(fn)` (a coroutine that ends with the entity); any other field is the entity's own (`other.health`) |
| `engine` | `setProfiling(on, gpu)`, `profiling()`, `profile()` (see Profiling), `find(name)`, `findAll(name)`, `findTagged(tag)`, `findWithComponent(name)`, `create(name, { model, position, rotation, scale, color, emission, body, shape, mass, collision, script, tags, layer, character, agent, components })`, `spawn(prefab, position, rotation)`, `destroy(e)`, `loadScene(path)`, `setTitle(text)`, `quit()`, `setSkyColor(c)`, `skyColor()`, `setFog({...})`, `fog()`, `setAmbient(c, intensity)`, `ambient()`, `run(fn)` and `stop(handle)` (coroutines) |
| `wait(seconds)` | inside `engine.run` / `self:run`: suspends the coroutine for game time; `wait()` until the next frame |
| `tween` | `to(entity, "position" \| "rotation" \| "scale" \| "color" \| "emission" \| "intensity", value, seconds, easing, onComplete)`, `value(from, to, seconds, easing, fn, onComplete)`, `cancel(handle)`; easings `linear`, and `easeIn`, `easeOut` and `easeInOut` followed by `Quad`, `Cubic`, `Sine`, `Back`, `Elastic` or `Bounce` (`easeOutBack`, `easeInOutElastic`...) |
| `input` | `axis(name)`, `down(name)`, `pressed(name)`, `released(name)` (the actions and axes of `input.json`), `key("Space")`, `keyPressed("Space")`, `simulateKey(name, down)`, `simulateMouseMove(x, y)`, `simulateMouseButton(button, down)` (tests and automation), `mouse()`, `mouseDown(button)`, `wheel()`, `click(button)`, `bindings(path)`; `mouseDelta()`, `captureMouse(b)`, `isMouseCaptured()`, `showCursor(b)`; text entry: `startText(initial, maxLength)`, `text()`, `typed()`, `stopText()`; `rumble(low, high, seconds)`, `stopRumble()` |
| `camera` | `lookAt(from, target, up)` (`up` rolls the view), `up()`, `position()`, `forward()`, `fov()`, `setFov(degrees)`, `follow(entity, { offset, lookAhead, smoothing, orbit... })`, `stopFollow()`, `isFollowing()`, `shake(degrees, seconds, frequency)` (what is seen turns and dies away in real time; the camera itself stays put), `stopShake()` |
| `time` | `scale()`, `setScale(n)` (slow motion), `isPaused()`, `setPaused(b)`, `elapsed()`, `delta()`, `after(seconds, fn)` and `every(seconds, fn)` (timers on game time, return a handle), `cancel(handle)` |
| `physics` | `raycast(origin, direction, distance, { layers = {"enemy"}, ignore = self, characters = true })` (a table with `entity`, `point`, `normal`, `distance`; every option is optional: `ignore` is an entity or a list of them, and rays pass through character controllers unless `characters` is set), `overlapSphere(center, radius, options)` and `overlapBox(center, halfExtents, rotation, options)` (the entities whose bodies overlap the shape), `sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options)` (a capsule moved and turned across a frame: the hits, nearest first, once per entity), `gravity()`, `setGravity(v)`; collision layers: `addLayer(name)`, `layers()`, `setLayersCollide(a, b, bool)`, `layersCollide(a, b)` |
| `nav` | `build({ min, max, cellSize, agentRadius, agentHeight, maxSlope, stepHeight })` (all optional; without `min` and `max` it covers the static bodies), `path(from, to)` (a table of `vec3` on the ground, or `nil` if there is no way), `walkable(point)` |
| `sound` | `play(path, volume, pitch)` and `playAt(path, position, volume, pitch)` (return a handle for `stop(handle)`, `setVolume(handle, v)`, `isPlaying(handle)`), `preload(path)`, `music(path, volume, loop)` (the base track; returns a handle), `pushMusic(path, { volume, loop, fade, priority })` and `popMusic(handle, fade)` (the music stack), `currentMusic()`, `musicStack()`, `setMusicVolume(v, handle)`, `stopMusic(handle)`, `isMusicPlaying(handle)` |
| `ui` | `load(path)` (an RmlUi document), `text(id, value)`, `show(id, visible)`, `class(id, name, on)`, `style(id, property, value)`, `attribute(id, name, value)`, `onClick(id, function)`; data binding: `model(name, values)`, `findModel(name)`, `removeModel(name)`, `snapshot(value)` (see Data models in Lua); the pause menu: `pauseMenu(enabled or options)` (returns its `Menu`: `ui.pauseMenu():open(screen)`, `:close()`, `:isOpen()`) |
| `settings` | The player's options: `get(name)`, `set(name, value)`, `step(name, dir)`, `choices(name)`, `label(name)`, `enabled(name)`, `kind(name)`, `range(name)`, `names()`, `reset(name)`; see Player settings |
| `save` | `set(key, value)` (a number, string, boolean, or a table of those, nested), `get(key, default)`, `has(key)`, `remove(key)`, `write()` |

`require("name")` loads `assets/scripts/name.lua`, or else the module at that path in `assets/`
(`require("games/duel/scripts/combat/stamina")`); a module is loaded once, and when its
file changes while the game runs it is brought up to date in place: the table everyone already holds gets the new functions
and values, objects made with it get the new methods, a field the new file does not have stays (state the game made
while it ran), and what the file sets and the module's own `local` variables start over. A function copied out of the module before
(`local spend = Stamina.spend`) stays the old one. A file with an error is reported and changes nothing. `print` writes to the engine's log. C++ hands its own functions
to scripts with sol2:

```cpp
#include <sol/sol.hpp>
engine.scripts().lua()["celebrate"] = [&] { /* ... */ };   // in Lua: celebrate()
```

#### Particles from scripts

An entity's `ParticleEmitter` (made in the editor or a scene file, or with `entity:addParticles()`) is `entity.particles` (nil without one): `active`, `emitRate`, `lifetime`, `speed`, `speedVariance`, `size`, `sizeDecay`, `gravity`, `startColor` and `endColor` (an rgb `vec3`; `startAlpha` and `endAlpha` are the alphas, so setting a color keeps its alpha), `direction`, `offset`, `spread`, `maxParticles`, `additive`, `friction`, `shape` (`"cone"`, `"sphere"`, `"box"`, `"ring"`) and the shape's own `radius`, `surfaceOnly`, `innerRadius`, `outerRadius`, `thickness`, `halfExtents`; `count` is how many are alive. `entity.particles` (like `entity.light` and `entity.transform`) is a handle that looks the component up at every use, so keeping it in a variable is safe: once the entity or the emitter is gone, using it is a Lua error ("the entity's ParticleEmitter is gone"), never a crash; a vector field reads as a copy (assign a whole `vec3` to change it). A change applies to the particles emitted from then on. `entity:burst(count)` emits `count` particles at once from where the entity is, **whether the emitter is active or not** (an emitter with `active = false` only bursts: explosions, sparks), up to `maxParticles`; `entity:clearParticles()` removes the live ones; `entity:removeParticles()` takes the component off. Space Aliens has one explosion prefab: `game.explode` sets its colors from the alien's row, scales it for the ship, and bursts it.

```lua
local boom = engine.spawn("prefabs/explosion.json", position)   -- its emitter is inactive in the prefab
boom.particles.startColor = vec3(1, 0.2, 0.1)
boom.particles.endColor = vec3(0.3, 0.05, 0.03)
boom:burst(35)
```

#### Trails and camera shake

A `Trail` is a ribbon behind an edge that moves. `entity:addTrail()` adds one (with a hitbox, along the blade), and `entity.trail` is it (nil without one): `active`, `start` and `tip` (the edge, in the entity's own space), `lifetime`, `startColor`/`startAlpha`, `endColor`/`endAlpha`, `additive`. It is also in the editor's Add component menu and saved with the scene. A teleport leaves no ribbon across the map.

```lua
local ribbon = sword:addTrail()
ribbon.active = false                       -- later, only while the swing can hurt: ribbon.active = true
ribbon.startColor, ribbon.startAlpha = vec3(0.7, 0.85, 1), 0.4
camera.shake(1)                             -- a blow; 3 is an explosion
camera.shake(0.6, 1.2)                      -- degrees, seconds: a long rumble
```

#### Camera roll, sound pitch and simulated input

`camera.lookAt(from, target, up)` takes an optional `up`, what the top of the screen points at (the world's up when left out), so a camera can roll: banking by `r` radians is `camera.lookAt(eye, target, up * math.cos(r) + right * math.sin(r))`, with `right = forward:cross(vec3(0, 1, 0)):normalized()`. Only the part of `up` across the view counts, and a `lookAt` without it straightens the view. `camera.up()` reads it back. `sound.playAt(path, position, volume, pitch)` and `entity:sound(path, volume, pitch)` take a pitch, like `sound.play`.

`input.simulateKey(name, down)`, `input.simulateMouseMove(x, y)` and `input.simulateMouseButton(button, down)` are for tests, demos and automation: they push SDL events for the window, read by the next frame exactly like real ones, so actions (`input.pressed("fire")`), `input.key`, the game UI (a click lands on the button under the simulated cursor, window pixels) and the editor's panels all react as they do to hardware. A key stays down until its release is simulated (`input.simulateKey("Space", false)`). In C++ they are `engine.input().simulateKey(name, down)` and friends. Space Aliens' tests and smoke script fire by simulating Space.

#### Who owns what a script opens

Scripts come in two layers. The game script (with the `--script` side script, and C++) lives the whole game: the main
menu, the HUD, the pause menu, the score and the music across levels are its, and stay until it closes them. An entity
script lives and dies with its entity, and so with its scene. So what an entity script opens belongs to that entity and
goes away with it: the documents it loads (`ui.load`), the menus it opens (`ui.menu`), the music it starts
(`sound.music`, and the tracks it pushes with `sound.pushMusic`, which are popped), the data models it makes (`ui.model`, removed after its documents close), the timers (`time.after`, `time.every`) and tweens (`tween.value`) it starts, and the click handlers it
adds (`ui.onClick`). This holds whether the entity is destroyed, its scene is unloaded or replaced, a streamed area goes
away, or the editor's Stop ends the session. It also holds for what the entity's coroutines (`self:run`) and callbacks
(a timer, a tween, a click handler) open, since they run as the entity's script.

```lua
-- scripts/boss.lua, on the boss entity
function onStart(self)
  ui.load("ui/boss.rml")                  -- the boss's health bar
  sound.music("sounds/boss.ogg")          -- the fight's music
end
-- Both are gone when the boss dies, and when the area it is in is streamed out.
```

A document or menu that the game script (or another entity) also opened stays open until the last holder lets go: the
game script holding it counts as a holder that never goes, and a `ui.load` from the game script after the entity's
promotes it to the game's. `ui.unload` still closes a document for everyone. A `tween.to` of an entity belongs to that
entity, as before. C++ code that calls the same API (`engine.ui().load`, `engine.time().after`...) is the game's, and
nothing releases it: pass an owner entity to `GameTime::after`, `every`, `GameTween::value` and `GameUI::onClick` to
have it go with that entity.

### One API for C++ and Lua

Everything above is implemented once, in C++, and Lua only adapts types and calls it (the rule at the top of
[`luaBindings.h`](src/scripting/lua/luaBindings.h)). A C++ game uses the same API directly, so the two read alike:

| Lua | C++ |
| --- | --- |
| `local p = engine.find("Player")` | `GameEntity p = engine.find("Player");` |
| `p.position = p.position + p.forward` | `p.setPosition(p.position() + p.forward());` |
| `p:move(p.forward * 6)`, `p:jump(6)`, `p.onGround` | `p.move(p.forward() * 6.0f);`, `p.jump(6.0f);`, `p.onGround()` |
| `p:setColor(vec3(1, 0, 0))`, `p:setVisible(false)` | `p.setColor({1, 0, 0});`, `p.setVisible(false);` |
| `engine.create("Crate", { model = "box", body = "dynamic", color = c })` | `EntityDesc d; d.model = "box"; d.body = BodyType::Dynamic; d.color = c; engine.create("Crate", d);` ([`EntityDesc`](src/engine/gameEntity.h)) |
| `engine.spawn("prefabs/coin.json", pos)` | `engine.spawn("prefabs/coin.json", pos);` |
| `ui.load("ui/hud.rml")`, `ui.text("score", 5)` | `engine.ui().load("ui/hud.rml");`, `engine.ui().text("score", 5);` |
| `ui.onClick("play", function() ... end)` | `engine.ui().onClick("play", [] { ... });` |
| `camera.lookAt(from, target)`, `camera.lookAt(from, target, up)`, `camera.setFov(70)` | `engine.camera().lookAt(from, target);`, `engine.camera().lookAt(from, target, up);`, `engine.camera().setFov(70);` |
| `p:burst(20)`, `p.particles.emitRate = 40` | `p.burst(20);`, `p.particles()->emitRate = 40.0f;` |
| `sound.pushMusic(path, { priority = 5 })`, `sound.popMusic(h)` | `engine.sound().pushMusic(path, options);`, `engine.sound().popMusic(h);` |
| `ui.model("hud", { score = 0 })` | `engine.ui().model("hud", initial, events);` |
| `camera.follow(p, { offset = vec3(0, 4, 7), smoothing = 0.1 })` | `CameraRig rig; rig.offset = {0, 4, 7}; rig.positionSmoothing = rig.rotationSmoothing = 0.1f; engine.camera().follow(p, rig);` |
| `p:addTag("enemy")`, `engine.findTagged("enemy")` | `p.addTag("enemy");`, `engine.findTagged("enemy");` |
| `tween.to(p, "scale", vec3(2), 0.3, "easeOutQuad", fn)` | `engine.tween().to(p, TweenProperty::Scale, {2, 2, 2}, 0.3f, Ease::EaseOutQuad, [] { ... });` |
| `p:playAudio()`, `p.audioVolume = 0.5` | `p.playAudio();`, `p.setAudioVolume(0.5f);` |
| `input.rumble(0.5, 0.5, 0.2)`, `input.captureMouse(true)` | `engine.input().rumble(0.5f, 0.5f, 0.2f);`, `engine.input().setMouseCaptured(true);` |
| `time.setScale(0.5)`, `time.after(2, fn)` | `engine.time().setScale(0.5f);`, `engine.time().after(2.0f, [] { ... });` |
| `engine.setSkyColor(vec3(0.5, 0.7, 1))` | `engine.graphics().setSkyColor({0.5f, 0.7f, 1.0f});` |
| `engine.setFog({ start = 20, finish = 90 })`, `engine.setAmbient(vec3(0.5, 0.6, 0.8), 0.3)` | `Fog fog; fog.enabled = true; fog.start = 20; fog.finish = 90; engine.graphics().setFog(fog);`, `engine.graphics().setAmbient({0.5f, 0.6f, 0.8f}, 0.3f);` |
| `physics.setLayersCollide("enemy", "enemy", false)`, `p.layer = "enemy"` | `engine.physics().layers().setCollide("enemy", "enemy", false);`, `p.setLayer("enemy");` |
| `physics.raycast(o, d, 50, { layers = {"enemy"} })` | `engine.physics().raycast(o, d, 50.0f, nullptr, engine.physics().layers().maskOf({"enemy"}));` |
| `sound.play("sounds/laser.wav")` | `engine.sound().play("sounds/laser.wav");` |

An entity handle ([`GameEntity`](src/engine/gameEntity.h)) is a pointer and a number: cheap to copy and keep,
and safe after the entity is gone (`valid()` says; getters then give defaults and setters do nothing). `engine.ui()`
([`GameUI`](src/engine/gameUI.h)), `engine.camera()`, `engine.time()`, `engine.tween()`,
`engine.graphics()` ([`GameGraphics`](src/engine/gameGraphics.h)), `engine.sound()`, `engine.streaming()` and
`engine.save()` are small facades over the systems; RmlUi
itself (`engine.uiContext()`, data models) and the components (`engine.get<Transform>(e)`, loops with
`forEachComponent`) stay available for what the API does not cover. Paths are relative to `assets/` in both languages.

[`tools/check_api_parity.py`](tools/check_api_parity.py) runs in CI next to `tools/check_lua_api.py`: a public method
added to one of those facade classes fails the build until Lua binds it, and a Lua binding fails it until
[`types/engine.lua`](templates/common/lua/types/engine.lua) describes it. What a C++ method does not need in Lua goes in
the script's explicit list, with the reason.

Lua has one thing C++ cannot copy, coroutines: `wait` suspends a function that was started with `engine.run` or
`self:run`. C++ has no equivalent of `wait`, because timers do the same job: `engine.time().after(seconds, fn)` runs
`fn` later, and a tween's completion callback chains the next step.

### Camera follow

A `CameraRig` component on the active camera's entity makes the camera trail another entity, found by its name. The
offset is in the target's frame (x to its right, y up, z behind it), `lookAhead` looks in front of it, the smoothing
times (seconds to catch up, 0 for rigid) calm position and turning, `avoidWalls` (off by default) brings the camera closer when
a wall, a static or kinematic body or terrain, is between it and the target, and `orbit` turns around the target with the mouse
(while it is captured, or with the right button) and the gamepad's right stick. The rig is saved in scene files and
edited in the Properties panel, or set up from code (the same fields; it adds a rig to the active camera):

```lua
camera.follow(player, { offset = vec3(0, 4, 7), lookAhead = 2, smoothing = 0.1 })   -- camera.stopFollow() to end it
```
```cpp
CameraRig rig;  rig.offset = {0.0f, 4.0f, 7.0f};  rig.lookAhead = 2.0f;  rig.positionSmoothing = 0.1f;
engine.camera().follow(player, rig);
```

CameraSystem moves the camera after physics and the game's update, so it never trails a frame behind a character. Who
wins: the free camera (Settings, off by default) switches the rig off, like it does `lookAt` (so does flying the camera by hand while editing, until the game runs again), and a `lookAt` in a frame wins over the
rig for that frame (the rig takes over again, from where it should be, when `lookAt` stops). A scene load replaces the
camera entity: call `follow` again in `onSceneLoaded`, or keep the rig in the scene file.

#### Lock-on

While the camera follows an entity, `camera.lockOn()` keeps a target in view from behind it, looking toward it. Without
an argument it picks, of the entities tagged `lockable` within 15 units and in sight, the one nearest the middle of the
screen; `camera.lockOn(enemy)` takes that one. A quick mouse flick (with the cursor captured or the right button held)
or the right stick pushed to a side switches targets (`camera.switchLockTarget(-1 / 1)` from code). The lock lets go
when the target is destroyed, loses the tag, gets past 20 units, or stays out of sight for 2 seconds; the rig's `lockTag`,
`lockRange`, `lockBreakRange`, `lockHeight` and `lockLostSight` change those.

```lua
if input.pressed("lock") then
  if camera.isLocked() then camera.unlock() else camera.lockOn() end
end
function onLockChanged(self, target) end   -- the followed entity's script; the game script gets onLockChanged(target)
```

In C++: `engine.camera().lockOn()`, `unlock()`, `lockTarget()`, `isLocked()`, `switchLockTarget(direction)` and
`Engine::onLockChanged`. The knight example locks with the middle button or Tab.

### Tags

A `Tags` component holds a few labels per entity, for finding groups without a component of their own:
`entity.addTag("enemy")`, `removeTag`, `hasTag`, `tags()`, `engine.findTagged("enemy")` (handles, by entity number),
`EntityDesc::tags` / `engine.create(name, { tags = {"enemy"} })`. They are saved in scenes and prefabs, and edited in the
Properties panel.

### Tweens and coroutines

`engine.tween()` ([`GameTween`](src/engine/gameTween.h)) animates an entity's position, rotation, scale, color or emission (the glow
color), its light's intensity, or any number, over some seconds with an easing curve (`Linear`, and `EaseIn`, `EaseOut`
or `EaseInOut` with `Quad`, `Cubic`, `Sine`, `Back`, `Elastic` or `Bounce`: `Ease::EaseOutBack`), ending
exactly on the value and then calling a completion callback. Tweens run on game time like timers: a pause or a slow
motion holds them, a destroyed entity's tween stops, a new tween of the same property replaces the old one.

```cpp
engine.tween().to(coin, TweenProperty::Scale, glm::vec3(0.01f), 0.2f, Ease::EaseInCubic, [coin]() mutable { coin.destroy(); });
engine.tween().value(0.0f, 1.0f, 2.0f, Ease::Linear, [&](float v) { fade = v; });
```
```lua
tween.to(self, "scale", vec3(0.01), 0.2, "easeInCubic", function() self:destroy() end)
```

In Lua, `engine.run(function() ... end)` starts a coroutine in which `wait(seconds)` suspends for game time (so it follows
the time scale and stands still while paused); `wait()` lasts until the next frame. `self:run(fn)` is the same for a
coroutine that ends when the entity is destroyed (`engine.run`'s lasts across scene loads; `engine.stop(handle)` ends
either). An error inside is reported on screen like any script error. Waits end on a frame boundary.

```lua
engine.run(function()
  ui.text("message", "Get ready")
  wait(2)
  ui.text("message", "Go!")
end)
```

### Quick Start

```cpp
#include "engine/engine.h"

class MyApp : public App {
    Entity player;

    void setup(Engine& engine) override {
        // Create player entity with the entity builder
        player = engine.entities()
            .create("Player")
            .withModel(
                EngineConfig::MODEL_BOX,
                glm::vec3(0.0f),   // position
                glm::vec3(0.0f),   // rotation
                glm::vec3(1.0f)    // scale
            )
            .withSolidColor(glm::vec3(0.2f, 0.8f, 1.0f))
            .withEmission(glm::vec3(0.2f, 0.8f, 1.0f), 1.5f)
            .build();

        // A red sun: direction, color, intensity
        engine.entities()
            .create("Sun")
            .withLight(Light::directional({-0.8f, -1.0f, 0.2f}, {1.0f, 0.0f, 0.0f}, 2.0f))
            .build();

        // A spot from above: direction (local to the entity: rotate the entity to aim it), color, intensity, and the
        // angles (degrees) where it fades and ends; withRange() says how far it reaches
        engine.entities()
            .create("Spotlight")
            .withTransform({0.0f, 10.0f, 0.0f}, glm::vec3(0.0f), glm::vec3(1.0f))
            .withLight(Light::spot({0.0f, -1.0f, 0.0f}, glm::vec3(1.0f), 3.0f, 15.0f, 25.0f).withRange(30.0f))
            .build();

        // A point light with a cube shadow map (up to EngineConfig::MAX_POINT_SHADOWS at once) reaching 20 units
        engine.entities()
            .create("Lamp")
            .withTransform({2.0f, 1.5f, 0.0f}, glm::vec3(0.0f), glm::vec3(1.0f))
            .withLight(Light::point({1.0f, 0.8f, 0.6f}, 2.0f).withShadows(20.0f))
            .build();

        engine.createCameraEntity("Camera", glm::vec3(0, 0, 5));
        engine.activeCamera()->lookAt(glm::vec3(0, 2, 6), glm::vec3(0.0f));  // or set yaw/pitch
    }

    void update(Engine& engine, float dt) override {
        auto& input = engine.input();
        if (input.wasKeyPressed(SDL_SCANCODE_SPACE))           // once per press
            jump();
        if (input.isKeyDown(SDL_SCANCODE_A))                   // while held
            moveLeft(dt);
        if (input.wasMouseButtonPressed(MouseButton::Left))    // clicks the game UI or the editor took are left out
            shoot(input.mousePosition());
    }
};

int main() {
    Engine engine;
    if (!engine.initialize()) return 1;

    MyApp app;
    engine.run(app);
    return 0;
}
```

### Custom Components

Any plain struct works as a component — no base class or registration required:

```cpp
struct Health {
    int current = 3;
    int max = 3;
};

struct Velocity {
    glm::vec3 direction;
    float speed;
};

// Create entity and add components
Entity e = engine.entities()
    .create("Enemy")
    .withComponent<Health>(3, 3)
    .withComponent<Velocity>(glm::vec3(1, 0, 0), 2.0f)
    .build();

// Query and modify components
auto& health = engine.get<Health>(e);
health.current -= 1;

// get's error says whether the entity lacks the component or no longer exists:
//   "entity 8 no longer exists (destroyed, or its scene was replaced), so it has no Health"

// Safe query (returns nullptr if component doesn't exist)
if (auto* vel = engine.tryGet<Velocity>(e)) {
    vel->speed *= 1.5f;
}

// Check if component exists
if (engine.has<Health>(e)) {
    // Do something
}

// Remove component
engine.removeComponent<Velocity>(e);

// Destroying unregisters the entity's light or camera too; collect entities first when iterating their components
engine.entity(e).destroy();
engine.entity(e).valid();  // false: handles of destroyed entities, or of a scene that loadScene replaced
```

### Physics

[Jolt Physics](https://github.com/jrouwe/JoltPhysics) simulates entities with a `RigidBody`: static (floors, walls,
level geometry), dynamic (falls, collides, slides, bounces) or kinematic (follows its Transform and pushes what it
meets). The shape is a box, sphere, capsule, convex hull or the exact triangle mesh, sized from the model unless a size
is given, and scaled by the Transform. A `CharacterController` walks on all of it: it stays on the ground, climbs
slopes and steps, jumps and pushes dynamic bodies.

Physics runs in fixed steps. Between them, the Transforms of dynamic bodies and characters show the simulation between
its last two steps, so they move smoothly at any frame rate, at most one step late (Jolt keeps the real pose: queries
and contacts see it). `--deterministic` runs show the last step as it is. `physics.setInterpolation(false)` (C++:
`engine.physics().setInterpolation(false)`) does that too, at once; `physics.interpolation()` reads it.

```cpp
engine.entities().create("Floor").withModel("../assets/models/level.glb", {0, 0, 0})
    .withRigidBody(BodyType::Static, BodyShape::Mesh).build();
Entity crate = engine.entities().create("Crate").withModel(EngineConfig::MODEL_BOX, {0, 5, 0})
    .withRigidBody(BodyType::Dynamic, BodyShape::Box, 20.0f /* kg */).build();
Entity hero = engine.entities().create("Hero").withModel("../assets/models/hero.glb", {0, 1, 4})
    .withCharacter(0.35f /* radius */, 1.8f /* height */).build();

// Each frame
auto &character = engine.get<CharacterController>(hero);
character.move = direction * 5.0f;              // horizontal velocity it wants
if (jumpPressed && character.onGround)
    character.jump = 6.0f;                      // upward speed

engine.entity(crate).impulse({0, 200, 0});  // also velocities and forces; gravity is engine.physics().setGravity
if (auto hit = engine.physics().raycast(origin, direction, 50.0f)) { /* hit->entity, point, normal */ }
engine.physics().forEachContact<Bullet, Enemy>([&](Entity bullet, Bullet &, Entity enemy, Enemy &) { /* ... */ });
engine.physics().forEachContactEnd<Bullet, Enemy>([&](Entity bullet, Bullet &, Entity enemy, Enemy &) { /* stopped touching */ });

// Queries take QueryOptions: layers, entities to ignore, and `characters` (rays pass through characters by default)
QueryOptions options;
options.ignore = {hero};
options.characters = true;
auto hitAnything = engine.physics().raycast(origin, direction, 50.0f, options);
std::vector<Entity> near = engine.physics().overlapSphere(center, 2.0f, options);  // also overlapBox(center, half, degrees)
```

A contact starts once per pair of bodies, however many parts of their shapes touch, and ends when the last part lets go
(`onContactEnd(self, other)` in a Lua script, `forEachContactEnd` in C++). Bodies that rest long enough fall asleep, and
that is not the end of a contact; a body that is destroyed (or rebuilt) while touching ends without a report.

The simulation steps at a fixed 60 Hz, writes dynamic bodies' and characters' Transforms, and takes Transforms moved
by game code or the editor's gizmo as teleports; changing a `RigidBody` (or the entity's scale) rebuilds its body. Both
components are saved in scenes and edited in the Properties panel, the simulation stands still while editing, and
Stop rebuilds the bodies. [`examples/assets/scenes/physics.json`](examples/assets/scenes/physics.json) is a small example.

#### Joints

A `Joint` joins an entity's physics body to another entity's body or to the world (a Jolt constraint). Put it on the
dynamic body that should move. Angles and positions are measured from the pose the joint was built in, and moving a body
from code or the editor builds the joint again there.

| Type | For |
|---|---|
| `hinge` | turns about `axis`: a door, a wheel, a drawbridge; limits, a velocity or position motor, a spring that swings it back |
| `slider` | moves along `axis`: a drawer, an elevator, a portcullis; the same limits and motors |
| `fixed` | welded at the anchor |
| `distance` | keeps two points between `minDistance` and `maxDistance`: a rod, a rope, a bungee (`springFrequency`) |
| `configurable` | each of the six degrees of freedom `locked`, `limited` or `free` (a ball joint by default); no motor |

```lua
self:setJoint({ type = "hinge", target = "DoorFrame", anchor = vec3(-0.5, 0, 0), axis = vec3(0, 1, 0),
                limits = true, min = -110, max = 0, motor = "position", motorTarget = 0, springFrequency = 2 })
self:setJoint({ type = "fixed", target = "Wall", breakForce = 4000 })   -- breaks one step past 4000 N
function onJointBroken(self, force, torque) sound.playAt("sounds/crack.wav", self.position) end
print(self:jointAngle(), self:isJointBroken())
```

A motor pushes at most `maxMotorForce` (100000 by default), so a blocked motor stalls instead of passing through what is in
its way. `breakForce` and `breakTorque` (0: never) break any joint; `onJointBroken` is called on the owner's script only,
and `setJoint` builds it again. The rest: `removeJoint`, `hasJoint`, `jointPosition`, `setJointMotorSpeed`,
`setJointMotorTarget`, `stopJointMotor`, and `collideConnected`. [`examples/assets/scenes/joints.json`](examples/assets/scenes/joints.json)
has examples of each kind.

#### Collision layers

Everything collides with everything until layers say otherwise. A layer is a name; each `RigidBody`,
`CharacterController` and `Collision` is on one (`layer`, "default" unless set), and a matrix says which pairs of layers
interact, so bullets can pass the player or enemies stop pushing each other. There are seven layers from the start
("default", "static", "player", "enemy", "projectile", "trigger", "ragdoll": the bodies of a ragdoll, see
[Ragdoll](#ragdoll)) and up to 25 more a game defines, 32 in all.

```cpp
engine.physics().layers().add("water"); // another layer
engine.physics().layers().setCollide("enemy", "enemy", false); // enemies pass through each other
engine.physics().layers().setCollide("projectile", "player", false); // bullets do not hit the player
EntityDesc bullet; bullet.body = BodyType::Dynamic; bullet.layer = "projectile";
GameEntity b = engine.create("Bullet", bullet);
b.setLayer("enemy");                                       // takes effect at once, on a body that is already simulating

// Rays: only bodies on these layers (and Collision boxes, with engine.physics().raycastBoxes) are hit
const uint32_t mask = engine.physics().layers().maskOf({"enemy", "static"});
auto hit = engine.physics().raycast(origin, direction, 50.0f, nullptr, mask);
```

In a Lua project the layers live in `project.json`, and scripts can change them at run time:

```json
{ "name": "MyGame", "layers": { "names": ["water"], "ignore": [["enemy", "enemy"], ["projectile", "player"]] } }
```

```lua
physics.setLayersCollide("enemy", "enemy", false)
engine.create("Bullet", { model = "sphere", body = "dynamic", layer = "projectile" })
local hit = physics.raycast(origin, direction, 50, { layers = { "enemy", "static" } })
```

A layer is saved in scenes by its name (`"layer": "enemy"` in `RigidBody`, `CharacterController` and `Collision`), so
defining layers in another order never breaks a scene; a name nothing defines counts as "default". The layers
themselves and the matrix are also in a scene file when they are not the default (`"layers"`, in the format of
`project.json`), written as they stand when saving. The project (`project.json`, or `engine.physics().layers()` in `setup`) is the
base and a scene is merged into it on load: it can add layers and switch pairs off, but not remove a layer or switch a
pair back on that the base turned off. The next scene load starts from the base again (unless code changed the layers
in between, which then become the base), so layers do not pile up; scenes without the key load as before. The
Settings panel's "Collision layers" has the matrix, with a button that writes it to `project.json`, and
the Rigid Body, Character Controller and Collision panels have a layer dropdown.

Physics keeps Jolt's static/moving broadphase split (an object layer is the collision layer times two, plus whether it
moves), so adding layers costs nothing per frame; characters use the same filters as bodies, and the `Collision` boxes
skip layer lookups entirely while every pair collides.

### Navigation

`engine.navigation()` finds paths that go around obstacles over a navigation mesh made by [Recast and
Detour](https://github.com/recastnavigation/recastnavigation) (compiled into the engine, never in its headers).
`build` takes the triangles of the static and kinematic bodies from the physics world (dynamic bodies, sensors and
characters are not ground and not obstacles: they move or do not block) and voxelizes them, `cellSize` wide (0.2 by
default, a voxel is a quarter of that high). A surface is walkable when its slope is at most `maxSlope`, an agent (a
capsule of `agentRadius` and `agentHeight`, stepping over ledges up to `stepHeight`) fits above it, and it is at least
`agentRadius` from a wall or an edge. The ground is a surface, not a height field: a bridge and the floor under it, two
floors joined by stairs, a ramp and a ceiling each get their own polygons, and a point's height says which one it is on
(the ground is looked for from `stepHeight` above the point to `agentHeight` below it, so a character's Transform and
its feet both work). A ceiling lower than `agentHeight` leaves what is under it unwalkable. What is above the top of the
bounds (a roof) is not seen.

The map is made of tiles of 64 x 64 voxels (12.8 x 12.8 units by default; a map may hold 2048, so about 580 x 580
units, and the bounds are rounded out to whole tiles). `rebuild(min, max)` makes again only the tiles a box touches
(a door opened, a wall fell) and `markDirty()` everything. An island of ground smaller than `minRegionArea` square
units (8 by default) that nothing leads to is dropped: the top of a tall box or wall has no step up to it. A larger one
(a floor reached by a lift, a closed room) is walkable ground that no path from outside leads to. `findPath` gives the
shortest way as points on the ground, wherever the way turns or the ground changes its slope, and nothing when there
is none (never a part of the way). Cell size is the main cost: a 200 x 200 level with 300 boxes builds in about 140 ms
at 0.2 (and 30 ms at 0.5); heights are quantized to a voxel (0.05 units at the default), a path on a ramp stays within about 0.15 units of it, and
one on stairs of 0.25 steps within about a step of their edges. The map is built when asked: call `build` once the level
exists.

```cpp
NavigationSettings settings;   // cellSize, agentRadius, agentHeight, maxSlope, stepHeight, minRegionArea
engine.navigation().build({-10, -1, -10}, {10, 8, 10}, settings);   // or build(settings), over the static bodies
std::vector<glm::vec3> path = engine.navigation().findPath(from, to);   // on the ground; empty if unreachable
bool ok = engine.navigation().isWalkable(point);
engine.navigation().rebuild({4, -1, -2}, {6, 8, 2});   // after a door opened
```

```lua
nav.build({ agentRadius = 0.35, agentHeight = 1.8 })   -- over the scene's static bodies
local path = nav.path(self.position - vec3(0, 0.9, 0), engine.find("Target").position)
if path then self:move((path[2] - self.position):normalized() * 4) end
nav.rebuild(vec3(4, -1, -2), vec3(6, 8, 2))   -- a door opened: only the tiles it touches are made again
local ground = nav.nearest(self.position, 2)   -- the nearest walkable point within 2 units, or nil
```

Settings has "Show navigation", which draws the walkable polygons and the last path over the scene.
[`examples/assets/scenes/navigation.json`](examples/assets/scenes/navigation.json) is a small maze where a character with the script
[`nav_walker.lua`](examples/assets/scripts/nav_walker.lua) walks to a target.

### Enemies and navigation agents

A `NavAgent` makes an entity walk the navigation map on its own: Detour's crowd (`DetourCrowd`, compiled with the rest of
Recast) plans the way to the point it is sent to, steers around walls, corners and the other agents, and each frame
hands the body its velocity. With a `CharacterController` that is the character's `move`, so gravity, steps, slopes and
collisions still apply, and the crowd follows the body: it is put where the body is before every step, so the two never
drift apart (a wall that stops the body slows the agent). Without one the agent moves the Transform itself along the
ground, which is then at its feet; with one the Transform is the capsule's middle as always. Settings (saved in scenes;
where it is going is not): `radius`, `height`, `maxSpeed`, `maxAcceleration`, `stoppingDistance`, `avoidance` (`off`,
`low`, `medium`, `high`: how many samples it takes to go around others), `separation` (how hard agents next to it push
it away), `faceMovement` and `turnSpeed`. A map built again (`nav.build`) or a tile made again under an agent (a door,
streaming) only makes it plan its way anew; its target stays. Up to 256 agents; the crowd's step for 30 agents chasing
one target costs about 0.03 ms a frame on an M-series Mac.

```lua
local guard = engine.create("Guard", { position = vec3(0, 0.9, 0), character = true, agent = { maxSpeed = 3 } })
guard:moveTo(player.position)        -- true, or false with no map / no ground within a unit of the point
if guard:agentState() == "arrived" then ... end   -- "idle", "moving", "arrived" or "unreachable"
guard:setAgentSpeed(1.2)             -- the NavAgent's maxSpeed: a patrol's walk, a chase's run
guard:stopMoving()
if guard:canSee(player, { range = 12, angle = 110 }) then ... end   -- a field of view and a ray that walls block
```

`moveTo` snaps the point to the nearest walkable ground (within a unit). A target nothing leads to (a closed room) sends
the agent to the nearest point it can reach and reports `"unreachable"`. `canSee(target, { range, angle, eyeHeight })`
is true when the target is within `range` of the eye, inside the field of view (`angle` degrees wide, on the ground,
centered on where the entity faces) and a physics ray from the eye to the target's position hits nothing (both
entities' own bodies and sensors are skipped). In the C++ API: `GameEntity::moveTo`, `stopMoving`, `agentState`,
`agentVelocity`, `setAgentSpeed`, `canSee(target, SightOptions)`, `distanceTo`, and `NavAgent` on `EntityDesc::agent`.

[`examples/assets/games/knight/scenes/character.json`](examples/assets/games/knight/scenes/character.json) has three enemy knights on top of the example of the
animation sections, with [`examples/assets/games/knight/scripts/enemy_knight.lua`](examples/assets/games/knight/scripts/enemy_knight.lua) as the base to copy:
a small state machine in Lua (patrol between waypoints named in a `patrol` property, notice the knight with `canSee` or by
being hit, chase with `moveTo` a few times a second, swing when in reach, give up after `loseTime` out of sight). The
engine walks and sees; the decisions are the script's. The enemies swing with the animation's `damage` window
and hurt through the player's own `takeDamage` field: [`knight.lua`](examples/assets/games/knight/scripts/knight.lua) keeps the health (a bar
in [`examples/assets/games/knight/ui/hud.rml`](examples/assets/games/knight/ui/hud.rml)), takes no damage from an enemy in front of the raised shield
(right mouse button) nor during the dodge's `invulnerable` window (Q), flinches with the `hit` layer, goes limp (a [ragdoll](#ragdoll), pushed away from the enemy) at
zero and gets up at the start with the pose blending back. The enemies turn their heads toward the player while they see him ([look-at](#look-at)), and every knight's feet stand on the steps and the ramp ([foot IK](#foot-ik)). Settings > Debug views > "Show agents" draws each agent's next path corners, target,
velocity and state, and the vision cone of what called `canSee` lately (green when it saw its target).

### Navigation links

A `NavLink` joins two places the ground does not: a gap to jump, a ledge to drop from, a ladder. One end is its entity's
position, the other is `to`, in the entity's own space. Paths go over it when that is the shorter way, and an agent that
comes to it walks to its end, is taken across by the engine (through anything in the way, without gravity) and goes on.

```lua
local gap = engine.create("Gap", { position = vec3(-2, 0, 0) })
gap:setNavLink({ type = "jump", to = vec3(4, 0, 0), jumpHeight = 0.5 })                     -- an arc
ledge:setNavLink({ type = "jump", to = vec3(0, -3, -2), bidirectional = false })            -- only down
ladder:setNavLink({ type = "climb", to = vec3(1.2, 3, 0), duration = 2 })                   -- a straight line

-- on the agent's script: play the animation
function onNavLink(self, link, phase)   -- "start" as it leaves the ground, "end" as it is over
  self.model:play(phase == "start" and "Jump" or "Run")
end
```

- **Ends:** each needs walkable ground within `radius` (0.6) of it and about a step up or down. The map stays an agent's
  radius away from edges, so put them a little inside. The far end must be in the same tile of the map as the near one or
  in one beside it: up to 12.8 units always is, at the default cell size. A longer link is warned about and ignored.
- **Types:** `jump` goes over an arc that clears the higher end by `jumpHeight`, in the time a thrown body takes; `climb`
  is a straight line at half the agent's `maxSpeed`; `walk` one at its speed, on its feet: `onGround` stays true and
  `velocity` is the walk's, so the walking animation goes on (over the others it is off the ground). `duration` sets the seconds instead.
- **`manual`:** the engine stops at the link, calls `"start"`, and the agent's script sets its position (neither gravity nor `move`
  moves it) until it calls `self:finishNavLink()`. `entity:teleport` ends the crossing too.
- **Changing it:** a link added, moved, changed, disabled (`enabled`) or removed has its tile of the map made again in the
  background. A link that moves every frame (on an elevator) would do so all the time: switch `enabled` at the stops.
- **`nav.path`** goes over links too, both ends among its points: a script that walks a path itself has to cross them itself.
- **On the way:** `agent:navLink()` is the link being crossed, or nil. `stopMoving` in the air lets it land first. An agent
  with `useLinks = false` never takes any (a troll too big to jump). Several agents may cross at once.
- **Editor:** Add component > Nav Link, with a handle for each end ("Edit in viewport"); "Show navigation" draws every link,
  red when an end has no ground.

C++: `GameEntity::setNavLink(NavLink)`, `removeNavLink`, `navLink`, `finishNavLink`, `Engine::onNavLink`.
[`examples/assets/scenes/nav_links.json`](examples/assets/scenes/nav_links.json) has a gap, a ladder and a drop.

### Ragdoll

A character that goes limp and falls by physics: `entity:ragdoll(true, { impulse = vec3, at = vec3 })` on the character (the entity
with the `CharacterController`), on its model, or on a parent of either. C++: `GameEntity::ragdoll(on, RagdollOptions)`,
`isRagdoll()`. The limp state is not saved in scenes (the game puts a character in it); the settings below are.

```lua
-- the killing blow: push it away from the attacker, at the chest (the default point)
knight.model:ragdoll(true, { impulse = (knight.position - attacker.position):normalized() * 90 })
...
knight.model:ragdoll(false, { blendBack = 0.6 })   -- get up: the pose blends back to the animation over 0.6 s
if knight.model:isRagdoll() then ... end           -- true while the bodies are there (not while blending back)
```

- **On**: a jointed capsule per bone is made at the pose the character has now, moving with the character's velocity (a character
  that falls dead while running keeps running as it goes). The `CharacterController` steps out of the physics world
  (`onGround` is false, `move` is ignored) and the animation stops posing the bones that have a body: the skeleton follows the
  bodies every frame (the nodes with no body, like hands and toes, follow their parent). The character's `Transform` follows the hips, so the model,
  its bounds and the camera that follows it are where the body is. `impulse` (kg * units/s) is shared: half at `at` (a world point, the
  chest by default) on the nearest bone, half over all of them by mass. A second `ragdoll(true, ...)` on a limp character is a second blow.
- **Off**: the bodies go, the character is put on the ground below where the hips ended, turned to face the way the body lies
  (the hips' front if it lies level, else head-first for face down and feet-first for face up), and its controller is back;
  the pose blends from the ragdoll's, as it was, to the animation's over `blendBack` seconds (0: at once). Move the character (a respawn
  point) right after `ragdoll(false)`: the blend goes along with it.
- **Description**: made from the skeleton: the bones are found by name (the same as [foot IK](#foot-ik)): hips, spine, chest,
  head, upper and lower arms and legs and feet (hands are left to the forearm). Each capsule runs from its bone to the next
  one's joint; the radius is a share of the model's height by the bone's role, the mass a share of 70 kg; the joints are swing-twist
  (shoulders, hips, spine, head, ankles) or hinge (elbows and knees, which bend the way they do on a person: forearms forward,
  shins back, about 145 degrees) with the limits a person has, measured from the pose the ragdoll starts in. A skeleton that is not a humanoid the
  names say (no hips, head, two legs and two arms) cannot go limp: the call returns false and logs why.
- **`assets/ragdolls/<model file name>.json`** changes it: `{ "mass": 70, "feet": true, "bones": { "upperarm.l": { "radius": 0.07,
  "mass": 3, "swing": 80, "twist": [-40, 40] }, "lowerleg.l": { "flex": [0, 140] }, "head": { "skip": true } } }`
  (names are the skeleton's nodes; radius in model units; `skip` leaves a bone to the one above). A bone also takes `length`
  (its capsule's length), `swingNormal` and `swingPlane` (the swing cone's two half-angles, degrees; `swing` sets both).
  The editor's **Ragdoll** section (Properties, for an entity with a skinned humanoid model) writes this file: Save writes what
  the file had (skipped bones included) with the values changed in the panel on top, Revert reads it again. Go limp and Get up work in Play.
- **Hurtboxes** (`RagdollSettings::hurtboxes`, `entity:setRagdollSettings{ hurtboxes = true }`): a weapon's sweep tests a capsule
  per bone, posed by the animation, instead of the character's capsule, and says which bone it hit (`hit.bone`). They are not
  the ragdoll's capsules, which stay thin so a limp body does not catch on itself: each is fitted to the mesh around its bone
  when the model loads (the skin that bone moves most, hands with the forearm, and rigid pieces hung right on a bone such as a
  helmet; not a sword or shield hung from a hand slot), thick enough to hold 95 % of those vertices and as long as they reach.
  The ragdoll file adjusts them: `"hurtScale": 1.2` thickens every one, and a bone takes `hurtScale` or `hurtRadius` (model units)
  of its own; the Ragdoll section shows each bone's hurtbox radius and edits its Hurt scale. Settings > Debug views > Show hitboxes
  draws them in yellow.
- **Ragdoll settings** (`RagdollSettings`; `entity:setRagdollSettings{ asset, massScale, startLimp, blendBack }`, `entity:removeRagdollSettings()`, `engine.create{ ragdoll = {...} }`; in the editor the Ragdoll section's "This character" fields, stored on the first change, Reset drops them): one character's settings, saved in scenes and prefabs. `asset` names another ragdoll file under `assets/` for this character only, so two characters sharing a model can differ; `massScale` multiplies every body's mass; `startLimp` makes it go limp as the game runs (a corpse placed in the level, not while editing); `blendBack` is the get-up blend when `ragdoll(false)` gets no `blendBack`. It sits on the character or on its model (the one nearer the model wins). Without it a humanoid still goes limp from script, with the model's file and the defaults.
- **Editor**: the Ragdoll section's bones are the file the character uses, shared by every entity naming it (the label says which). Asset edits are undone with Ctrl+Z, interleaved with the scene's undo in the order they happened; Undo does not touch the file, Save does. The component's fields are scene edits.
- **Physics**: the bodies are dynamic, on their own `ragdoll` collision layer (so `setLayersCollide("ragdoll", "enemy", false)`
  keeps corpses out of the way), collide with the world and not with each other nor with their character, and give no
  contact events (`onContact`) to the entity. A ray or an overlap query that hits one reports the character's entity, so a sword
  still finds a body on the ground. Navigation ignores them. Destroying the character takes its bodies with it, and so does stopping the game.
- **Stability**: capsules with friction, joint friction and damping, and more solver iterations than a prop gets; the knight comes to rest in
  about four seconds. A joint's limits are soft under a hard blow (the worst seen is a few degrees past).

The example: the player knight and the enemy knights of [`character.json`](examples/assets/games/knight/scenes/character.json) and its training
dummy go limp with a push away from the blow ([`knight.lua`](examples/assets/games/knight/scripts/knight.lua),
[`enemy_knight.lua`](examples/assets/games/knight/scripts/enemy_knight.lua), [`knight_dummy.lua`](examples/assets/games/knight/scripts/knight_dummy.lua)), instead of the
`Death_A` clip, and get up with the pose blending back (the player at the start; `K` toggles it).

### Skeletal animation

glTF models with skins and animations play their clips: vertices follow up to four joints each, parts without a skin
follow their own node (a sword in a hand), clips use linear, step or cubic-spline keys, and switching clips crossfades.
What fades out is what is on screen: a blend of clips fades out whole, a clip keeps its own speed and loop, and switching
again in the middle of a fade fades out the pose the first one had reached, so nothing jumps. Shadows, sun and point lights
alike, follow the pose.

```cpp
Entity hero = engine.entities().create("Hero").withModel("../assets/models/hero.glb", {0, 0, 0})
    .withAnimation("Idle").build();
engine.entity(hero).play("Run");          // fades over from Idle in 0.2 s; also (clip, fadeSeconds, loop)
engine.entity(hero).clips();             // the model's clips, in file order

auto &animator = engine.get<Animator>(hero); // speed, time, loop, playing
```

`./bin/engine view model.glb` plays an animated model's first clip and switches clips with `1`-`9`. The Properties
panel picks a clip and scrubs through it; `Animator` is saved in scenes ([`examples/assets/scenes/animation.json`](examples/assets/scenes/animation.json)).
[`tools/generateAnimatedTestModel.py`](tools/generateAnimatedTestModel.py) writes the small test model it uses
([`tools/generateRootMotionTestModel.py`](tools/generateRootMotionTestModel.py) the one for root motion), and
[`tools/trimGlb.py`](tools/trimGlb.py) cuts a glTF down to some of its clips and nodes (it made the knight, below). Skinned
models are drawn instanced like any other mesh: the frame's poses sit in one buffer texture (texture unit 16, three
texels per joint), so any number of joints per model is animated, limited only by what the driver's
`GL_MAX_TEXTURE_BUFFER_SIZE` holds for all the models of a frame (at least 21845 joints; a model that does not fit is
drawn in its rest pose and logged once). Morph targets are not supported.

#### Clips shared between models

A model can play the clips of another file, so a family of characters needs one pack of animations instead of a copy in
each, and a humanoid can use clips made for another. Name the files in `<model>.import.json`, beside the model, and they are
read with it, in the background (dropping a model on the Animator section of the Properties panel writes this):

```json
{ "animations": [
  "models/packs/melee.glb",
  { "file": "models/packs/run.glb", "name": "Run", "bones": { "Bone.012": "upperarm.l", "Spine1": null } } ] }
```

or add them while the game loads, with `hero:addClips("models/packs/melee.glb", { name = "Run", bones = { Spine1 = false } })`
(C++: `hero.addClips(file, options)`; the options are optional). Every entity of the model has them from then on, and they
are like its own: state machines, blends, layers, events, root motion and IK. They are converted once, when they are read.

- **Bones** are matched by name; case, separators (`upperarm.l`, `UpperArm_L`) and what the rig puts before each
  (`mixamorig:Hips`, `Character1_Hips`) make no difference. What the names leave is matched by its part in the body, for the
  usual names of KayKit, Mixamo, Maya's HumanIK, 3ds Max's Biped and Unreal: hips, back, neck, head, shoulders, arms, hands,
  legs, feet. `bones` says which is which for the rest (its bone, then this model's; `null` leaves one out). The Animator
  section lists what was found for each file, and changes it; **Remove its clips** there takes a file out again.
- **One rig** (the names are enough, both rest in the same posture): keys are carried over as turns from the rest pose, so
  the bones' axes may differ. Movements of the hips and root scale with the skeleton; each bone keeps its own length.
- **Different rigs**: poses are carried over, 30 or more a second. Arms and legs point where the source's do even if one
  model rests in a T and the other in an A; the turns of a bone the model does not have (a third spine) reach those after it;
  models facing other ways are turned to agree; the hips move in proportion to their height over the feet. Hands and feet are
  not placed exactly: with arms of another length, a two-handed grip may drift.
- A clip with a name the model already has is not added. `name` names the clip of a file that has only one; without it, one
  called what the exporter calls them all (`mixamo.com`, `Take 001`) takes the file's name.

### Animation state machines

An `AnimationStateMachine` component drives an entity's `Animator` from a JSON file: states that play a clip (or a blend
of clips), parameters the game sets, and transitions that cross-fade between states. A character is then driven by
parameters (`speed`, `grounded`, a `jump` trigger) instead of calling `play` at the right moments.
[`examples/assets/animators/tentacle.json`](examples/assets/animators/tentacle.json) is a small example for the tentacle model.

```json
{
  "default": "idle",
  "params": {
    "speed":    { "type": "float", "source": "speed" },
    "grounded": { "type": "bool",  "source": "grounded" },
    "jump":     "trigger"
  },
  "states": [
    { "name": "idle", "clip": "Idle" },
    { "name": "move", "blend": { "param": "speed", "clips": [{ "clip": "Walk", "at": 0.5 }, { "clip": "Run", "at": 4 }] } },
    { "name": "air",  "clip": "Fall", "loop": false }
  ],
  "transitions": [
    { "from": "idle", "to": "move", "fade": 0.2, "when": [{ "param": "speed", "op": ">", "value": 0.1 }] },
    { "from": "move", "to": "idle", "fade": 0.2, "when": [{ "param": "speed", "op": "<=", "value": 0.1 }] },
    { "from": "any",  "to": "air",  "fade": 0.1, "when": [{ "param": "grounded", "op": "false" }] },
    { "from": "air",  "to": "idle", "fade": 0.1, "when": [{ "param": "grounded" }] }
  ]
}
```

- **`params`**: a name to `"float"`, `"bool"` or `"trigger"`, or to `{ "type", "default", "source" }`. A bool is 0 or 1; a
  trigger stays raised until a transition that waits for it fires, which uses it up. `source` (`speed`: horizontal
  speed, `verticalSpeed`, `grounded`) feeds the parameter every frame from the entity's `CharacterController`.
- **`states`** (a list, the first is the default unless `"default"` names one): a `name` and either a `clip`, or a `blend` over a float
  parameter: `clips` is a list of `{ "clip", "at" }`, and between two neighbours the two clips are mixed by where the value
  falls (one clip alone beyond the ends). A blend's clips play in step, whatever their lengths. Also `speed` (1) and `loop` (true).
- **`transitions`** (checked in order, at most one fires per frame): `from` a state name or `"any"` (default; it never
  restarts the state it is in), `to`, `fade` seconds (0.2), `exitTime` (the share of the state's clip played before it may
  fire, 1 is the end; a transition with neither `exitTime` nor `when` waits for 1), and `when`, a list of conditions that
  must all hold: `{ "param", "op", "value" }` with `op` one of `>`, `<`, `>=`, `<=`, `==`, `!=` (floats), `"true"` or
  `"false"` (bool; the default for a bool), `"trigger"` (the default for a trigger).

The file is read once and again when it changes on disk. A missing or invalid file is logged with the reason and the
machine does nothing. Scene and prefab files store the component as `"AnimationStateMachine": { "path": "animators/character.json",
"params": { "speed": 0.0 } }`; the state is not saved, a loaded scene starts in the default state.

```cpp
hero.setAnimator("animators/character.json");  // adds the machine (and an Animator), starts it in the default state
hero.setParam("speed", 3.5f);                  // or a bool: hero.setParam("grounded", true)
hero.trigger("jump");
hero.animationState();                         // "move"
engine.onAnimationStateChanged([](const GameEntity &e, const std::string &from, const std::string &to,
                                  const std::string &layer) { /* layer: "base", or a layer's name */ });
```

In Lua: `hero:setAnimator(path)`, `hero:setParam(name, number|boolean)`, `hero:param(name)`, `hero:trigger(name)`,
`hero.animationState`, and an entity script's `onStateChanged(self, old, new, layer)` (not called for the default state it
starts in; `layer` is `"base"` for the top-level states).

A manual `hero:play(clip)` (or `hero.play` in C++) takes the Animator over: the machine keeps running, evaluating
parameters and transitions, but stops driving the Animator until its next state change, which fades from the clip played
by hand. `setAnimator(path)` again restarts the machine. The Properties panel shows the machine (drop a file from the Assets
panel on its `File` field, or on an entity in the viewport), its current state, and a widget per parameter (a drag value, a
checkbox, a button for a trigger) to drive a character while the game plays, and under the state, each layer with its state
and its weight now (read only).

### Animator window

View > Animator (or "Open in Animator" in a Properties section, or double-click a file under `animators/` in Assets) opens a state machine file as a node graph. Each layer has its own canvas (the tabs above it), with the parameters on the left and the selected state, transition, layer or parameter on the right.

The timeline strip under the canvas shows the selected state's events on its clip (the "Timeline" button in the toolbar hides it). Each row is an event name; points are diamonds, windows are bars. The ruler is normalized (0 to 1), with seconds and frames when the clip's length is known (30 fps; a blend's cycle is normalized only). A drag moves a point or a whole window, or one edge of a window, snapped to frames (or to 0.01 when the length is unknown); hold Alt to move freely. Double-click on a row adds that name there; double-click below the rows, or "+ Event", asks for a name and point or window at the playhead. Right-click an event to rename it (or every event of its name in the state), convert it between point and window, or delete it; Delete removes the selected event. The playhead follows the running state, or can be dragged on the ruler when the state is not running. Events stay sorted by their start within a state.
- **Edit:** right-click the canvas for New state or New blend state, right-click a node for Set default, Make transition (then click the target) or Delete. Shift+drag from a node onto another makes a transition. Drag nodes to place them, middle-drag, Alt+drag or right-drag to pan, the wheel to zoom, F to frame all. While the window has the keyboard (or the mouse is over its canvas), Delete and Ctrl+C/V/D act on the canvas selection, not on the scene. Delete removes the selection. A transition's conditions, its priority among the transitions from the same state (Move up/Move down) and a state's clip, blend, speed, loop, root motion, foot IK and events are edited in the inspector.
- **Save:** Save writes the file in a compact layout (short objects on one line), keeping keys the editor does not know. A file that does not load is shown in red, and Save asks before writing it.
- **Undo:** each edit is an undo step, shared with Ctrl+Z for the scene. Revert drops the unsaved edits.
- **Live reload:** every valid edit that changes the machine (node moves do not) reaches the running machines at once (in edit mode and in Play), without restarting the scene. A running machine keeps its state if that state still exists, else it goes to the default, and keeps its parameter values. A file that fails to load keeps the last version that did running (the error goes to the log). Its live state shows a progress bar of the clip it plays.
- **Positions:** node positions are kept in a top-level `"editor"` object (`"positions": {"base": {"locomotion": [x, y]}}`). The runtime ignores it. A state without a position is laid out automatically.

### Animation layers

A state machine file can have layers that play over the top-level states (the base layer, called `"base"`): swing a sword
or block with the upper body while the legs go on walking, flinch when hit. Each layer is a machine of its own, with
states and transitions in the same syntax; the parameters are shared by all of them, and a file without `"layers"` works
as it always did.

```json
"layers": [
  { "name": "upper",
    "mask": { "spine": 0.5, "chest": 1 },
    "weight": 1.0,
    "states": [ { "name": "none" }, { "name": "attack", "clip": "1H_Melee_Attack_Chop", "loop": false } ],
    "transitions": [
      { "from": "none",   "to": "attack", "fade": 0.1, "when": [{ "param": "attack" }] },
      { "from": "attack", "to": "none",   "fade": 0.2 } ] },
  { "name": "hit", "additive": true, "mask": ["spine"],
    "states": [ { "name": "none" }, { "name": "flinch", "clip": "Hit_A", "loop": false, "reference": "Idle" } ],
    "transitions": [ ... ] }
]
```

- **`name`**: not empty, not `"base"`, not used twice. Layers apply in file order, each over the result of the ones before.
- **`mask`**: the nodes (bones) the layer acts on: a list of names (weight 1 each) or `{ "spine": 0.5, "head": 0 }`. A node
  takes the weight of the nearest node listed above it in the skeleton (itself included), 0 when there is none, so
  `["spine"]` is the spine and everything under it (chest, arms, head), and a `0` carves a part out. Without a mask the
  whole skeleton is affected. A name the model lacks is logged once. The weights are worked out once per file and model.
- **`weight`**: a number from 0 to 1 (1), or the name of a float parameter (clamped to 0..1), to fade a layer by hand.
- **states**: as in the base, and a state with no `clip` and no `blend` is allowed here (and only here): while the layer is
  in it, the layer shows nothing. `"default"` names the first state to be in (the first by default).
- **`additive`**: instead of replacing the pose below, the layer adds what its clip does beyond a reference pose: the
  rotation change (the reference's inverse times the clip's, applied in the node's own space after what is below), the
  difference of the positions, and the ratio of the scales, all scaled by weight and mask. The reference is the first frame
  of the state's clip, or of the clip the state's `"reference"` names; a blend state uses the first frames of its two clips,
  mixed by the blend, and a state's own reference is used for the whole state, so give a layer's states the same
  `reference` when they should not shift the pose against each other. A node the clip does not animate adds nothing.
- Entering a state that plays something: the layer's presence rises from 0 to 1 over the transition's `fade`, showing only
  the new clip. Entering an empty state: the presence falls to 0 over the fade while the old clip plays on. From one clip
  to another the poses crossfade. Interrupting a fade starts from the presence it had reached, so nothing jumps. A layer
  whose weight times presence is 0 is not sampled (its states go on running).
- **Triggers** are used up after every layer has had its turn in the frame, so two layers waiting for the same trigger
  both react; within a layer at most one transition fires per frame, as in the base.
- A manual `play` takes over only the base layer; the other layers go on on top of it. They also apply over the rest pose
  when the base clip is missing from the model. Restarting the machine puts every layer back in its default state, and a
  file that changes on disk is matched layer by layer by name (new layers start in their default state).

```cpp
hero.animationLayerState("upper");   // "attack"; "" for a layer the file has not, "base" is animationState()
hero.animationState("upper");
```

In Lua: `hero:animationLayerState("upper")`. [`examples/assets/games/knight/animators/knight.json`](examples/assets/games/knight/animators/knight.json) is the knight's
machine: a locomotion blend by `speed` (Idle, Walking_A and Running_A at the speeds their feet cover, so they do not slide),
jump, landing, dodge and death in the base, an `upper` layer for the sword swings (two in a combo if the button is pressed
again) and the shield, and an additive `hit` layer. [`examples/assets/games/knight/scenes/character.json`](examples/assets/games/knight/scenes/character.json) puts it
in a small level with [`examples/assets/games/knight/scripts/knight.lua`](examples/assets/games/knight/scripts/knight.lua) (`./bin/engine scene ../examples/assets/games/knight/scenes/character.json`:
WASD runs, Shift walks, the mouse turns the camera, Space jumps, the left mouse button attacks, the right
one blocks, Q dodges (by root motion, below), H plays a hit, K lies down). A training dummy stands a few steps ahead: the sword only hurts
during the `damage` window of each swing (animation events, below), the dummy flinches once per swing whose blade passes through it,
falls after three hits and gets up a few seconds later.

### The duel: combat out of modules

[`examples/assets/games/duel`](examples/assets/games/duel) is a small game of its own: the knight against a guard, with
stamina, poise and moves that commit. `./bin/engine scene ../examples/assets/games/duel/scenes/arena.json` is the practice
arena (`arena_group.json` has three guards, one of each kind, `arena_boss.json` the boss), `scenes/map.json` the level with its
three streamed areas, whose guards differ only by their script's properties, and the boss in the cathedral's chapel. WASD walks, Shift runs, the left mouse button attacks (F, or Shift with it, the heavy one), the right one
blocks, Space dodges, Tab or the middle button locks on, E lights a bonfire, rests at it and walks through a boss's fog; a gamepad works too ([`input.json`](examples/assets/games/duel/input.json)).

The rules are Lua modules in [`scripts/combat/`](examples/assets/games/duel/scripts/combat), each of which knows as little as it can:

| Module | What it is |
|---|---|
| `stamina.lua`, `poise.lua`, `input_buffer.lua` | A value with its rules; no engine calls, no knowledge of who has it |
| `fighter.lua` | What a blow does to health, stamina, poise and shield. The parts are given to it, and all but the health are optional |
| `turns.lua` | Who may attack someone now: a group comes in one at a time, in the order it asked |
| `patterns.lua` | What a boss does next: chains of moves as data, chosen by distance, phase, weight and cooldown |
| `wave.lua` | A blow through the ground, to everyone around |
| `moves.lua` | The moves as data: cost, damage, reach, lunge |
| `performer.lua` | Plays a move on the animation state machine and knows when it is over |
| `duelist.lua` | The body they all share; `player.lua`, `guard.lua` and `boss.lua` only decide what to do |
| `feedback.lua` | Hit stop, camera and gamepad shake, sparks, dust, sounds |

What outlives a fight is in `scripts/world/checkpoint.lua`: where the player comes back to, and what a rest brings back. The
last bonfire used is kept in save slot 1, also when its area is not loaded. A dead guard writes `dead` in its saved state, so
it is still lying there after its area is streamed out and in; the guards have `"respawn": true` in the scene, and
`save.respawn()`, called when the player rests or dies, forgets it for all of them, loaded or not. The boss has no `"respawn"`: beaten, it is gone from the slot for good.

What the player can use with E is any entity tagged `usable` with a `prompt` and a `use` function: a bonfire
(`bonfire.lua`), or the fog in a boss's doorway (`world/fog_gate.lua`), which wakes the boss, closes behind the player and lifts
when the boss is dead.

### Animation events

A state can name moments and windows of its clip, and the game hears of them: a sword that only hurts during part of a
swing, invulnerability during a dodge, a footstep. In the state's JSON, base or layer, clip or blend:

```json
{ "name": "attack", "clip": "1H_Melee_Attack_Chop", "loop": false,
  "events": [ { "name": "swoosh", "at": 0.3 }, { "name": "damage", "from": 0.35, "to": 0.6 } ] }
```

- **`at`** is a moment (a *point* event), **`from`** and **`to`** a window (both, `from` less than `to`; not mixed with
  `at`). All are shares of the clip, 0 its start and 1 its end (the unit of `exitTime`); in a blend, of the cycle. A state
  with no clip to put them on (a layer's empty state), a share outside 0..1, or a missing name makes the file not load,
  with the reason in the log.
- **Measured on the playback clock**, the one that moves the clip (so it follows the state's `speed`, a loop, a blend's
  mix), not on the seconds in the state. A point fires once each time the clock crosses it: `at: 0` in the first frame
  the clock moves after the state is entered, `at: 1` when a clip that plays once reaches its end, and in a loop once per
  lap (`at: 0` and `at: 1` both at each turn, the end of a lap first), several laps in one frame included. Going backwards
  (negative `speed`) crosses them too. Nothing fires while the clock stands still: paused, `speed` 0, a clip that has
  ended, `Animator.playing` false.
- **A window** has a `begin` when the clock enters `[from, to)` and an `end` when it leaves; a frame that jumps over a
  window gives both, in that order, and a loop opens and closes it every lap (`to: 1` closes it at the end of a clip that
  plays once). **Every begin gets its end**: when the state is left (by any transition, in its layer), the machine is
  restarted or removed (`setAnimator`, the component removed), a manual `play` takes the base over, the definition is
  read again without it, the layer disappears, or the layer's weight times presence is 0 (it shows nothing: it is silent
  then). Destroying the entity tells nobody and keeps nothing.
- **Only the state the layer is in** speaks: never a clip that is fading out, a blend's events fire once (not per clip),
  a clip played by hand is silent on the base, and a state whose clip the model lacks has none.
- **Order**: in the order crossed within a layer, the base first and then the layers in file order, after the frame's
  state changes. They are collected while the machines run and delivered after, so a listener may destroy entities, call
  `setAnimator`, trigger or play; the entity is checked to be alive before each call, and the windows a listener closes
  are heard in the same frame.
- A file with no `events` costs nothing, and a state without them a check of its list: no allocation, no string work.

```cpp
engine.onAnimationEvent([](const GameEntity &e, const AnimationEvent &event) {
    // event.name, event.phase (Fire, Begin, End), event.layer ("base" for the top-level states), event.state
    if (event.name == "damage")
        e.inAnimationWindow("damage");   // true for a Begin, false for an End
});
hero.inAnimationWindow("invulnerable");  // true from its begin until its end, in any layer
```

In Lua the script of the entity that has the machine (the one `onStateChanged` goes to; nothing is passed up to a parent,
so a script that wants a child's windows asks `child:inAnimationWindow(name)` each frame) gets
`function onAnimationEvent(self, name, phase, layer)`, with `phase` "fire", "begin" or "end". The editor's inspector shows the
open windows next to the state and the layers. The knight's machine has a `damage` window on each swing (found by
measuring where the sword moves fast in front of it), `invulnerable` during the dodge and `step` at the two foot plants
of the locomotion cycle; [`examples/assets/games/knight/scripts/knight.lua`](examples/assets/games/knight/scripts/knight.lua) asks the model whether `damage` is open
and sweeps the sword's hitbox ([bone sockets and hitboxes](#bone-sockets-weapon-hitboxes-and-hidden-parts)) while it is.

### Root motion

A clip can move its root bone, a character that lunges, rolls or climbs. By default that slides the mesh away from the
entity that is supposed to be there; with root motion the root's **horizontal** movement is taken out of the pose (the root
stays where the clip starts, so the mesh stays on the character) and given to the character instead. It is opt-in per
state, in the machine's file:

```json
{ "rootBone": "root",
  "states": [
    { "name": "dodge", "clip": "Dodge_Forward", "loop": false, "rootMotion": { "scale": 6.3 } },
    { "name": "roll",  "clip": "Roll", "rootMotion": { "rotation": true } },
    { "name": "lunge", "clip": "Lunge", "rootMotion": true } ] }
```

- **`rootMotion`** is `true`, or `{ "scale": 1, "rotation": false }`: `scale` multiplies the movement (a clip authored in
  place with a token root movement, like the knight's 0.25 units, can be given the distance the game wants);
  `rotation` also takes the root's turn about the vertical axis out of the pose and turns the character by it. Only the
  states of the base layer have it (a layer's does not load: layers do not move the character).
- **`rootBone`** (graph level) names the node whose movement counts. Without it, it is the first node at the top of the
  skeleton (the scene's node and its children, in order) that some clip moves, else the skeleton's root; which one was picked
  is logged once per model. The root's own parents are taken at their rest transform.
- **What moves**: the delta of the root's translation between the previous and the current clock of the clip, so loops
  (also several laps in a frame), a clip that stops at its end, a negative `speed`, and blends (the clips' deltas mixed
  like the pose) are exact. A crossfade moves by each side's delta times its share of the pose (`mix` for the clip that comes in,
  `1 - mix` for the one going out), and a side whose state has no root motion adds none: the character
  does not jump when a state with root motion is entered or left. **Vertical is never taken**: `y` stays in the pose
  (gravity, slopes and steps are the CharacterController's), and the layers have none.
- **Who moves**: the delta goes through the model entity's world transform (its scale and turn count) and moves the nearest
  entity, from the one with the machine up its parents, that has a `CharacterController` (the knight's capsule moves though the
  machine is on its child model), as a velocity for that physics step (`move`), so walls, slopes and steps still apply. With no
  `CharacterController` anywhere it moves the machine entity's own `Transform` (not the topmost parent: the entity that
  is animated is the one the animation is about; parent a `CharacterController` to move the whole). The turn, when asked, goes
  to the `Transform` of the same entity.
- **Who owns the movement**: while a state with root motion is active (its share of the pose is above 0, which includes the
  fade out of it), root motion owns the horizontal `move` of that character: what a script (`entity:move`) or a `NavAgent`
  sets is replaced, and the next frame after it ends it is given back. `entity:rootMotionActive()` (on the model or on the
  character it moves) says whether that is so, and `entity:rootMotionDelta()` is what it moved the entity by in the last
  step, in the world. A script that plays an attack with root motion should therefore not also move the character.
- **Order**: the animation is evaluated after physics, so the delta of frame *n* is applied in the physics step of frame
  *n + 1*: the body is one frame behind the clip. The pose never is (the root is pinned, the mesh is the body's child), so
  nothing slides; the extra frame shows only as the character starting to move, and stopping, a frame after the clip.
- **A clip played by hand**: `hero:play("Roll", { rootMotion = true })` or `{ rootMotion = { scale = 2, rotation = true } }`
  (also `{ fade = 0.1, loop = false, rootMotion = true }`; C++: `play(clip, fade, loop, RootMotion{true, 2.0f, true})`). Playing
  it again without the option takes it back.

The knight's dodge ([`examples/assets/games/knight/animators/knight.json`](examples/assets/games/knight/animators/knight.json)) is `Dodge_Forward` with
`"rootMotion": { "scale": 6.3 }`: the clip moves its root 0.25 units in 0.4 s and the model is scaled 0.8, so the scale
makes it cover about 1.2 m, what the script's push used to (the script only turns the knight toward the dodge). Death keeps
its movement in the hips, below the root, so the mesh falls where the knight is. Costs nothing for the states without it.

### Foot IK

Feet that stand on stairs, ramps and uneven ground instead of sliding through them or hanging over them, and a pelvis that
drops so the lower foot reaches. It is opt-in per state machine, in the file, and costs nothing for a machine without it:

```json
{ "footIK": true,
  "states": [
    { "name": "locomotion", "blend": { "param": "speed", "clips": [ ... ] } },
    { "name": "air", "clip": "Jump_Idle", "footIK": false } ] }
```

`"footIK": true` finds the legs by the bones' names (`upperleg.l`, `thigh_r`, `mixamorig:LeftUpLeg`, ... in
[`rendering/resources/skeletonRoles.h`](src/rendering/resources/skeletonRoles.h)); a rig named otherwise says which bones are the legs:
`"footIK": { "legs": [{ "hip": "thigh_L", "knee": "shin_L", "foot": "foot_L" }, ...], "pelvis": "hips", "maxStep": 0.4 }`
(`maxStep`, 0.4 world units, is how far above and below the character's feet it looks for ground). A state says
`"footIK": false` to turn it off in that state (a base layer state only).

- **What it does, each frame**, on the pose after the clips and layers and before the joint matrices: a physics ray goes
  down from each foot (and one from the model's origin) to find the ground, skipping the character itself, sensors and
  ragdolls; the animation stands on the highest of the three (the one the capsule rests on), and each foot is moved by how
  far its own ground is from that, with an analytic two-bone solver (hip, knee, foot) that keeps the way the knee bends,
  and the pelvis lowered by the lowest foot's need so it can reach; the sole leans to the ground's slope, up to 30 degrees. All of it
  is smoothed over time, so a step does not pop.
- **Planted feet only**: a foot the clip lifts off the ground (a swing, a step) is left to the clip; the weight goes from 1
  at the ankle's own height to 0 about 0.18 units above it. On flat ground nothing changes (the pose equals the animation's).
- **Fades out** (about a tenth of a second) in the air (the `CharacterController`'s `onGround` is false), in a state with
  `"footIK": false`, and while a state with [root motion](#root-motion) moves the character (a dodge roll's feet are not on the
  ground to plant). A model with no `CharacterController` counts as on the ground.
- Assumes the model's origin is where its feet stand (the knight's is) and that it faces +Z in its own space (glTF's front).
- **Cost** (M-series Mac, Release): about 2 microseconds per character per frame on flat ground (three rays and a few
  matrix passes), the "foot ik" row of the profiler; 400 knights: 0.9 ms. Machines without the graph's `footIK` pay a branch.

In the example, [`animators/knight.json`](examples/assets/games/knight/animators/knight.json) has `"footIK": true` and turns it off in the `air`,
`landing` and `dead` states: walk the knight onto the steps of [`character.json`](examples/assets/games/knight/scenes/character.json) and its feet
land on each one.

### Look-at

`entity:lookAt(target, options)` turns bones of the entity's skeleton toward a point, or toward another entity (followed as it
moves), after the animation: a guard's head following the player, a turret's operator watching. `entity` is the animated
model, or an entity above it (the knight's capsule: the first skinned model below it is used). `lookAt(nil)` lets go.

```lua
enemy.model:lookAt(player, { maxAngle = 60, weight = 0.9 })     -- chest and head toward him
enemy.model:lookAt(vec3(4, 1.6, 0), { bones = { "head" }, offset = vec3(0, 0.2, 0) })
enemy.model:lookAt(nil)                                          -- let go: it eases out
if enemy.model:isLookingAt() then ... end
```

C++: `GameEntity::lookAt(point | entity, LookAtOptions)`, `stopLookAt()`, `isLookingAt()`.

- **Options**: `weight` (0 to 1, how much of the turn it takes), `maxAngle` (degrees the bones may turn in all, away from where
  the animation has them; 70), `speed` (how fast it follows, 1/s; 8: it eases in and out, so a target that jumps
  does not snap the head), `bones` (names, root first; the turn is shared equally among them; default the humanoid's chest and head)
  and `offset` (added to the target: aim at an entity's head, not its middle).
- The last bone's front is the model's +Z at rest (glTF), whatever the bone's own axes are; the bones turn about themselves so the front
  points at the target, as far as `maxAngle` lets them. A skeleton without the bones ignores the call (logged once).
- A machine's layers, foot IK and the rest of the pose are not touched: it works on the final pose, so it also turns the head over an
  attack. About 2.5 microseconds per entity per frame while it is on. The enemy knight
  ([`enemy_knight.lua`](examples/assets/games/knight/scripts/enemy_knight.lua)) calls it while it sees the player and lets go when it does not.

### Spring bones

Secondary motion for capes, hair, ropes, tails and banners: a `SpringBones` component on an animated model simulates every
skeleton node below each chain's `root` bone in world space after the animation (and after look-at and ragdoll overrides), so
moving or turning the character makes the chain lag, hang with gravity, spring back toward the animated pose, and stay out of
simple sphere and capsule colliders attached to bones of the same skeleton.

In a scene or prefab (`"SpringBones"`):

```json
"SpringBones": {
  "chains": [
    { "root": "cape_1", "stiffness": 1.5, "drag": 0.3, "gravity": [0, -1, 0], "radius": 0.03 }
  ],
  "colliders": [
    { "bone": "chest", "offset": [0, 0.1, 0], "tail": [0, 0.5, 0], "radius": 0.18 }
  ],
  "weight": 1.0
}
```

From Lua (or `springBones = { ... }` in `engine.create`):

```lua
banner:setSpringBones({
  chains = { { root = "banner_root", stiffness = 1.2, drag = 0.35, gravity = vec3(0, -1, 0), radius = 0.03 } },
  colliders = { { bone = "chest", offset = vec3(0, 0.1, 0), tail = vec3(0, 0.5, 0), radius = 0.18 } },
  weight = 1.0
})
banner:resetSpringBones()   -- snap back to the animated pose on the next update (no swing)
banner:removeSpringBones()
```

C++: `SpringBones`, `SpringChain`, `SpringCollider` (`src/components/springBones.h`), `GameEntity::setSpringBones` /
`removeSpringBones` / `resetSpringBones`, `GameEntity::setSpringBones` / `removeSpringBones` / `resetSpringBones`, and
`EntityDesc::springBones`. Setting `SpringBones` adds an `Animator` automatically if the entity does not have one yet.

- **Fixed steps & reset**: simulated in fixed `1/60 s` substeps (up to 4 per pose, keeping leftover time so behavior does not
  depend on FPS). Chains snap back to the animated pose with zero velocity when the state is new, the component or model
  changes, `deltaTime > 0.25 s`, the entity jumps more than 2 m between poses (a teleport), or `resetSpringBones()` is called.
  While paused (`deltaTime == 0`), the last simulated rotations are held so the pose does not jump.
- **Colliders & ragdoll**: a collider with `tail == offset` is a sphere; otherwise a capsule from `offset` to `tail` in that
  bone's space (entity scale applies to the radius; bone scale does not). Bones owned by an active ragdoll override
  (`weight >= 0.999`) are left to the ragdoll. Missing bone names log one warning per entity and name and are ignored.
- **Editor**: add or edit chains and colliders in the **Spring Bones** inspector section, and enable **Settings > Debug views >
  Show spring bones** to draw simulated chains and colliders. Demo scene: [`spring_bones.json`](examples/assets/scenes/spring_bones.json).
- **Not included**: collision with the physics world (walls, floor) or other characters, wind, vertex cloth simulation, gizmo
  editing of chains, or simulation while the editor is frozen.

### Bone sockets, weapon hitboxes and hidden parts

**Sockets.** An entity can follow a bone of an animated model instead of the model's origin: a sword in a hand, a helmet on a
head, a lantern on a belt. It is placed after the animation poses the skeleton each frame (so it never lags a frame behind the
mesh), and its own children follow it. The position, rotation and scale you give are relative to the bone, in the bone's axes
(the model's own scale and rotation are inherited, as with any parent).

```lua
sword:attachTo(knight, "handslot.r", { offset = vec3(0, 0.05, 0), rotation = vec3(0, 90, 0) }) -- snaps to the hand
sword:attachTo(knight, "handslot.r", { keepWorld = true })   -- stays where it is, follows the bone from there
sword:attachTo(nil)                                          -- (or sword:detach()) lets go, keeping its place in the world
sword:attachedBone()                                         -- "handslot.r", or "" when it is not on a bone
knight:bones()                                               -- every bone name of the skeleton (the editor lists them too)
engine.create("Lantern", { model = "models/lantern.glb", socket = { target = knight, bone = "hips", offset = vec3(0.2, 0, 0) } })
```

`target` is the animated model, or an entity above it (the knight's capsule: the first skinned model below it is used, and that
model becomes the parent). A bone the skeleton does not have fails with a warning and attaches nothing (`false`); if the model
later changes to one without the bone (or loses its skeleton), the entity stays at the model's origin and warns once. Attaching
again, or `setParent`, replaces the link. The socket is a child like any other: it is destroyed with the model, saved in scenes
(`"bone"` in its `Parent`), prefabs and kept through Play and Stop. C++: `GameEntity::attachTo(target, bone, AttachOptions)`,
`detach()`, `attachedBone()`, `bones()`, `GameEntity::attachTo`, `EntityBuilder::withSocket(parent, bone)`, `EntityDesc::socket`.
In the editor, the Properties panel of a child of an animated model has a **Bone** combo ("(none)" is a plain child) and,
with a bone picked, **Bone offset / rotation / scale** in the bone's space; moving it with the gizmo works too.

**Hitboxes.** A `Hitbox` is a capsule along a weapon (`start` to `tip` in the entity's own space, scaled by its Transform,
`radius` thick). While a swing's damage window is open, `entity:sweep(true)` sweeps it from where the blade was at the last
call to where it is now, across the translation *and* the rotation of the swing, so a fast swing cannot pass through anyone
between two frames, and returns the targets struck for the first time in this swing; `sweep(false)` (or `resetHitbox()`) ends
the swing, so the next window can hit them again. The first call of a swing only checks the pose it starts in.

```lua
sword:setHitbox({ start = vec3(0, 0.4, 0), tip = vec3(0, 1.4, 0), radius = 0.3, layers = { "enemy" }, characters = true, ignore = other })
-- each frame:
for _, hit in ipairs(sword:sweep(model:inAnimationWindow("damage"))) do
  hit.entity:takeHit(self)      -- hit.point, hit.normal, hit.distance (along the sweep) too
end
```

Without `start`, `tip` or `radius` the capsule is fitted along the longest axis of the entity's `Model` (`fitHitbox()` does it
again). The weapon's own hierarchy up to the root (the wielder, its capsule, its shield) is never struck, `ignore` skips one more
entity and its children, `layers` limits it to collision layers and `characters = false` leaves out `CharacterController`s. A
ragdoll's pieces report the entity they belong to. Limits: a swing that turns 180 degrees or more between two frames has no
shortest arc to sweep along; the blade's base moves in a straight line over a frame, so a frame's wide turn about a point far
from the blade bends the covered volume slightly. `physics.sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options)` is
the same query on its own. C++: `GameEntity::setHitbox(HitboxOptions)`, `sweep(active)`, `resetHitbox()`, `fitHitbox()`,
`GameEntity::sweep`. The component is saved in scenes. In the editor the Properties panel has a **Hitbox** section (start,
tip, radius, Fit to model, characters, layers), and Settings > Debug views > **Show hitboxes** draws every capsule (the
selected one brighter) and, while a swing is sweeping, the volume it covered since the last frame in red.

In the knight example the blade is a `Hitbox` on the "Knight Sword" entity (and "Enemy N Sword"), a child of the model that
follows the bone `handslot.r`: the sword you see is still the one in the model's file (its parts are rigid nodes of the same
glb), and the hitbox lies along it, radius 0.3 so a swing hits what its path comes near, as the old overlap sphere did
(`scripts/knight.lua`, `scripts/enemy_knight.lua`: `sword:sweep(model:inAnimationWindow("damage"))`).

**Hidden parts.** `entity:setVisible(false, part)` hides one part of a model (and its shadow): `part` is a submesh number (from
0, as the editor lists them) or a name, like `setColor`. `entity:isVisible(part)` asks. It is how you swap a sword baked into a
character's file for a separate weapon entity on a socket: hide the built-in part and attach the other. Hidden parts are saved
in scenes (`"visible": false` in the model's `parts`) and have a **Visible** checkbox in the Material section of the Properties
panel. A model with hidden parts is not an occluder for the occlusion culling.

### Play and Stop

`bin/engine` and the launcher's **Open** open with the game stopped (`--edit`): the app's `setup` has run and the scene
is loaded, but no script started. A game run any other way, exported ones included, starts at once. While editing, the
game's own menus and HUD are hidden.

With the editor open (`F2`), the bar at the top (or `Ctrl` + `P`) freezes the game for editing: the app's `update`
stops and time stands still, while the camera and the editor keep working. **Play** then runs the game from the scene
as it is, and **Stop** puts every entity and component back as they were at Play (game components too, since the
snapshot copies the component storage itself), then returns to editing. Materials the game changes during play are
copies, so the originals come back as well. **Resume** unfreezes without anything to go back to.

Entities the game creates while it runs (`engine.create` and `engine.spawn` in a script, `Engine::create` and `spawn` in
C++; `entity.runtime` in Lua, `GameEntity::isRuntime` in C++) are not part of the scene: the editor's **Save Scene** leaves
them out, and **Stop** discards them, even those made before Play, and then the game starts over (Lua: `onStart` runs
again; C++: `App::onPlayStopped` makes them again, like `onSceneLoaded` does after a load). Scene entities are the ones a
scene file holds (a `loadScene` by the game too) and the ones the editor makes (add, duplicate, paste, drop). They are
dimmed in the Scene Explorer. `--save-scene` is a picture of what the game built, so it keeps them.

The same from code: `engine.editing()` has `play()`, `pause()`, `resume()`, `stop()`, `playMode()`, `isFrozen()`
(editing or paused) and `isTesting()` (a Play session, paused or not). **Pause** (`Ctrl` + `Shift` + `P`) freezes a Play
session and keeps the point Stop goes back to; with the game running live (`F2` in the middle of it, no Play) the bar
offers Pause, and says that changes are kept. Entity
handles taken before Play are valid again after Stop; state an app keeps in its own members can be reset in
`App::onPlayStopped`.

**The editor's layout.** The editor's panels are docked around a **Game** window, where the game is drawn.
`Tab` or `Shift` + `Space` maximizes it (hides the panels) and brings them back, and **Maximize on Play** hides them
for Play and brings them back on Stop. While the game runs a click in the Game window is the game's (`Alt` + click
selects); editing or paused, it selects. With the editor open, `mousePosition`, `screenRay` and `pickModel` are relative to the Game window.

### Scene files

**File > Save** (`Ctrl` + `S`) saves everything that changed: the scene, its loaded areas and the Game layer. Right-click a
scene in the Scene Explorer to **Rename** it (also Enter) or **Duplicate** it (a copy under another name, which opens); on
an area, **Rename** or **Delete** (also the Delete key), which takes it out of the scene and unloads it, its file staying.
A rename changes the file's name, and the scenes, worlds and `project.json` files that name it follow; scripts that have the
old name are listed, not changed.

### Undo and redo

With the editor open, `Ctrl` + `Z` undoes the last edit and `Ctrl` + `Shift` + `Z` (or `Ctrl` + `Y`) does it again; the
bar at the top has buttons for both. Every scene edit counts: gizmo and resize drags, anything in the Properties panel,
adding and removing components, creating, deleting and parenting entities, placing prefabs. One drag or one typed value
is one step, and a click that changes nothing (selecting, opening a menu) leaves none. The editor copies the whole scene
before each edit, the same way Play does, so the last 50 steps cost 50 copies of it: a big scene uses that much more
memory. Notes:

- Undo does not restart scripts: Lua state on `self` and `game` stays, and entity scripts follow their restored
  `Script` components. The free camera stays where it is, unless the camera being edited is selected.
- Undo works while editing and while the game runs, but not between Play and Stop. The history survives Play and Stop
  (Stop restores the scene as it was at Play, so the steps before it still apply), and loading a scene clears it.
- While the game runs, a step also contains whatever the game changed during the edit, and undoing takes that back too.
- Edits to the editor's own settings (the Settings panel) are not scene edits and are not undone.

The same from code: `engine.editing()` has `undo()`, `redo()`, `canUndo()` and `canRedo()` (each takes effect at the start of the
next frame), and `beginCheckpoint()` / `endCheckpoint()` to make code that edits the scene one step.

### Hierarchy and prefabs

An entity can follow another: a lamp on a post, a wheel on a car. Its `Transform` stays its place in the world (so
rendering, lights, audio and collisions treat it like any entity), kept at the parent's transform combined with a
local one each frame. Moving the child itself (game code, the editor's gizmo) updates the local transform instead.
Destroying a parent destroys its children, and scene files save the links.

```cpp
Entity car = engine.entities().create("Car").withModel("../assets/models/car.glb", {0, 0, 0}).build();
engine.entities().create("Light").withParent(car)          // positions given here are relative to the parent
    .withTransform({0, 1.2f, -2.0f}).withLight(Light::spot({0, -0.3f, -1}, glm::vec3(1), 8.0f)).build();

engine.entity(child).setParent(parent);        // keeps the child where it is; -1 detaches it
engine.editing().setLocalTransform(child, local); // place it relative to the parent
engine.entity(child).parent(); engine.entity(parent).children();
```

A prefab is an entity and its children saved to a file (the scene format, with the entity at the origin), placed in
the scene as often as needed:

```cpp
engine.editing().savePrefab(car, "../assets/prefabs/car.json");
GameEntity another = engine.spawn("../assets/prefabs/car.json", {5, 0, 0}, {0, 90, 0}); // position, rotation
```

In the editor, the Scene Explorer's Hierarchy shows the families: drag an entity onto another to attach it, or onto
the empty space to detach it; the Properties panel has a Parent field and **Save as prefab**, and **Add Entity** places
a prefab in front of the camera.

#### Linked instances

An instance is not a plain copy: `engine.spawn` (in Lua too) and the editor mark the root with a
`PrefabInstance` (the file) and every entity that came from the file with a `PrefabPart` (its place in the file's
list). When the prefab file changes, the instances change with it, in place (same entities, so selections and
references stay valid):

- In the editor, **Save as prefab** writes the file and links the entity to it; **Apply** (Properties, on any entity of
  an instance) writes an instance back to its file, and every other instance follows. A file edited on disk is noticed
  within half a second while the editor is open (`F2`); nothing is watched with it closed, and a game that spawns a
  prefab notices a changed file at that spawn (one `stat`, no per-frame work).
- What an instance changed from the file is kept through an update: any field of any component (a wheel's opacity,
  a renamed part, a script property), entities it removed, and entities added under it. They are not stored anywhere:
  they are the JSON diff (RFC 6902 patch) between the instance as it is and the file as it was when the instance last
  matched it. The root's own Transform and parent always belong to the instance (moving it is never an override).
- The Properties panel shows the link: the file, how many overrides there are (hover for the list), **Apply**,
  **Revert** (drops the overrides, the root keeps its place), **Unpack** (breaks the link) and **Select prefab file**
  (shows it in the Assets panel). Linked entities are blue in the Scene Explorer, the root marked `[P]`.
- Scene files keep every entity in full as before, plus the link on the root (`"PrefabInstance": {"path", "overrides"}`)
  and `"PrefabPart": {"index"}` on the others. Loading brings an instance up to date with its file when the file exists
  (applying the saved overrides to it); when the file is missing the entities stay as saved, so a scene never loses
  content. Scenes saved before links load as they are: plain entities.
- Not covered: files with several roots (they are placed unlinked). A prefab file written by hand with fields left out
  shows those fields as overrides until it is saved by the editor once. Undo of **Apply** and **Save as prefab**
  restores the prefab file they wrote together with the scene.

#### Nested prefabs

A prefab can contain instances of other prefabs and stay linked to them: `house.json` holds a `door.json` instance
with a different color. Build it in the editor (put a prefab instance under the entity, then **Save as prefab** or
**Apply** on the outer one) or with `savePrefab`: an instance below the saved root is written as a reference, not as a
copy of its entities:

```json
{ "components": {
    "Transform": { "position": [2, 0, 0], ... },
    "Parent": { "parent": 0, "local": { ... } },
    "PrefabInstance": { "path": "../assets/prefabs/door.json",
                        "overrides": [{ "op": "replace", "path": "/0/components/Model/color", "value": [0.8, 0.2, 0.1] }] } } }
```

`engine.spawn` and the editor load such entries recursively, so editing `door.json` changes the door in every
house instance and every scene, in place, as long as nothing changes that same property. The nested root is a
`PrefabInstance` of its own (and a `PrefabPart` of the outer instance, `"outer"` in scene files), so it shows in the
Scene Explorer as `[P door]` and can be selected, reverted or applied on its own.

- **Override layers.** The overrides are JSON patches over keys that name each entity of the instance: `"3"` is the
  fourth entity of the file itself, `"3.1"` the second entity of the prefab nested at entry 3 (`"3.1.0"` one level
  deeper). A value is taken from the innermost layer that sets it: the door file, then what `house.json` overrides in
  its door (the `overrides` above), then what a scene's house instance overrides in it (stored in that instance's
  overrides, with the nested key). `door.json` < `house.json`'s override < the scene's.
- **Apply** writes the file of the instance it is used on, nothing else. On the outer root (house) it writes
  `house.json`: its own entities in full, nested instances as references, and whatever differs in a nested instance
  from its own file (whether the scene or the house prefab made the change) becomes `house.json`'s override of it.
  On a nested root (door) it writes `door.json` (button **Apply to door.json**; the outer root's button reads
  **Apply to house.json**); `house.json` is untouched, so a house override of the same property still wins until it
  is reverted. Selecting a part inside the door and pressing Apply acts on the nearest instance, the door. Each Apply
  is one undo step that restores the file it wrote (and only that one).
- **Revert** drops the overrides below the instance it is used on: on the outer root, everything down to the files
  (door file plus the house's overrides of it); on a nested root, back to what the outer prefab makes of it.
  **Unpack** breaks one level: on the outer root its own entities become plain and the nested instances stay linked to
  their files, on their own; on a nested root its entities become plain, stay in place, and the outer instance counts
  them as removed.
- **Hot reload.** An edit of an inner file (found by the editor's poll, or at a spawn) updates the instances of every
  prefab that contains it, keeping their overrides at every level.
- **Cycles** (a prefab that contains itself, directly or through another) are refused: `savePrefab`/Apply return false
  and log which file would nest itself, `engine.spawn` returns nothing for a file on disk that does, and no recursion
  happens. A nested file that is missing or unreadable leaves its entities as they are (they are not deleted, and
  appear in the file's instances once it returns). Scenes keep every entity of a nested instance in full as before, so
  a missing inner or outer file never loses content.
- **Limits.** Entities added inside a nested instance (under the door in a house instance) are not kept when the
  house is written (a warning is logged); add them to the inner prefab, or to a part of the house. A nested
  instance's name, components and children come from its file: the house file holds only its place and its overrides.

### Assets and selection in the editor

**Assets** (a strip along the bottom of the view; starts as its title bar, open it from the arrow; `Tab` hides it with
the other panels) lists the project's `assets/` folder: folders with breadcrumbs, filtered by kind (models, prefabs
in `prefabs/*.json`, scenes in `scenes/*.json`, sounds, scripts, textures, UI) and a search box over every folder.
It is listed again with **Refresh**, when the window gets focus back, and every few seconds while open (spaced out
by how long a listing takes); nothing is read while it is closed or the editor is hidden.

| Do this | To get |
|---|---|
| Drag a model or a prefab into the view | It is placed at the surface under the cursor (its lowest point on it), selected, as one undo step |
| Drag a script or a sound onto an entity (in the view, or its row in the Scene Explorer) | It gets that `Script` (replacing one, keeping its property values) or `AudioSource` |
| Drag a scene into the view, or double-click it | It loads; with unsaved edits it asks first (Save and load, Load without saving, Cancel) |
| Double-click a model or a prefab | It is placed in front of the camera |
| Double-click a script | It opens in the system's editor for `.lua` files |
| Drop files or folders from the Finder or Explorer onto the window | They are copied into the folder open in Assets (a `.gltf` or `.obj` into a folder of its own with its buffers, `.mtl` and textures; an `.fbx` as a `.glb` made from it: see FBX files below); the same file is not copied twice, another with the same name becomes "<name> 2", and a model or prefab dropped on the Game view is also placed there |
| Right-click | Reveal in file manager, Copy relative path (`prefabs/coin.json`, as games write it), and **Select instances** for a prefab |

**Multi-select.** `Ctrl` (`Cmd` on macOS) + click toggles an entity in the Scene Explorer or the view, `Shift` + click
selects a range in a list, and dragging a box over empty space in the view selects the models whose center is inside
(`Ctrl` keeps the earlier selection). The last one clicked is the primary: the Properties panel shows it, and position,
rotation and scale edits there are made on all of them as changes. The gizmo (move, rotate, scale) acts on the primary
and the rest follow as one body around it; only roots move, so a parent and its selected child move once (Resize and
Solid act on one entity). Duplicate, copy, paste and delete (`Ctrl` + `D`, `C`, `V`, `Delete`) work on the whole selection
as one undo step, and every selected entity gets its outline (the primary's brighter).

**Unsaved work.** Closing the window with a scene, material, ragdoll, Animator or shader graph not saved asks first
("Quit without saving?").

#### FBX files

The engine reads glTF and OBJ. An `.fbx` dropped on the editor's window is turned into a `.glb` in the folder open in Assets,
once; the `.fbx` stays where it was (keep it: the way back does not exist). One inside a dropped folder becomes a `.glb` there.

- **Comes over**: meshes, normals and texture coordinates, skeletons and skins (the four strongest bones of each vertex),
  every animation, and materials with their textures, which go inside the `.glb`. Textures that are not in the file are
  looked for beside it, in `textures/` and in `<name>.fbm/`; a missing one is a warning in the log.
- **Units and axes** are made the engine's (metres, y up). A skeleton rests as its skin was modelled, not in the pose the file
  was saved in, and a scale left on it (Blender's 100) is taken out, so what a bone holds keeps its size.
- **Is left out**: blend shapes, lights, cameras, constraints and IK controls (their result is in the animation). Materials
  of before PBR are an approximation: check their roughness.
- An animation alone (Mixamo's "without skin") is a `.glb` with no mesh: give it to a character by dropping it on the
  Animator section (see Clips shared between models).

### Collisions

Entities with a `Collision` box (`withCollision(size)`, centered on their Transform position) can be asked what they touch. Positions are read when you ask, so move things first and then query; each pair comes once, already split by component type:

```cpp
engine.forEachCollision<Bullet, Enemy>([&](Entity shot, Bullet& bullet, Entity enemy, Enemy& data) {
    data.health -= bullet.damage;
    toDestroy.push_back(shot);  // destroy after the loop, or right away: later pairs with it are skipped
});

if (engine.entity(player).isTouching(door))
    openDoor();
```

Two static boxes (`Collision::isStatic`) are never reported, nor are boxes on layers that do not collide (see [Collision layers](#collision-layers)); `engine.physics().raycastBoxes` takes a layer mask too. Pairs are found by sorting the boxes along one axis, not by testing every pair.

`withModelCollision(fit)` sizes the box to the model's bounds as rotated and scaled, instead of a size you guess; `fit` below 1 makes a forgiving hitbox (Space Aliens' ship uses 0.6, in [`ship.lua`](examples/assets/games/aliens/scripts/ship.lua)). The box does not rotate with the entity: after turning it a lot, call `entity.fitCollision(fit)` again.

Rays find the nearest box along a line, optionally only entities with a given component. With the distance a fast object moves in a frame, they are a swept test that thin targets cannot slip through:

Models can be picked without a `Collision` box, against their triangles (the editor's click-to-select uses it). Hits carry the surface normal:

```cpp
if (engine.input().wasMouseButtonPressed(MouseButton::Left))
    if (auto hit = engine.pickModel(engine.input().mousePosition()))
        select(hit->entity);
// Or with any ray: engine.screenRay(point) gives the camera's ray through a window point,
// engine.physics().raycastModels(origin, direction) the nearest model triangle along it (hit->point, hit->normal)
```

```cpp
if (auto hit = engine.physics().raycastBoxes<Enemy>(muzzle, forward, 100.0f))
    aimAt(hit->point);  // also hit->entity and hit->distance

// A fast bullet: test the path it flies this frame, then move it
if (auto hit = engine.physics().raycastBoxes<Enemy>(bullet.position, bullet.velocity, glm::length(bullet.velocity) * dt))
    explode(hit->entity);
```

### Material & Resource Management

The Engine provides convenient helpers for applying colors, emission, and textures:

```cpp
// Apply solid color to an entity
engine.entity(entity).setColor(glm::vec3(1.0f, 0.2f, 0.1f));  // Red

// Set emission on an entity
engine.entity(entity).setEmission(glm::vec3(1.0f, 0.2f, 0.1f), 2.0f);

// Apply texture to an entity
engine.entity(entity).setTexture(TextureSlot::Diffuse, "path/to/texture.png");

// Apply texture to specific submesh
engine.entity(entity).setTexture(TextureSlot::Diffuse, "path/to/texture.png", 0);

// Tangent-space normal map (OpenGL convention: green points up the image)
engine.entity(entity).setTexture(TextureSlot::Normal, "path/to/normal.png");

// glTF-style maps: metallic-roughness (G = roughness, B = metallic) and occlusion (R); an ORM map can be both
engine.entity(entity).setTexture(TextureSlot::MetallicRoughness, "path/to/orm.png");
engine.entity(entity).setTexture(TextureSlot::Occlusion, "path/to/orm.png");

// Metallic and roughness, 0 to 1 (they multiply the metallic-roughness map); the defaults are 0 and 0.5
engine.entity(entity).setMetallic(1.0f);
engine.entity(entity).setRoughness(0.3f);

// Address a part by name: an OBJ object/group or a glTF node, as named in the file
engine.entity(car).setColor(glm::vec3(0.9f, 0.1f, 0.1f), "wheel_2");
```

Entities created from the same file share their materials; changing one gives that entity (or part) its own copy, and materials nobody uses anymore are freed. Parts that share a material are drawn together, so a model costs about one draw call per material.

Large models can be read on a worker thread ahead of time, so creating the entity later does not stall the frame:

```cpp
void setup(Engine& engine) override {
    engine.preloadModel("../assets/models/castle/castle.glb");
}

// later, when it is needed: only the GPU upload is left
engine.entities().create("Castle").withModel("../assets/models/castle/castle.glb", pos, rot, scale).build();
```

Parsing a large model is slow, so the first load writes the result to `bin/cache/meshes`; later loads read it back (the 96 MB, 1-million-triangle room in `assets/models` goes from 485 ms of geometry to 6 ms in Release; the cathedral GLB from 819 ms to 85 ms in Debug, its embedded texture coming from the texture cache). An entry is rebuilt when its file or a `.mtl`/`.bin` in the same folder changes, and deleting the folder is always safe. The file parsers are compiled with optimizations in Debug builds too.

Textures go through the same idea. The first time one is loaded, a worker thread builds its mipmaps and, when the GPU supports S3TC, compresses it to BC1 (RGB) or BC3 (RGBA): 6 or 4 times less memory, and no PNG/JPEG decode afterwards, since the result is cached in `bin/cache/textures` (with both caches, the room and its 8192×8192 JPEG load in 65 ms in a Debug build, down from 3.5 s). Normal maps compress to BC5, which keeps their X and Y precisely (the shader rebuilds Z); a grayscale "normal map" is a height map, which some `.mtl` files give as `bump`, and is skipped with a warning. On the main thread, textures are then uploaded a few megabytes per frame (`EngineConfig::TEXTURE_UPLOAD_BUDGET`), smallest mip level first, so a large one appears blurry at once and sharpens over the next frames instead of stalling one; switching to the room scene went from a 540 ms frame to none above normal rendering. `EngineConfig::COMPRESS_TEXTURES` turns compression off.

Lit geometry renders into a 16-bit floating-point target, so light can go past white. A tone mapping pass leaves colors below about 0.76 untouched and rolls brighter ones off smoothly, keeping their hue instead of clipping them; particles then draw on top in display space, where their colors and additive blending were tuned. Bloom (`F10`) spreads light brighter than `EngineConfig::BLOOM_THRESHOLD` (emission, strong highlights) through a mip chain and adds it at the end. [`examples/assets/scenes/normal_maps.json`](examples/assets/scenes/normal_maps.json) shows normal maps lit from the side by a point light with shadows.

For direct ResourceSystem access and full API reference, explore [`src/systems/render/resourceSystem.h`](src/systems/render/resourceSystem.h).

### Custom surface shaders

A material can run a small GLSL file of your own, in the style of Godot's spatial shaders. You write only the part that changes the surface; the engine puts it into its standard lit shader, so lights, shadows, fog, instancing, skinning and alpha masks keep working. A part (submesh) uses one file, and its own values for the file's parameters:

```cpp
entity.setShader("shaders/examples/water.glsl");              // every part; a part number (from 0) or name picks one
entity.setShaderParam("waveHeight", 0.3f);                    // float, vec2, vec3, vec4, or a texture path
entity.setShader("");                                         // back to the standard shader
```

```lua
e:setShader("shaders/examples/dissolve.glsl")                 -- e:setShader(path, part) for one part: a submesh number or a name
e:setShaderParam("dissolve", 0.5)                             -- a number, vec3, a table of 2 to 4 numbers, or a texture path
e:setShaderParam("edgeColor", vec3(1, 0.4, 0.1))
print(e:shader(), e:shaderParam("dissolve"))
e:setShader(nil)                                              -- standard shader again
```

The file is GLSL 330 with a few additions, all optional (but it needs at least one of the two functions). [`examples/assets/shaders/examples/`](examples/assets/shaders/examples/) has four: `water.glsl` (waves, refraction and a see-through tint), `glass.glsl` (clear refractive pane), `hologram.glsl` (emission, alpha and scan lines) and `dissolve.glsl` (a noise threshold with a burning edge). [`examples/assets/scenes/custom_shaders.json`](examples/assets/scenes/custom_shaders.json) shows them.

```glsl
#pragma blend                          // draw with alpha blending (the transparent pass)
#pragma noshadow                       // the part casts no shadow (see below)
#pragma noscreenreflections            // transparent parts skip screen-space reflections

uniform vec3 tintColor = vec3(1.0);    // parameters: float, vec2, vec3, vec4 and sampler2D, one per line, with a default
uniform float speed = 1.0;
uniform sampler2D noiseTexture;        // a texture path; white until one is set

void vertex(inout VertexData v) {      // moves the vertex, after skinning and the model matrix
    v.position.y += sin(v.position.x + time * speed) * 0.1;
}

void surface(inout Surface s) {        // after base color and textures, before lighting
    s.albedo *= tintColor;
    s.emission = tintColor * 0.2;
    s.alpha = 0.8;                     // `discard;` works too (a dissolve); cutBelow(v, t) is a discard with smooth edges under MSAA
}
```

| `Surface` field | Meaning |
|---|---|
| `albedo` (vec3), `alpha` | the base color after the texture and tint, and its opacity (alpha only shows with `#pragma blend`, or as `discard` and alpha-masked materials) |
| `emission` (vec3) | starts at zero and is added to the material's own emission; HDR values glow (and bloom) |
| `metallic`, `roughness`, `occlusion` | the PBR values after the material's factors and textures (`metallic` 0 dielectric to 1 metal, `roughness` 0 mirror to 1 matte, `occlusion` 1 unoccluded; it darkens the ambient light only) |
| `refraction` | 0 to 1 refraction strength for transparent (`#pragma blend`) surfaces (0: standard alpha blending; > 0 bends the opaque background by the surface normal and depth behind it while keeping reflections at full strength) |
| `normal` | world space, after the normal map; changing it changes the lighting |
| `uv`, `worldPos`, `viewDir` | read-only in practice: texture coordinates, world position, the direction to the camera |

`VertexData` has `position` and `normal` (both world space; change them), `uv`, and `localPosition` (in the model's own space, read only). `time` is the game clock in seconds (frozen with the game; in the editor with the game stopped it runs on its own, so a surface still moves); do not declare it. Colors are the authored ones, like the material's own (the engine converts them for lighting), and a vec3 or vec4 uniform whose name contains "color" gets a color picker in the editor. Other names the engine uses in its shader (`opacity`, `view`, `projection`, `model`, `material`, `lightData`, `clusterGrid`, ...) cannot be used for your own uniforms or functions.

Paths are relative to `assets/` like any asset path. Files shipped with the engine (the examples) resolve from any game.

- **Errors never crash the game.** A file that does not compile (or has neither function) is logged with its name and the part draws with the standard shader; the compiler's "1:N" line numbers are lines of your file. The part keeps the file name and its values, so fixing the file brings the effect back.
- **Reloading.** With the editor open, a file edited on disk is compiled again within half a second and the parts follow; if the edit has an error, the last working version keeps running.
- **Caching.** One program is compiled per file and variant (normal, and alpha mask when a cut-out part uses it); every part using the file shares it, with its own parameter values, and parts are grouped by program for drawing.
- **Editor.** Each part's Material section has a Shader list (Standard and every `.glsl` of the project; a `.glsl` dropped from the asset browser works too) and a widget per parameter read from the `uniform` lines (a drag field per float or vector, a color picker for names with "color", a path field and drop target for textures). On a part using a material file the shader and its values belong to the file (see "Material files"). Changes are one undo step each. Scenes and prefabs save the shader and its values with the part, and a linked prefab instance's change of them counts as an override.
- **Shadows.** Parts with a custom shader are drawn into the shadow maps (the sun's cascades and the point lights' cube maps) through a variant of the depth shaders with your file injected: `vertex()` moves the vertices as in the lit pass, so waves show in the shadow, and `surface()` runs only for its alpha, so a `discard` leaves a hole in it (a dissolve casts a dissolving shadow). A low `alpha` cuts the shadow below 0.5 too, except in files with `#pragma blend`, whose see-through surfaces keep their shadow. In the shadow pass the surface starts with a white albedo and an alpha of 1 (the material's textures are not read), `viewDir` points at the camera and `time` and your parameters are the same. `#pragma noshadow` takes the part out of the shadow maps, which suits water (the example has it); the other parts of a model still cast theirs, and parts without a custom shader cast exactly as before. A file that only the lit shader can compile (it uses something from it, such as `numLights`) keeps working, and its parts cast the shadow of their original geometry, with a warning in the log. A point light's cube map is drawn again every frame while such a part is in its range (the shader's clock moves).
- **Limits.** Frustum culling uses the original mesh bounds, so a large `vertex()` offset can make a model vanish at the screen's edge. Parts with `#pragma blend` are sorted per entity like other transparent draws, not per triangle. Texture parameters use texture units 10 to 13 (4 per material; unit 14 holds SSR, unit 15 holds the ambient occlusion, and unit 16 the skinning joints in the vertex stage); `int` and `bool` uniforms are not parameters (they keep the shader's own value).

### Material files

A material file (`assets/materials/*.mat.json`) holds a shader with its values, the color, the five textures and the PBR values, and is shared by every model part that uses it, like a material asset in other engines:

```json
{
  "format": "keep-material", "version": 1,
  "shader": "shaders/examples/water.glsl", "shaderParams": {"waveHeight": 0.4},
  "color": [1, 1, 1, 1],
  "textures": {"diffuse": "textures/brick_albedo.png", "normal": "textures/brick_normal.png",
               "metallicRoughness": "textures/brick_mr.png", "occlusion": "textures/brick_ao.png"},
  "metallic": 0, "roughness": 0.8, "emission": {"color": [0, 0, 0], "strength": 0},
  "alpha": "opaque", "doubleSided": false
}
```

`textures` also takes `height`, with `heightScale` (see Height maps). Every key is optional. `color` tints the diffuse texture, or is the color itself without one; `alpha` is `opaque`, `mask` (with `alphaCutoff`) or `blend`; `unlit`, `screenReflections` and `refraction` are as on a part. A value of the wrong type is a warning and keeps its default.

- **Sharing.** `entity:setMaterial("materials/brick.mat.json", part)` (C++ `GameEntity::setMaterial`; no part: every part) gives the part the file's material, and `""` gives back the model file's own. Changing that part afterwards from a script (`setColor`, `setShader`...) gives the entity a copy of its own, which still remembers the file (`entity:material(part)`).
- **Scenes.** A part stores `"material"` and only what that entity changed on top of the file, so editing the file changes every scene using it.
- **Editor.** Right-click a folder or empty space in the asset browser and choose **Create > Material** to make a new `.mat.json` with default values. Drop a material file onto a model in the Game view to give it to the part under the cursor (hold Shift for every part), or drop it on a part's Material field in the inspector. On a part not using a file, **Save as material file...** writes its values to `assets/materials/` and switches the part to it. On a shared part, the values below it edit the file's material: every part using the file follows at once, the part shows `*` until **Save** writes the file, **Revert** reads it again, and Ctrl+Z undoes either. **Make unique** gives the entity its own copy (saved in the scene); **Use the file again** drops it.
- **Thumbnails.** The inspector and the asset browser show each material as a lit sphere (studio light, not the scene's), custom shaders included.
- **Extract.** Right-click a model in the asset browser and choose **Extract materials and textures** to write its embedded glTF textures to `<model>_textures/`, its materials to `<model>_materials/*.mat.json`, and a `<model>.<ext>.import.json` link file next to the model (external textures stay where they are). Every loaded and future instance of the model switches to those shared material files; parts with per-entity overrides keep their own copy. Re-running Extract never overwrites existing texture or material files and keeps existing link entries, writing only what is missing. On load, link entries match by index and name, falling back to name alone if the model was re-exported with reordered materials.
- **Texture sets by name.** In the inspector's Textures section, **Fill from folder** fills every slot from matching files in the existing texture's folder (or a folder you pick; one undo step). In the asset browser, right-clicking a texture and choosing **Create material from texture set** writes `<set>.mat.json` in that folder. File names are matched by their last keyword (ignoring resolution tokens like `2k`/`4k` and format tokens): `albedo`/`basecolor`/`diffuse`/`diff`/`color`/`col` (diffuse), `normal`/`normalgl`/`nrm`/`nor`/`norm` (OpenGL normal), `normaldx`/`nor_dx` (DirectX normal, auto-flipped to `<stem>_gl.png`), `roughness`/`rough`/`rgh` and `gloss`/`glossiness` (inverted), `metallic`/`metalness`/`metal`/`met`, `ao`/`occlusion`/`ambientocclusion`, `orm`/`arm`/`occlusionroughnessmetallic` (used for both metallic-roughness and occlusion with factors 1), and `emissive`/`emission`/`emit`/`glow`. Separate roughness and/or metallic maps are packed into `<set>_mr.png` (R=255, G=roughness, B=metallic, reused when newer, bilinearly resampled to the larger size). The Normal row also has a **Flip green** button (`<stem>_flipped.png`) for normal maps whose names did not indicate DirectX vs OpenGL.

### Height maps (parallax)

A height map in the material's `height` slot makes the standard shader trace the surface's relief (parallax occlusion
mapping, 8 to 32 steps by the viewing angle): white is the surface, black is `heightScale` below it, in texture
coordinates (default 0.02, at most 0.2). Bricks, cobblestones and carved panels get depth without more triangles.

```lua
e:setTexture("height", "textures/bricks_height.png")
e:setHeightScale(0.04)
```

In a material file, `"height"` goes in `textures` and `"heightScale"` next to them; the inspector has the slot and the
scale, and texture sets match `height`, `displacement`, `disp` and `bump`. A material without a height map costs nothing.
Limits: custom shaders, alpha masks, decals, terrain, impostors and far models stay flat, and shadows and silhouettes
are those of the flat surface. [`examples/assets/scenes/parallax.json`](examples/assets/scenes/parallax.json) compares two
walls with and without it.

### Shader graph

A `.shadergraph.json` is a surface shader made of nodes, compiled to the same text as a `.glsl` custom shader, so a part
or a material file uses it the same way (`setShader("shaders/glow.shadergraph.json")`). The outputs are Base Color,
Alpha, Emission, Metallic, Roughness, Occlusion, Normal, Refraction, Alpha Clip and Vertex Offset; an output with nothing
connected keeps the material's value. About 45 nodes: inputs (UV, time, world position, view direction...), math, vectors,
UV operations, Fresnel and noise. Parameter and Texture nodes become the shader's parameters (at most 4 textures), edited
per part or material like any other.

In the asset browser, **Create > Shader Graph** makes one and a double-click opens it in the Shader Graph window; a part's
inspector has **Edit graph**. Edits show in the scene as you make them, and Save, Revert, Ctrl+Z and **Export GLSL**
(the generated text as a `.glsl` file) are in the window. A graph with an error still saves, and the parts draw with
the standard shader until it compiles. Renaming a Parameter drops the values materials saved for it.
[`examples/assets/shaders/examples/glow_wave.shadergraph.json`](examples/assets/shaders/examples/glow_wave.shadergraph.json)
is an example.

### Shader variants and the shader cache

The lit shader has variants (alpha mask, terrain, impostors, decals, volumetric fog, with and without baked light...). The base one and the alpha mask compile when the
engine opens, and the others when a scene or the Game layer loads, for what it uses (`prepareSceneShaders`, also for
additive scenes and streamed areas), or else on first use; a variant that fails to compile falls back to the base. The
log says how many programs and how long (`[Shaders] n programs, ms`).

Where the driver can save compiled programs (`GL_NUM_PROGRAM_BINARY_FORMATS` > 0: Windows and Linux; not macOS), they
are kept in `bin/cache/shaders`, keyed by the shader's text and the driver, so the next start skips compiling. Entries
not used for 30 days are removed, and the cache stays under 64 MB. `--no-shader-cache` and `--deterministic` runs do not
use it.

### Skybox

A `Skybox` component draws an equirectangular panorama (360 by 180 degrees, twice as wide as tall, the usual format of HDRI sites) behind everything. The first one in the scene is drawn, from any entity:

```cpp
engine.entities().create("Sky").withSkybox("../assets/textures/skybox/space.png", 1.0f /* intensity */, 0.0f /* rotation, degrees */).build();
```

```json
{ "name": "Sky", "components": { "Skybox": { "path": "../assets/textures/skybox/space.png", "intensity": 1.0 } } }
```

Its `color` (black by default) is what the image is cleared to, the sky color: with no `path` a plain sky, and with one the panorama draws over it. `engine.graphics().setSkyColor({0.5f, 0.7f, 1.0f})` (`engine.setSkyColor(vec3(0.5, 0.7, 1))` in Lua) sets it on the first Skybox, adding an entity named "Sky" with one when the scene has none; the Properties panel edits it, and scene files keep it: `{ "name": "Sky", "components": { "Skybox": { "color": [0.53, 0.72, 0.95] } } }`.

The same component holds the scene's fog and ambient light (a scene without them loads as before):

```cpp
Fog fog;
fog.enabled = true;                  // blends lit things toward the fog color with distance from the camera
fog.mode = FogMode::Linear;          // clear up to `start`, solid from `finish`; or Exponential, with `density`
fog.start = 20.0f; fog.finish = 90.0f;
engine.graphics().setFog(fog);                  // fog.matchSky (the default) uses the sky color, so far things fade into the sky
engine.graphics().setAmbient({0.5f, 0.6f, 0.8f}, 0.3f); // light added to everything lit (lights have no ambient of their own)
```

```lua
engine.setFog({ start = 20, finish = 90 })          -- only the fields given change; color = vec3(...) picks a color
engine.setFog({ mode = "exponential", density = 0.02 })
engine.setFog(false)
engine.setAmbient(vec3(0.5, 0.6, 0.8), 0.3)
```

```json
{ "name": "Sky", "components": { "Skybox": { "color": [0.53, 0.72, 0.95], "fog": { "enabled": true, "start": 20, "finish": 90 }, "ambientColor": [0.5, 0.6, 0.8], "ambientIntensity": 0.3 } } }
```

The fog is in the lit shader behind one uniform branch (nothing to pay while it is off), the sky itself is not fogged,
and particles fade out with distance instead of mixing toward the fog color, as they are drawn after tone mapping.
Ambient is a scene-wide term (lights have none of their own; older scene files are converted when loaded); 0, the default, adds nothing. The Skybox panel in the
editor edits all of it.

The sky also lights the scene (image-based lighting): objects get diffuse light and reflections from the panorama, so
a metal sphere shows the sky it stands under. From the image the engine makes, once and again only when the image
changes, a 32-per-face diffuse irradiance cube (kept in layer 0 of the probes' cube map array), a GGX pre-filtered specular cube
map (128, 5 roughness levels) and a BRDF table, all with render passes (no compute shaders); `rotation` and `intensity` turn and scale the lighting without
making them again. A `.hdr` panorama keeps its range (a very bright sun lights and reflects as bright as it is). A sky
with only a `color` lights evenly with that color, and the default black sky adds nothing. `environmentIntensity`
(1 by default, `engine.setEnvironmentIntensity(x)`) scales it; 0 turns it off.

#### Cubemaps

Also known as reflection probes (the component's name until December 2026: scenes saved with it still load). Indoors
the sky should not light things: add a **Cubemap** component (Add Entity or Add Component in the
editor) to an entity in the room. It is a static capture of what is around its position, lit as the game lights it
(the sun's and the lights' shadows, the sky, transparent surfaces; no ambient occlusion, particles or other probes:
first bounce only), turned into pre-filtered reflections and spherical-harmonics diffuse light the same way as the sky.
Things whose bounds overlap its box (`size`, centered on the entity, aligned to the world axes; make it reach a little
past the walls) are lit by it instead of the sky, fading in over `blendDistance` from the box's faces; up to 4 probes
light one thing (smallest box first) and the sky fills what their weights leave. `boxProjection` corrects reflections
for the box so walls appear where they are; `intensity` scales the probe (the Skybox's `environmentIntensity` scales the
sky's light, which a capture already contains). `resolution` (64, 128 or 256) is the capture's face size; the stored
reflections are always 128 across, in one cube map array for all probes (one texture unit).

Probes are static: captured when their scene loads (or read from the file below), again only on request. The editor's
Lighting > Bake Cubemaps (or Bake in the probe's section) writes `assets/probes/<scene file name>/<entity
name>.probe` (about 0.8 MB each) and sets `bakedPath`; save the scene to keep it. The file carries a hash of the
probe's position, size and resolution, and the inspector says "Stale" when it no longer matches. A missing, unreadable
or other-version file is logged and the probe captured at load instead. From code: `engine.bakeCubemaps()`,
`entity:bakeCubemap()`, `entity:refreshCubemap()` (memory only, for when the room changed),
`entity:isCubemapStale()`; C++ has the same names, on `Engine` and `GameEntity`. Probes belong to their scene: unloading it removes
them. Not baked while the editor is testing (Play).

#### Baked lighting: lightmaps and light probes

The engine works out light in two places: as the game runs, and once, in the editor (a **bake**). A bake brings the
light that bounces off the walls, so a room lit by one torch is not black where the torch does not reach, and can take
whole lights off the frame. Each light says how much of it is baked (Light section, or `light.mode` in Lua):

| Mode | Direct light and shadows | Bounced light | For |
|---|---|---|---|
| **Realtime** (default) | real time | none | what moves, or goes on and off: a lantern in hand, an explosion |
| **Mixed** | real time | baked | the sun, the torches: they may flicker or go out |
| **Baked** | baked | baked | the many small lights that never change: they cost nothing in the frame |

What moves casts no shadow from a baked light, and baked lights give no highlights. Until a bake, a light of any mode
looks like a real-time one.

1. Only what never moves blocks and bounces the light, and the engine finds it by itself: every model with no script,
   animation, moving body... on it or on what it hangs from. Where it guesses wrong, as with a door that a lever's script
   opens, set **Static** in the Model section to No (or Yes).
2. Set the lights to **Mixed** or **Baked**: one by one, several selected at once, or all (Lighting > Set All Lights to).
3. Add a **Lightmap** (Add Entity > Effects), one per scene: the static models get a texture of the light on them. It sets
   the texels per unit, the light paths per texel (more is smoother and slower) and the bounces; a model's "Lightmap
   scale" gives it more or fewer texels, and 0 leaves it out. Without a Lightmap, baked lights shine in real time.
4. Add a **Light Probe Volume** around each room (Add Entity > Effects; "Cubemap + Light Probes" makes one entity with
   both, the cubemap for the reflections): a grid of points, `spacing` apart, that remember the light reaching them, for
   what moves and for the models with no lightmap. It takes the place of the sky's and the cubemaps' diffuse light inside
   its box, fading in over `blendDistance` from its faces; where volumes overlap the smallest wins. The 8 nearest the
   camera are used.
5. Lighting > **Bake Lighting** (Bake All also bakes the cubemaps afterwards), then save the scene. The files go to
   `assets/lighting/<scene file name>/<entity name>.lightmap` and `.lightprobes`.

A bake also remembers where the mixed lights' shadows fall on the lightmapped models, and uses it past the distance of the
real-time shadows or when a light gets none (up to 4 mixed lights over the same spot).

A light can **flicker** (Light section, or `light.flicker` in Lua): `torch` trembles like a flame, `pulse` goes up and
down, `faulty` has fits of going off and on, and `script` leaves it to the game, through `light.dimmer` (0 is off, 1 as it
is). Choose it before the bake: the bake keeps the light of those that flicker apart, so that what they bounce on the
walls, and all of a Baked light's, follows them. To put out a torch, with its bounce:

```lua
self.light.dimmer = 0 -- not intensity, which the baked light does not follow
```

Up to 32 lights flicker in a bake. On a lightmap any 4 can overlap over the same spot, and a light probe volume has the 4
that light it most; of the others what is baked stays steady. Each adds to the size of the files, and a light that is
moved or destroyed takes its flickering part with it.

It is never redone by itself: the Lightmap's and the volume's sections say "Stale" when a static model, a light, the sky
or their own settings changed, and Clear Lighting goes back to all real time. A model that moved loses its lightmap
until the next bake. Textures count by their average color, and cut-out (alpha) textures block light as if solid. From
code: `engine.bakeLighting()`, `engine.clearLighting()`, `engine.isLightingStale(entity)`; not while the editor is
testing.

The image goes through the same texture cache and streaming as model textures. Its center column is straight ahead (-Z); `intensity` above 1 lets bright stars reach the bloom. [`tools/generateSpaceSkybox.c`](tools/generateSpaceSkybox.c) generated the space panorama used by Space Aliens.

### Input actions and gamepads

Games can ask for named actions and axes instead of keys, each fed by any of its bindings: keys, mouse buttons,
gamepad buttons and sticks. Gamepads are picked up when they are plugged in (with several, they add up), sticks get a
dead zone, and the keyboard and a gamepad work side by side:

```cpp
auto &input = engine.input();
input.bindAxis("moveX", {InputBinding::keys(SDL_SCANCODE_A, SDL_SCANCODE_D),          // -1 / +1
                         InputBinding::gamepad(SDL_GAMEPAD_AXIS_LEFTX)});
input.bindAction("jump", {InputBinding::keyboard(SDL_SCANCODE_SPACE),
                          InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)});          // A / Cross

float x = input.axis("moveX");             // -1 to 1, the strongest binding
if (input.wasActionPressed("jump")) { }   // also isActionDown, wasActionReleased
```

Bindings can also come from a file, so they change without a build (`input.loadBindings("../assets/input.json")`):

```json
{ "actions": { "jump": ["Space", "gamepad:south"], "fire": ["mouse:left", "gamepad:righttrigger"] },
  "axes":    { "moveX": ["A/D", "Left/Right", "gamepad:leftx"], "moveY": ["S/W", "gamepad:-lefty"] } }
```

The gamepad itself is readable too: `isGamepadButtonDown`, `wasGamepadButtonPressed`, `gamepadAxis`,
`gamepadCount`.

Also from game code:

```cpp
input.rumble(0.8f, 0.2f, 0.3f);        // low (big motor), high (small motor), seconds; false without a gamepad
input.setMouseCaptured(true);          // hidden and held for mouse-look...
glm::vec2 look = input.mouseDelta();   // ...pixels moved this frame, x right, y down
input.setCursorVisible(false);         // or just hide the free cursor (a crosshair of your own)

input.startTextInput("", 12);          // a name: typed characters go to text(); Backspace edits it
// each frame: input.text(), input.typedText(); wasKeyPressed(SDL_SCANCODE_RETURN) to finish
input.stopTextInput();
```

While text entry is on, keys and actions read as idle (so `W` does not walk while a name is typed), except Backspace,
Delete, Enter, Escape, Tab, the arrows, Home, End and the F keys. A menu or a game UI field that has the keyboard gets the
typing instead. Mouse capture is the same switch as Settings' "Cursor lock" (`Right Alt`), so the editor and a player can
still flip it; the pause menu frees the mouse while it is open and puts back what the game asked for. The engine starts
with the mouse captured: a game with menus to click calls `setMouseCaptured(false)` in setup. A hidden cursor shows
anyway over the pause menu and the editor's panels.

### Audio

Sounds are WAV, MP3 or FLAC files, with paths relative to `bin/` like models. The listener is the active camera.

```cpp
void setup(Engine& engine) override {
    engine.sound().preload("../assets/sounds/explosion.wav"); // decoded in the background
    engine.sound().playMusic("../assets/sounds/music.wav", 0.4f);  // streamed from disk, loops
}

// Fire-and-forget effects: heard the same anywhere, or placed in the world
engine.sound().play("../assets/sounds/laser.wav", 0.35f);
engine.sound().playAt("../assets/sounds/explosion.wav", position, 0.8f, /*pitch*/ 1.05f);

// A sound that follows an entity
Entity fan = engine.entities()
                 .create("Fan")
                 .withModel("../assets/models/box/box.obj", pos, rot, scale)
                 .withSound("../assets/sounds/hum.wav", /*loop*/ true, /*volume*/ 0.6f)
                 .build();
fan.stopAudio();  // an entity's AudioSource, from its handle: also playAudio, pauseAudio, isAudioPlaying,
                  // setAudioVolume, setAudioPitch, setAudioLoop (Lua: self:stopAudio(), self.audioVolume = 0.5)
uint32_t music = engine.sound().playMusic("../assets/sounds/music.wav"); // a handle like the effects, for stopMusic(music)...
```

**The music stack.** Music is a stack of tracks. `playMusic` (Lua `sound.music`) is its bottom, the base track, and works as it always did: it replaces the base track. `pushMusic(path, { volume, loop, fade, priority })` (Lua `sound.pushMusic`) puts a track over it and returns a handle. One track is audible at a time: the one with the highest priority (ties: the newest; the base track is below every priority), and the others stay paused where they were (their position is kept). The change crossfades, a second by default (`fade` is the crossfade of this push, and of the one back when it is popped; given, it also fades the track in over silence). When the audible track is popped, with `popMusic(handle)` (Lua `sound.popMusic`) or because the entity script that pushed it went away (see Who owns what a script opens), the track below fades back in from where it paused. `stopMusic(handle)` takes a track out without the fade, and with no handle means the audible track. `currentMusic()` is the audible handle and `musicStack()` lists the tracks (handle, priority, gain, whether the stream runs, how far into its file it is), for tests. Music pauses with the pause menu and the editor's freeze, and a crossfade stands still then. The limits: one audible track at a time (no layered stems), and no bar-synced transitions or stingers; a track that does not loop and ends stays in the stack, silent, until popped.

```lua
local calm = sound.music("sounds/explore.ogg", 0.5)                          -- the base track
local fight = sound.pushMusic("sounds/boss.ogg", { priority = 10, fade = 2 }) -- crossfades over 2 s
-- ... later
sound.popMusic(fight)                                                         -- the exploring track resumes where it was
```

**Sound behind walls (audio occlusion).** Spatial sounds (`AudioSource` with `spatial = true` and positioned one-shots from `sound.playAt`) within `maxDistance` of the listener are muffled when static or kinematic physics bodies lie between the listener and the source. Music and non-spatial sounds are never occluded, and characters, dynamic bodies, sensors, bodies the listener starts inside, and the source entity (and its children) never block sound. Rays run from the listener to each voice at about 10 Hz (staggered across frames, immediately when a voice starts, and again if either moves more than half the distance between them), counting up to 2 walls: 0 walls = 0, 1 wall = 0.6, 2 or more walls = 0.9. Applied occlusion smooths toward the target with a 0.15 s time constant, multiplying volume by `1 - occlusion * 0.6` and routing the voice through a lazy 2nd-order low-pass filter whose cutoff drops logarithmically from 20 kHz (clear) to 600 Hz (0.9). Turn it off per source (`AudioSource::occlusion`, `entity.audioOcclusion`), per one-shot (`sound.playAt(path, pos, vol, pitch, { occlusion = false })`), or globally (`GameSound::setOcclusion(false)` / `sound.setOcclusion(false)`, which casts no rays), and choose which collision layers block sound with `GameSound::setOcclusionLayers(mask)` / `sound.setOcclusionLayers({ "default", "static" })` (`sound.occlusionLayers()` reads them back). The editor has an `Occlusion` checkbox (plus the live occlusion and cutoff while running) in the `AudioSource` inspector, and **Settings > Debug views > Show audio occlusion** draws the rays and wall hits; see [`examples/assets/scenes/audio_occlusion.json`](examples/assets/scenes/audio_occlusion.json). Limits: this is line-of-sight occlusion only — no echoes, diffraction around doorways, per-material transmission, or changes to distance fade.

**Reverb zones.** A `ReverbZone` component makes sound effects echo while the listener (the camera) is inside a sphere around its entity (`radius`, at the entity's position; local, like an `AudioSource`): presets `small`, `room`, `bathroom`, `hall` and `cave`, or `roomSize`, `damping`, `wet` and `width` of their own. It fades in over `blendDistance` inside the edge, overlapping zones are laid over each other by `priority`, and the mix is smoothed over about a quarter of a second of real time. Effects go through one Freeverb on the effects bus; music stays dry.

```lua
self:setReverbZone({ preset = "cave", radius = 25, blendDistance = 6 })
print(sound.reverb().wet)   -- what the listener hears now
self:removeReverbZone()
```

The editor has a ReverbZone section and draws the spheres with **Show audio occlusion**. A device with more than two channels plays without reverb.

`AudioSource` also sets pitch, whether it is spatial, and how it fades with distance (`minDistance`, `maxDistance`, `rolloff`). Effects (sources and one-shots) pause with `F7` and follow the time scale; music keeps playing. The Settings panel has master, effects and music volumes, and the Properties panel edits an entity's `AudioSource`. Without an audio device the engine runs silently. See [`src/systems/audio/audioSystem.h`](src/systems/audio/audioSystem.h).

### Scenes

A scene file is JSON with one object per entity: its name and its components. Missing fields take the component's defaults, so files can be short and written by hand ([`examples/assets/scenes/playground.json`](examples/assets/scenes/playground.json); [`point_shadows.json`](examples/assets/scenes/point_shadows.json) shows two lights with cube-map shadows):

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
- **Scene**: the place. `loadScene` replaces it, with its areas (see Streaming). Its **Environment** (the Skybox, with
  the sky, fog and ambient light, and the sun) is the one used, not that of an area or of another scene open
  additively. Without a Skybox of its own, one the game created while running is used, else the Game layer's; the sky
  setters (`setSkyColor`, `setFog`...) then give the scene a sky of its own, a copy of that one, and leave the Game
  layer's alone.
- **Running**: what the game creates while it runs (see Play and Stop). It is never saved, and it goes with a scene
  switch and with Stop.

Stop in the editor puts all three back as they were at Play. Format 1 and 2 files load (the old `"world"` key is
converted into `areas`); saving writes version 4, keeping top-level keys the engine does not know.

Saved: `Transform`, `Model` (the file plus per-part color, textures, emission, metallic and roughness changes), `Light`, `Camera` (and which one is active), `Collision`, `ParticleEmitter`, `Trail`, `GravityLens`, `AudioSource`, `Skybox`, `Hidden` and the links of prefab instances (see Hierarchy and prefabs). Runtime state such as live particles is not. Game components are saved once registered; plain data only needs `to_json`/`from_json`:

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

engine.registerComponent<Player>("Player")   // once, after engine.initialize()
    .field("speed", &Player::speed)
    .field("jumpSpeed", &Player::jumpSpeed)
    .field("tint", &Player::tint);
```

Components with handles or links to systems use `SceneSerializer::registerComponent(key, save, load)` instead (see [`src/systems/scene/sceneSerializer.h`](src/systems/scene/sceneSerializer.h)). In the debug UI (`F2`), the Settings panel saves and loads scenes and lists those in `assets/scenes` to switch with a click. `loadScene` reads the new scene's models on worker threads while the current one keeps running (`isLoadingScene()` tells when it is waiting), then switches at the end of a frame. Only uploading to the GPU stays on the main thread.

### Streaming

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
(see Audio) and the one below comes back when the focus leaves. Limits: at most two skies at once (when three or more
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

[`examples/assets/games/knight/scenes/streaming.json`](examples/assets/games/knight/scenes/streaming.json) is a small
example: a hub with the knight of the Animation section, and four areas along a path (the `streaming/` folder next to
it). Run `./bin/engine scene ../examples/assets/games/knight/scenes/streaming.json` and walk the knight down the path
with WASD: the areas ahead appear and the ones behind go.

### Editing joints and ragdolls in the editor

- **Joints** (the Joint section): **Edit in viewport** replaces the entity's gizmo with handles on the joint: a move handle on
  the anchor (Anchor), on the other end of a distance joint (Target anchor), or, for a hinge or slider, a rotate handle that
  sets the axis (Axis); a configurable joint has a Frame handle that turns its X and Y axes together. Values are the joint's own (scale and rotation of the entity included), and each drag is one undo step.
  Not while playing.
- **Ragdolls** (the Ragdoll section): Go limp / Get up in Play, the bones with their radius, length, mass, swing, twist or
  flex, total mass and feet, and Save / Revert to `assets/ragdolls/<model>.json`. Settings > Debug views > **Show ragdolls**
  draws the selected model's bones in its pose (the selected bone brighter), or the bodies of a limp one.

### Game UI

Menus and HUDs are [RmlUi](https://mikke89.github.io/RmlUiDoc/) documents: RML (HTML-like) for structure and RCSS (CSS-like) for style, with flexbox, gradients, shadows, transitions and animations. They are drawn over the scene and under the ImGui debug panels. A data model ties them to game state:

```cpp
#include <RmlUi/Core.h>

struct Hud { int score = 0; } hud;
Rml::DataModelHandle hudModel;

void setup(Engine& engine) override {
    // Data models before the documents that use them
    Rml::DataModelConstructor model = engine.uiContext()->CreateDataModel("hud");
    model.Bind("score", &hud.score);
    model.BindEventCallback("restart", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { /* ... */ });
    hudModel = model.GetModelHandle();

    engine.ui().load("ui/hud.rml");
}

void update(Engine& engine, float dt) override {
    hud.score = 42;
    hudModel.DirtyVariable("score"); // shown this frame
}
```

```html
<!-- hud.rml -->
<rml>
<head><link type="text/rcss" href="hud.rcss"/></head>
<body data-model="hud">
    <div class="score">{{ score }}</div>
    <button data-event-click="restart">Play again</button>
</body>
</rml>
```

RCSS has no default style sheet, so give `div` a `display: block`. `font-family: Inter` and, for titles, `Keep Round` (bold) are loaded, and `LatoLatin` for older documents; `engine.ui().loadFont` adds others. Clicks and key presses the UI uses don't reach the game, and `pointer-events: none` lets clicks pass through HUD areas. `F9` opens RmlUi's debugger to inspect elements and see style errors. The UI layer is drawn without MSAA and composited as it is: RmlUi's own multisampled layer, resolved with a blit, cost 0.6 ms a frame on macOS even for a four-pixel document (the edges of rounded boxes are the only visible difference), so `CMakeLists.txt` patches two lines of RmlUi's GL3 renderer at configure time. Lua can change a document's elements by id (`ui.text`, `ui.class`, `ui.style`), or bind it to a data model of its own (next section). The Space Aliens HUD ([`examples/assets/games/aliens/ui/hud.rml`](examples/assets/games/aliens/ui/hud.rml), driven by `game.lua`) is a complete example of the second, with its menus beside it.

#### Data models in Lua

`ui.model(name, values)` makes a data model from a Lua table, so a document written like the C++ one above (`<body data-model="hud">`, `{{ score }}`, `data-if`, `data-class-*`, `data-style-*`, `data-for`, `data-event-click`) shows what the script writes, with no ids and no `ui.text` calls:

```lua
-- Make the model BEFORE loading the documents that use it
local hud = ui.model("hud", {
  score = 0, lives = 3, items = {},
  buy = function(id, name) ... end,   -- a function is an event: data-event-click="buy(item.id, item.name)"
})
ui.load("ui/hud.rml")

hud.score = hud.score + 10                           -- the document updates at the next frame
hud.items[1] = { name = "pear", qty = 2 }            -- an array of records, shown by data-for="item : items"
table.insert(hud.items, { name = "fig", qty = 4 })
hud.items[2].qty = 5
hud.items[#hud.items] = nil                          -- nil removes the last element (or a record's field)
```

```html
<body data-model="hud">
  <div>{{ score }}</div>
  <div data-class-lost="lives < 1">...</div>          <!-- data-class-NAME="expression" -->
  <div data-for="item : items">{{ item.name }} x{{ item.qty }}</div>
  <button data-event-click="buy(7, 'pear')">Buy</button>
</body>
```

The table's top-level names are the variables a document may use (declare every one there: a new top-level name added later works for the model, but not for a document that was loaded before it); below that level a record's fields and an array's elements come and go freely, nested as deep as you like. A value is a number, a boolean, a string, a `vec3` (the record `x`, `y`, `z`), or a table: `{1, 2, 3}` is an array (so is `{}`), `{ a = 1 }` is a record. What `ui.model` returns is a reference: reading a number gives it, reading a table gives another reference (`hud.items[2].name`), and `#`, `ipairs`, `table.insert` and `table.remove` work on arrays, `pairs` on records. `ui.snapshot(hud.items)` copies one as plain Lua tables, `ui.findModel(name)` finds a model again, and `ui.removeModel(name)` removes it (the documents bound to it keep what they show and stop updating; references to it become errors). Event functions get the arguments the document wrote (numbers, booleans, strings).

**RmlUi binds a document to its model while it loads, so the model must exist before `ui.load` of the documents that use it.** A document that was loaded first stays unbound: the engine says so in the log (`uses the data model "hud", which does not exist`), and `ui.unload` plus `ui.load` after making the model fixes it. Making a model again (a game script that runs again after Stop) puts the new values and events into the model that is there, and the documents already bound to it keep using it. The names the menus use (`pause_menu`, the menu documents' file names, `loading`) are taken. A model an entity script makes goes with that entity (removed after the documents it opened); a document that another holder keeps open when it goes keeps what it shows and stops updating. In C++ it is `engine.ui().model(name, initial, events)` with a `ModelValue` record ([`uiModel.h`](src/systems/ui/uiModel.h)).

### Ambient occlusion

Screen-space ambient occlusion is **on by default**: it darkens the *ambient and indirect* light (the Skybox's
ambient and the sky's lighting) where geometry shuts a point in, so objects get contact shadows where they meet the
floor and creases get dark. Direct lights, emission, unlit materials, transparent surfaces and particles are not
affected, and with it off the image is exactly what it was.

Each frame the opaque geometry is drawn once into a depth texture of its own (a prepass with the
lit shaders cut short, so `vertex()` displacement, skinning, instancing, alpha mask and custom-shader `discard` all match
what is lit). The AO is computed from it with a hemisphere kernel (normals rebuilt from the depth, a 4x4 rotation noise,
a range check) and blurred without crossing edges; the lit shader brings it to the render size, comparing depths. By
default all of it, the depth texture included, is at half the render size (the depth is whole while screen-space
reflections or refraction read it too): on a tile-based GPU, passes of the full size cost the most. Because the
prepass is single-sample and separate, SSAO does not depend on how the scene target is antialiased.

| Setting | Default | Meaning |
| --- | --- | --- |
| `radius` | 0.5 | how far (world units, 0.05 to 10) geometry can shade a point |
| `intensity` | 1 | the AO's power (0 to 4); 0 turns it off |
| `quality` | `"medium"` | `"low"`, `"medium"` or `"high"`: 8, 16 or 32 samples |
| `method` | `"ssao"` | `"ssao"` or `"gtao"`, below |
| `halfResolution` | `true` | compute at half the render size (about 1.4 ms instead of 4 at 3024x1834 on an M5) |

```cpp
engine.graphics().setSsao(false);                       // engine.graphics().ssao()
SsaoSettings ssao = engine.graphics().ssaoSettings();
ssao.radius = 1.0f;
ssao.quality = SsaoQuality::High;
engine.graphics().setSsaoSettings(ssao);                // clamped to the limits above
```

```lua
engine.setSsao(false)                        -- engine.ssao()
engine.setSsaoSettings { radius = 1, quality = "high" }  -- only the fields given change; engine.ssaoSettings()
```

There are two ways to compute it, for about the same time (with the same prepass, blur and settings). **SSAO** counts how
many points around are behind something. **GTAO** (ground-truth AO, [`gtao.frag`](assets/shaders/gtao.frag)) looks along a
few directions for how high the geometry rises on either side and integrates what is left of the sky between; it is
closer to how light really gets into corners, with no dark halos around things.

`radius` and `intensity` belong to the level: they are the `ssaoRadius` and `ssaoIntensity` of the scene's `Skybox`
component, saved in the scene file (and edited in its inspector), and `setSsaoSettings` writes them there. Whether AO is
on, and its quality, are the player's: `project.json` sets the game's defaults, `"graphics": { "ssao": true,
"ssaoQuality": "medium", "ssaoMethod": "gtao" }` (all optional), and the pause menu's Options has an **Ambient occlusion** Off / Low /
Medium / High selector, kept in the save data (`engine.ssao`, `engine.ssaoQuality`, `engine.ssaoMethod`), which wins over the project's. In
the editor, Settings > Interface has the same controls plus **Show AO only**, to tune the radius and intensity.
Custom surface shaders keep texture units 10 to 13 for their texture parameters (4 per material); unit 14 holds SSR and unit 15 holds the AO.

### Screen-space reflections and refraction

Screen-space reflections (SSR) are **off by default**: when turned on, glossy opaque surfaces (wet stone, polished
metal, puddles) and transparent surfaces (water, glass) reflect what is currently on the screen — including moving
characters, pillars, and torches — instead of only the sky and the baked cubemaps. Where a reflection ray
misses or leaves the screen, the surface falls back smoothly to the probes and sky. With SSR off and no material using
refraction, no extra pass or texture is allocated and the rendered image is identical.

**Opaque surfaces.** When SSR is on, the shared depth prepass (`DepthPrepass`) attaches an `RGBA16F` surface buffer
holding octahedral-encoded view-space normals, roughness, and a lit-surface mask. Before the lit passes run,
[`ssr.frag`](assets/shaders/ssr.frag) marches each glossy pixel's reflection ray in screen space (perspective-correct
linear depth, 5 binary refinement steps) and samples the previous frame's resolved HDR color (or TAA's gathered
picture) reprojected by the camera's motion. [`ssrUpsample.frag`](assets/shaders/ssrUpsample.frag) then brings the
result to the render size with a depth-aware upsample whose blur widens with roughness. In the lit shader
(`environmentLight`), the SSR radiance replaces the probe reflection by its confidence, so Fresnel, the BRDF table,
roughness, and specular occlusion all still apply.

**Transparent surfaces (water and glass).** Because transparent surfaces are not in the opaque prepass, a frame that
draws at least one transparent part needing SSR or refraction copies the HDR scene color (after opaque, sky, and
decals, resolving MSAA) into a single-sample `RGBA16F` texture (`PROFILE_GPU("opaque copy")`). Transparent draws then
use a dedicated `#define TRANSPARENT_SSR` shader variant that traces reflections inline (16 steps + 5 binary steps)
against the opaque prepass depth and samples this frame's opaque copy directly. A material can opt out with
`entity:setScreenReflections(false)` (`Material::screenReflections`, default `true`) or `#pragma noscreenreflections`
in a custom shader; if no transparent part needs SSR or refraction, no opaque copy is made.

**Refraction.** Refraction is a material property (`entity:setRefraction(strength)`, `0..1`, default `0`, or
`s.refraction` in a custom `surface()` shader) and works whether SSR is on or off. When `refraction > 0`, the
transparent fragment offsets its screen UV by its view-space normal scaled by `refraction` and the depth to the opaque
surface behind it, falling back to no offset if the offset lands on an object in front of the surface. It composes the
refracted background itself while keeping specular reflections at full strength (not faded by alpha). The example
shaders [`water.glsl`](examples/assets/shaders/examples/water.glsl) and
[`glass.glsl`](examples/assets/shaders/examples/glass.glsl) demonstrate both refraction and transparent SSR.

| Setting | Default | Meaning |
| --- | --- | --- |
| `quality` | `"medium"` | `"low"`, `"medium"` or `"high"`: 16, 32 or 64 ray steps (plus 5 refinement steps) |
| `maxDistance` | 30 | world units a reflection ray travels (1 to 200) |
| `thickness` | 0.3 | assumed thickness of depth-buffer surfaces in world units (0.01 to 5) |
| `maxRoughness` | 0.5 | rougher surfaces get no SSR (full strength up to 0.6 of this, faded to 0 at it; 0 to 1) |
| `intensity` | 1 | how much SSR replaces probes on a hit (0 to 1) |
| `halfResolution` | `true` | trace at half the render size then upsample with a depth-aware filter |

```cpp
engine.graphics().setSsr(true);                          // engine.graphics().ssr()
SsrSettings ssr = engine.graphics().ssrSettings();
ssr.quality = SsrQuality::High;
ssr.maxDistance = 40.0f;
engine.graphics().setSsrSettings(ssr);                   // clamped to the limits above; NaN returns to default
pane.setRefraction(0.2f);                     // 0..1 on transparent materials
pane.setScreenReflections(false);             // opt a transparent part out of SSR
```

```lua
engine.setSsr(true)                           -- engine.ssr()
engine.setSsrSettings { quality = "high", maxDistance = 40 } -- only the fields given change; engine.ssrSettings()
pane:setRefraction(0.2)
pane:setScreenReflections(false)
```

The scene's `Skybox` component stores whether the scene wants SSR (`ssrEnabled`, off by default) and its settings (saved
in the scene JSON under `Skybox.ssr`). The player setting `"ssr"` (`engine.ssr` in save data, on by default) only
permits SSR: SSR is active when **the scene's Skybox wants it AND the player setting allows it** (a scene without a Skybox has
no SSR). `engine.setSsr` changes only the player flag and never modifies the scene's Skybox;
`engine.ssrActive()` returns the effective state. In the editor, Settings > Interface exposes **Screen-space
reflections** and its parameters, the Material inspector exposes **Screen reflections** and **Refraction**, and Debug
views has **Show SSR** to inspect the raw reflected radiance times confidence.

With SSR off and no refracting transparent material, the extra cost is 0 ms.

**Limits (out of scope):**
- Transparent refraction samples the opaque copy, so transparent surfaces behind a refracting one are not seen through
  it; transparent surfaces also do not reflect or refract other transparent surfaces or particles.
- No planar reflections, caustics, underwater fog, or chromatic dispersion; probes and the sky cover off-screen rays.
- No hierarchical depth (Hi-Z) tracing, standalone temporal SSR accumulation, or per-object motion vectors for moving
  reflectors (TAA smooths the interleaved-gradient-noise jitter when enabled; moving objects may lag one frame in
  opaque reflections).
- No dynamic reflection probes or ray tracing.

### Volumetric fog

Fog that the lights show in: shafts of sunlight, cones around lamps, with the shadows of both. It is another thing than
the Skybox's **Fog**, which only fades what is far into a color and costs nothing; a scene may have both. It is **off
until a scene turns it on**, in its Skybox (the editor's Skybox inspector, or the Environment's) or in code:

```cpp
VolumetricFog fog = engine.graphics().volumetricFog();
fog.enabled = true;
fog.density = 0.03f;
engine.graphics().setVolumetricFog(fog);                // kept in the scene file
```

```lua
engine.setVolumetricFog { density = 0.03 }   -- only the fields given change, and it is turned on; false turns it off
```

| Field | Default | Meaning |
| --- | --- | --- |
| `density` | 0.02 | per world unit; the default hides most of what is 100 away |
| `color` | white | how much of each color of the light it scatters |
| `height`, `falloff` | 0, 0.1 | up to that height in the world it is that dense, and above it thins out, that fast per unit (0: not at all) |
| `anisotropy` | 0.5 | how much brighter it is looking toward the light (0 to 0.95) |
| `distance` | 120 | how far from the camera it is drawn |
| `ambient` | 1 | how much of the scene's ambient and sky light it takes |

How finely it is drawn, or not at all, is the player's: `engine.setVolumetricFogQuality` (`"off"`, `"low"`, `"medium"`,
the default, or `"high"`), `"graphics": { "volumetricFog": "low" }` in `project.json`, the pause menu's Options, kept in the
save data as `engine.volumetricFog`. For each pixel of a picture half the size the ray to what is seen there is walked
in 16, 28 or 48 steps, each adding the light that reaches it; the picture is then blurred, keeping to edges, and blended
over the scene ([`volumetricFog.cpp`](src/rendering/volumetricFog.cpp), and `VOLUMETRIC_FOG` in the lit shader). It costs
3 to 6 ms a frame at 3024x1834 on an M5, so it is for scenes that are about it.

Limits: baked lights do not show in it (their light is not there at run time); see-through surfaces are fogged as what is
behind them is; areas cannot have their own; and reflections do not have it.

### Levels of detail

A mesh of 1000 triangles or more gets up to three simplified versions when it loads (on the loading thread, with
[meshoptimizer](https://github.com/zeux/meshoptimizer), kept in the mesh cache so they are made once). Each level aims at
half the triangles of the one before and is kept only if it saves a quarter or more. Parts are simplified one by one, so
materials, part colors and per-part shaders stay right, and each part's open border is held in place, so no crack opens
between parts that touch. A skinned model's levels use the same vertices, joints and weights, and the simplifier is told
where each vertex's joints are, so it does not collapse a limb into its neighbor. The levels' indices follow the original
ones in the same index buffer; the original (level 0) is what picking, physics, navigation and the bounds always use.

Every frame each model is given the coarsest level whose error (how far the simplified surface can lie from the original,
in model units, times the model's scale), seen from the camera, is under one pixel of the render target (so the render
scale counts). The same level is used in every pass of the frame (the depth prepass, the lit pass, the sun's cascades and
the point lights' faces), so shadows match what is drawn; a probe's capture always draws full detail. A model goes to a
coarser level only when it is under 0.8 pixels, and to a finer one as soon as it is over one, so one at a boundary does not
change level every frame. Models at the same level are still drawn in one instanced call.

```cpp
engine.graphics().setLodBias(2.0f);   // engine.graphics().lodBias(): scales the pixel; above 1 takes coarser levels sooner, 0 turns them off (0 to 8)
engine.get<Model>(id).lod = false;   // this model always draws at full detail (saved in scenes as "lod": false)
```

`engine.setLodBias` and `engine.lodBias` are in Lua too, and the player setting `lodBias` (0 to 4) is in the pause menu's
settings service. In the editor, a model's inspector shows its levels' triangle counts and the level it is drawn at, with
a "Level of detail" switch; Settings > Interface has the LOD bias slider, and Settings > Performance and the stats overlay
(F5) show the triangles drawn per frame (`RenderStats::triangles`).

### Impostors

A detailed model that is small on the screen (under 96 pixels across, times the LOD bias) is drawn as a picture of itself
on one quad: two triangles, however detailed it is. The engine takes the pictures on its own the first time they are worth
having: 64 views of the model from its upper half sphere, in one texture (about 11 MB for each kind of model, shared by
every copy of it, at most 16 kinds at a time). The shader blends the three views nearest to the camera's. The pictures hold
the surface (color, normal, depth), not the lit result, so the sun, point lights, shadows and fog work as on the model.

| `Model::impostor` | In scenes | |
|---|---|---|
| `Auto` (default) | | when the far models of its kind add up to 4000 triangles or more, and it has no lightmap |
| `Yes` | `"impostor": true` | always |
| `No` | `"impostor": false` | never |

Skinned models, see-through ones, and ones with a custom shader or a hidden part never are, nor those with the level of
detail off. Their shadows are still the mesh's. Long thin parts (antennas, wings edge-on) are what the pictures show worst:
say No for a model where it can be seen.

```cpp
engine.graphics().setImpostors(false);                             // engine.graphics().impostors(): on by default (Lua too)
engine.get<Model>(id).impostor = ImpostorMode::No;
engine.camera().setViewDistance(800);                   // how far the camera sees, 100 by default (Lua: camera.setViewDistance)
```

### Far models

A far model is one simple model drawn instead of a whole group of them (a village, a castle) when the camera is far: one
draw, a tenth of the triangles, one texture painted with what their materials look like.

1. Put the group's models under one entity, and create 3D Object > Far Model in it.
2. Properties > Far Model > **Bake Far Model**, then save the scene. The panel says "Stale" when the models have changed
   since: press it again.

It stands for the static models under its parent; with no parent, for all the ones of its scene; or for those of a
streaming `area`, in which case it is also what is seen while that area is not loaded. The file is a .glb in
`assets/models/far`. What moves (a door, a person) is still drawn itself, see-through parts are left out, and near `distance`
(150) the two change places at once. Collision, clicks and the light bake are always the real models'.

### Terrain

3D Object > Terrain makes the ground, and View > Terrain has the brushes, used by dragging in the view: **Sculpt** (Raise,
which Shift turns to lowering, Lower, Smooth, Flatten), **Paint** (its layers) and **Scatter** (trees, rocks and prefabs,
over any surface, with Shift to remove them). The ground changed is the selected one, or the scene's. A stroke is one
undo step. In Properties, **Import heightmap** takes a
black and white picture (a 16-bit PNG is best) or a square .r16/.raw file. Up to four layers, each with a color, a texture,
a normal map and a size; a place is a mix of them.

The heights and the paint are in a file of their own (`assets/terrains/*.terrain`), written when the scene is saved. The
ground is solid, the navigation map covers it, and the detail goes down with the distance. It is never turned or scaled:
only the position of its entity counts. It gets no lightmap (light probes light it), though a light bake sees it.

```cpp
engine.terrainHeight(x, z);   // the ground's height there, if there is any (Lua: engine.terrainHeight(x, z), or nil)
engine.terrainLayer(x, z);    // 1 to 4, the layer painted the most there, for footsteps; 0 for none (Lua: nil)
engine.editing().createTerrain("Ground", glm::vec3(0.0f), 512.0f, 120.0f, 513);  // size, lowest to highest, samples per side
engine.get<Terrain>(id).edit().importHeightmap(file);
engine.camera().setShadowDistance(200);  // how far the sun's shadows go, 80 by default (Lua: camera.setShadowDistance)
```

### Decals

A decal is a picture stuck on the surfaces around a place: dirt, a crack, a poster, a bullet hole. It follows the shape
of the terrain and the models inside its box, animated ones included (it bends with their bones, from the pose it was
stuck on in), and is lit as they are. It goes along with what it is on.

- **In the scene:** a `Decal` component (Add Entity > Effects > Decal, or Add Component). Its box is centered on the
  entity, and it paints down the entity's own Y, so the Transform turns and stretches it; Align to surface places it.
  Fields: `texture` and `normalMap` (transparent at the borders for a soft edge), `color`, `opacity`, `size`, `depth`,
  `maxAngle` (70° by default), `blend` (`lit` covers the surface; `multiply` darkens it, keeping its look), `roughness`
  and `metallic`.
- **While the game runs:**

```lua
local id = engine.addDecal{ position = hit.point, normal = hit.normal, texture = "textures/blood.png",
                            size = 0.6, blend = "multiply", life = 20, fade = 2 }   -- nil when there is no surface
engine.removeDecal(id)       -- engine.clearDecals(), engine.decalCount()
engine.setMaxDecals(512)     -- 256 by default, 1024 at most; the oldest goes first; 0 turns them off
```

`entity` limits one to that entity. Decals added at run time all go when the scene is replaced. In C++:
`Engine::addDecal(DecalOptions)` and the same names.

### Occlusion culling

Models completely hidden behind large opaque ones (walls, floors, pillars) are not drawn in the camera's passes (the
SSAO depth prepass, the lit pass and the transparent pass). Because OpenGL 4.1 has no compute shaders, each frame the CPU
rasterizes the front faces of nearby occluders into a small conservative depth image (`OcclusionBuffer`, 320 pixels along
its longer side, storing `1 / distance` minus half a pixel's slope, with a min-nearness mip pyramid) and tests every other
in-frustum model's world bounding box (widened by a pixel in every direction) against it. Everything is computed from the
current frame's transforms, so a camera cut never flashes missing geometry, and shadow passes and cubemap captures
still draw every caster so hidden objects cast visible shadows.

By default (`Model::occluder == OccluderMode::Auto`), opaque, unskinned, standard-shaded models with no physics body or a
static one, at most 2000 triangles, and covering enough of the view act as occluders (up to 20,000 triangles per frame,
nearest first). `OccluderMode::Always` includes moving or higher-poly opaque models (such as a moving platform), `Never`
excludes a model, and `Model::occludable = false` keeps a model drawn even when covered.

```cpp
engine.graphics().setOcclusionCulling(false);                  // engine.graphics().occlusionCulling(): on by default; also --no-occlusion on the CLI
engine.get<Model>(id).occluder = OccluderMode::Always; // saved in scenes as "occluder": "always" | "never"
engine.get<Model>(id).occludable = false;           // saved in scenes as "occludable": false
```

`engine.setOcclusionCulling` and `engine.occlusionCulling` are in Lua too, alongside the `occlusionCulling` player setting.
In the editor, a model's Material inspector has **Occluder** and **Occludable**, Settings > Interface has **Occlusion
culling**, Settings > Debug views has **Show occlusion buffer** (draws the depth buffer in the corner of the Game view),
and Settings > Performance and F5 show how many models were hidden and the CPU time spent (`examples/assets/scenes/dungeon.json` is
an interior test scene of rooms and corridors with ~400 props).

### Window and render resolution

The window starts at 1280x720 (grown on a display with a content scale above 1, such as Windows at 150 %, to at most 90 %
of the screen). A Lua project sets it in `project.json`, every field optional:

```json
"window": { "width": 1600, "height": 900, "fullscreen": false, "renderScale": 1.0 }
```

A C++ game calls `engine.configureWindow({1600, 900, false, 1.0f})` before `initialize()` and the window is created at
that size; called in `setup` it resizes the window instead (visible for a moment). Sizes are in window units (points on
a Retina screen, pixels elsewhere), not framebuffer pixels.

The **render scale** (0.5 to 2, 1 by default) is the share of the framebuffer's pixels the 3D scene is drawn at before it
is stretched onto the window with linear filtering. The framebuffer is already at the display's real pixels on Retina and
other high-density screens, so 0.5 to 0.75 buys frame rate on a 4K display, and above 1 supersamples. The editor panels
and the game UI keep drawing at the framebuffer's own size, and mouse picking is unaffected. In code and in Lua:

```cpp
engine.setWindowSize(1600, 900);          // engine.windowSize()
auto sizes = engine.resolutions();         // sizes that fit the display, smallest first (never empty)
engine.graphics().setRenderScale(0.75f);              // engine.graphics().renderScale(), engine.graphics().renderResolution()
engine.setFullscreen(true);                // engine.isFullscreen()
```

`engine.setWindowSize(w, h)`, `engine.windowSize()`, `engine.resolutions()`, `engine.setRenderScale(s)`,
`engine.renderScale()`, `engine.renderResolution()`, `engine.setFullscreen(on)` and `engine.isFullscreen()` are the Lua
names. The pause menu's Options has a Window size selector and a Render scale slider, kept in the save data
(`engine.window.width`, `engine.window.height`, `engine.renderScale`). When a game closes, its window's size and place
are saved too (`engine.window.x`, `y`, `width`, `height`) and restored at the next start if they still fit on a
connected display, otherwise the window opens centered; a player's saved options win over the game's `window` defaults.
`--deterministic` runs ignore all of this: a fixed window, density 1 and render scale 1.

### Dynamic resolution

```cpp
DynamicResolutionSettings dynamic; // off by default
dynamic.enabled = true;
dynamic.targetFps = 60.0f;
dynamic.minScale = 0.6f;
engine.graphics().setDynamicResolution(dynamic);
engine.graphics().currentRenderScale(); // what the scene is drawn at now
```

```lua
engine.setDynamicResolution(true)                             -- or { targetFps = 120, minScale = 0.7 }
```

While it is on, the scene is drawn below the render scale when the GPU cannot keep up with `targetFps`, down to
`minScale`, and goes back up when there is room. It follows the GPU's time alone: a game held back by its scripts or
physics keeps its resolution. Combine it with TAA (TAAU rebuilds the picture at the window's size and keeps its history
across the steps) or, with TAA off, FSR for a sharper upscale. It does not limit the frame rate. Changes come in
5 % steps. `--deterministic` runs always draw at the render scale.

### Antialiasing and upscaling

The 3D scene is antialiased with **MSAA** (2x by default), and three options are off by default: **FXAA**,
**TAA** (temporal antialiasing) and **FSR 1** (AMD FidelityFX Super Resolution) upscaling for a render scale below 1.
With TAA on and a render scale below 1, TAA itself upscales (**TAAU**) and FSR is skipped.

```json
"graphics": { "msaa": 2, "fxaa": false, "taa": false, "taaSharpness": 0.5, "fsr": false, "fsrSharpness": 0.2,
              "dynamicResolution": false, "targetFps": 60, "minRenderScale": 0.6 }
```

In `project.json` every field is optional (a C++ game calls `engine.graphics().configure({...})`, before `initialize()` or in
`setup`). At run time:

```cpp
engine.graphics().setMsaa(4);          // 0 (off), 2, 4 or 8; other numbers snap down, the GPU's GL_MAX_SAMPLES caps it; engine.graphics().msaa()
engine.graphics().setFxaa(true);       // engine.graphics().fxaa()
engine.graphics().setTaa(true);        // engine.graphics().taa()
engine.graphics().setTaaSharpness(0.5f); // engine.graphics().taaSharpness(): 0 (none) to 1
engine.graphics().setFsr(true);        // engine.graphics().fsr(): upscales only while the render scale is below 1 and TAA is off
engine.graphics().setFsrSharpness(0.2f); // engine.graphics().fsrSharpness(): RCAS, 0 to 2 stops, 0 the sharpest
```

The same names are in Lua (`engine.setMsaa(4)`, `engine.msaa()`, ...). The pause menu's Options has an AA selector (Off,
MSAA 2x, 4x, 8x), an FXAA switch, a TAA switch, an FSR switch (greyed out while TAA is on) and a sharpness slider (in effect
when Render is below 100 % and TAA is off); the choices
are kept in the save data (`engine.msaa`, `engine.fxaa`, `engine.taa`, `engine.fsr`, `engine.fsrSharpness`) and win over the project's
defaults. The editor's Settings > Interface has the same controls next to Render scale (FSR is called FSR 1.0 there, and
is greyed out while TAA is on). `--deterministic` runs ignore the
project's and the player's choices and use the defaults.

- **Pipeline.** The lit passes draw into a multisampled RGBA16F color and depth target. It is resolved with
  `glBlitFramebuffer` into the single-sample scene texture and depth texture before anything samples them (tone mapping,
  bloom). Then: TAA, when on (on the HDR scene; with TAAU its output is already at screen size) -> tone map -> particles and trails
  (display space, not multisampled) -> FXAA -> FSR (EASU, then RCAS; not with TAA) -> composite with the bloom -> screen.
  The bloom is added after the upscale, at screen size: it is soft light that sharpening should not touch. FXAA runs
  before the upscale, at the render size (at screen size after TAAU), so EASU gets a clean image. Shadow maps stay
  single-sample.
- **Resolved depth.** `Renderer::sceneDepthTexture()` (and `sceneColorTexture()`) are single-sample, at the render size and
  valid after `resolveScene`: a `GL_DEPTH_COMPONENT24` texture with `GL_NEAREST` and no compare mode, from the depth blit.
  Passes that read depth use it, never the multisampled buffers.
- **TAA** draws each frame shifted by a different part of a pixel and gathers the pictures over the frames, so it also
  calms what shimmers (thin things, bright specks), at the cost of a little sharpness, which `taaSharpness` gives back
  by sharpening the tone mapped picture and reading textures half a mip level sharper. It works on the HDR scene, after
  MSAA's resolve and before bloom and tone mapping ([`taa.h`](src/rendering/taa.h)). With MSAA off it costs about what
  MSAA 2x does; with both on, the costs add up. What moves by itself — rigid models, animated ones, and custom shaders
  with a `vertex()` function — is followed; see-through surfaces are not, so they soften a little more as they move.
  TAA runs `vertex()` again in its motion pass, where only `time` and the material's parameters exist: a `vertex()`
  that reads something only the lit shader has (such as `useInstancing`) logs a warning and its parts are followed as
  if it did not move them.
  Previous-frame depth rejection clears disoccluded background without ghosting, and the blend weight rises with pixel
  velocity to keep fast motion crisp. Particles are drawn after it.
- **TAAU (temporal upscaling)** turns on automatically whenever TAA is on and the render size is smaller than the
  display size (render scale below 1, or dynamic resolution stepping down): instead of resolving at the low resolution
  and stretching, TAA reconstructs directly at display resolution from jittered low-resolution frames, adjusting the
  Halton jitter phase count and texture mip bias for the scale. Because history lives at display resolution, dynamic
  resolution steps keep the accumulated picture without dropping history. When TAA is on, FSR 1's EASU/RCAS is skipped
  and sharpening uses `taaSharpness`. Above scale 1, TAA stays at render resolution and downsamples linearly as before.
- **FSR at a render scale of 1 or above (or while TAA is on) does nothing** (with TAA off and scale below 1 it upscales;
  above 1 the linear downsample is kept). EASU and RCAS are fragment-shader ports of `ffx_fsr1.h` (GLSL 330, no compute) in
  [`assets/shaders/fsrEasu.frag`](assets/shaders/fsrEasu.frag) and [`fsrRcas.frag`](assets/shaders/fsrRcas.frag), MIT
  licensed, copyright (c) 2021 Advanced Micro Devices, Inc., with their license header kept in each file. The optional
  RCAS denoise is left out. FXAA is NVIDIA's FXAA 3.11 (quality preset 39), [`fxaa.frag`](assets/shaders/fxaa.frag).
- **Alpha-to-coverage.** While MSAA is on, the edges of cut-out surfaces are smoothed in the opaque pass: alpha-mask
  materials (leaves, fences) and custom shaders that call `cutBelow(value, threshold)` in `surface()`, which discards where
  `value < threshold`, or with MSAA gives a one-pixel soft edge (the dissolve example uses it). A plain `discard` in a
  custom shader stays a hard edge. Blending materials and the transparent pass are not affected.
- **Leaves.** Alpha-mask materials are drawn last of the opaque ones, their depth alone first, so that what is hidden
  behind other leaves is not lit. Custom shaders are left out of this.
- **Limits.** MSAA resolves in linear HDR, so a very bright edge (a lamp against a dark sky) is averaged before tone
  mapping and can look slightly harsher than in a post-tonemap resolve. Particles and the game UI are not multisampled
  (FXAA covers the particles).

### Saved data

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

#### Save slots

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
  ([`GameSave`](src/engine/gameSave.h)), with `slots()` (`GameProgress`), and `GameEntity::setSavedState`. The `save.get` / `save.set` values belong to
  the whole game, not to slots.

### Menus

The pause menu is a document of your project, `assets/ui/pauseMenu.rml` (with `pauseMenu.rcss` next to it): new
projects get a copy, and the engine only knows how to open it, close it and bind a generic data model to it. There
are three levels of use.

**1. As it ships.** Turn it on and `Escape` opens it: Resume, Options (Master, Music and Effects volume, Window size,
Fullscreen, VSync, Render scale, AA, FXAA, TAA, FSR and its sharpness, Ambient occlusion and its quality, Back) and Quit.
Opening it pauses the game like `F7` does, frees the cursor and keeps keys, clicks and gamepad input away from the
game until it closes (`Escape` again, or Resume; in Options it goes back first).

```lua
ui.pauseMenu(true)       -- Escape opens it; returns the pause menu's Menu
ui.pauseMenu():open()    -- from code; ui.pauseMenu():open("options") starts on a screen of the document
ui.pauseMenu():close()
if ui.pauseMenu():isOpen() then ... end
```

```cpp
engine.ui().pauseMenu(true);
engine.ui().pauseMenu().open();                // from code, e.g. a button of your own
engine.ui().pauseMenu().close();
if (engine.ui().pauseMenu().isOpen()) { /* ... */ }
engine.quit();                                 // closes the game at the end of the frame
```

The behavior has options, each with the shipped behavior as its default. In Lua a table (`ui.pauseMenu(true)` is
`{ enabled = true }`), in C++ `PauseMenuOptions` with `engine.ui().pauseMenu(options)`:

```lua
ui.pauseMenu{
  enabled    = true,                  -- Escape opens it (false: only code does)
  document   = "ui/pauseMenu.rml",    -- relative to assets/; default: the project's ui/pauseMenu.rml
  pause      = true,                  -- opening pauses the game; false: physics, animation and scripts keep running under it
  freeCursor = true,                  -- opening frees the mouse and shows the cursor; closing gives it back as it was
  blockInput = true,                  -- keys and clicks do not reach the game while it is open
  escape     = true,                  -- Escape opens it, goes back a screen and closes it; false: Escape does nothing
}
```

`Escape` is left alone while an editor text field is active, or while the editor panels (`F2`) are showing and one of
them has focus, and when the game's own UI used the key. The document is looked for in this order: the `document`
option (a path that does not exist is a warning in the log, then the next one), the project's `assets/ui/pauseMenu.rml`,
and the engine's own copy (`assets/ui/engine/pauseMenu.rml`, which projects made before the file was part of the
template keep using).

**2. Edit the project's `pauseMenu.rml`.** It is your file: change the texts, the screens, the style in
`pauseMenu.rcss`, add a button. The document is written against a data model named `pause_menu`, the same for every
document, which has one entry per player setting (see below):

| Name | What it is |
| --- | --- |
| `settings.<name>` | The value of a setting: a number, a boolean, or a choice's value. A number also works as `data-value="settings.masterVolume"` on `<input type="range">` (with `min`, `max` and `step` of the setting) |
| `labels.<name>` | Its text for the screen: `MSAA 4x`, `1920 x 1080`, `75%`, `On` |
| `enabled.<name>` | Whether it matters now (`data-class-disabled="!enabled.fsrSharpness"`): FSR needs TAA off, its sharpness also FSR on and a Render scale below 100 %, the Window size is fixed in fullscreen, the AO quality needs AO on |
| `screen` | The screen shown: `main` when the menu opens. Use `data-if="screen == 'options'"` on a `div` for each screen |

| Event | What it does |
| --- | --- |
| `set('name', value)` | Sets a setting: `set('msaa', 4)`, `set('fxaa', true)`, `set('ssaoQuality', 'high')` |
| `step('name', 1)` | One step up (`1`) or down (`-1`): a number by its step, a choice to the next one (around the ends), a boolean flips |
| `toggle('name')` | A boolean flips, a choice goes to the next one |
| `show('screen')` | Goes to another screen of the document; `back()` returns |
| `back()` | Back to the screen before; from the first screen it closes the menu |
| `resume()`, `close()`, `quit()` | Close the menu (the two are the same); close the game |
| `open('ui/options.rml')` | Opens another menu document on top of this one (see Menu documents below); `back()` or `Escape` there returns |
| `action('name')` | Calls the game's callback (below), for anything the menu does that is yours |

```xml
<body data-model="pause_menu">
  <div data-if="screen == 'main'">
    <button data-event-click="resume()">Resume</button>
    <button data-event-click="show('options')">Options</button>
    <button data-event-click="action('restart')">Restart level</button>
  </div>
  <div data-if="screen == 'options'">
    <input type="range" min="0" max="1" step="0.01" data-value="settings.masterVolume"/> {{ labels.masterVolume }}
    <button data-event-click="step('msaa', 1)">{{ labels.msaa }}</button>
    <button data-class-on="settings.fxaa" data-event-click="toggle('fxaa')">FXAA {{ labels.fxaa }}</button>
    <button data-event-click="back()">Back</button>
  </div>
</body>
```

The game hears about the menu with callbacks. In Lua they are the functions of the game script every menu has, called
with the menu's name, `"pause"` here; in C++ they go through `engine.ui()`:

```lua
function onMenuOpened(menu) end                -- menu == "pause"
function onMenuClosed(menu) end
function onMenuAction(menu, name)              -- from action('name') in the document
  if menu == "pause" and name == "restart" then
    ui.pauseMenu():close()
    engine.loadScene("scenes/level.json")
  end
end
```

```cpp
engine.ui().pauseMenu().onAction([&](const std::string &name) { if (name == "restart") { /* ... */ } });
engine.ui().pauseMenu().onOpened([] { /* ... */ });
engine.ui().pauseMenu().onClosed([] { /* ... */ });
```

**3. Your own menu.** The settings are a service of their own, so a menu you build with `ui.load` (or in RmlUi
directly) uses the same options, the same save keys and the same startup, without the pause menu:

```lua
-- a title screen with a volume slider and a quality button
ui.load("ui/title.rml")
ui.onClick("quality", function()
  settings.step("msaa")                        -- applies it and keeps it in the save data
  ui.text("quality", settings.label("msaa"))   -- "MSAA 4x"
end)
settings.set("masterVolume", 0.5)
```

### Menu documents and screens

The pause menu is one use of a more general mechanism: **any** RmlUi document of your project can be a menu, with the
same data model, events and options. A main menu, a game over screen and an Options screen are menus too, and new
projects ship all three (`assets/ui/mainMenu.rml`, `gameOver.rml`, `options.rml`, styled by `pauseMenu.rcss` and
`screens.rcss`).

```lua
local main = ui.menu("ui/mainMenu.rml", { escape = "none" })   -- makes the menu, opens it, returns a handle
main:isOpen()              -- true
main:show("credits")       -- a screen of the document (data-if="screen == 'credits'"); back() returns
main:close()
main:open()                -- again, later (main:open("credits") starts on a screen)
```

```cpp
MenuOptions options;
options.escape = MenuEscape::None;
Menu &main = engine.ui().menu("ui/mainMenu.rml", options);   // main.close(), main.isOpen(), main.show("credits")
```

The document starts with `<body data-model="mainMenu">`: the data model is named after the file, without `.rml`
(the pause menu's is `pause_menu`), and has everything in the tables above (`settings`, `labels`, `enabled`, `screen`
and the events). Two menus cannot use the same document at the same time. The document is loaded when `ui.menu` is
called, so `ui.text("final-score", 12)` and the rest of the `ui` functions reach its elements by id, before and after
it is shown. The options:

| Option | What it does |
| --- | --- |
| `pause` | Opening pauses the game like `F7`; closing gives the pause back as it was (default `true`) |
| `freeCursor` | Opening frees the mouse and shows the cursor; closing gives it back (default `true`) |
| `blockInput` | Keys, clicks and gamepad input do not reach the game while it is open (default `true`) |
| `escape` | What `Escape` does while this menu is on top: `"close"` (default) steps back from a screen and closes the menu on the first one; `"back"` only steps back; `"quit"` quits the game on the first screen; `"none"` does nothing, which is what a main menu wants. `true` and `false` are `"close"` and `"none"` |
| `name` | What the callbacks call it. Default: the file's name without `.rml` (`mainMenu`) |

Calling `ui.menu` again for the same menu changes its options and opens it.

**A stack.** Only the menu opened last takes input: opening one over another hides the one below, and closing the top
one (`back()` on its first screen, `Escape`, `close()`) shows it again. That is how Options works in the pause menu and
the main menu: a button with `open('ui/options.rml')` opens the Options document over them. A menu opened that way
leaves pause and cursor to the menu below it (`ui.menu("ui/options.rml", { pause = false, freeCursor = false })` is the
same by hand). Closing a menu with others over it closes those first. `Escape` goes to the menu on top only; with the
pause menu enabled it opens only when no menu is open.

**Actions.** `action('name')` in a document is how a button reaches the game. One callback serves every menu, with the
menu's name first:

```lua
function onMenuAction(menu, name)        -- also onMenuOpened(menu) and onMenuClosed(menu)
  if menu == "mainMenu" and name == "play" then ... end
end
```

```cpp
engine.ui().onMenuAction([&](const std::string &menu, const std::string &name) { /* ... */ });
engine.ui().onMenuOpened([](const std::string &menu) { /* ... */ });
engine.ui().onMenuClosed([](const std::string &menu) { /* ... */ });
```

**Another scene.** The game script runs across scene loads (levels keep their menus and score). When a scene replaces the
open ones (`engine.loadScene`, the editor's File > Open), the game script and the `--script` one get
`onSceneLoaded(path)`; a game whose scene that is not puts its menus, HUD (`ui.unload(path)` closes a document
`ui.load` opened) and music away, as Space Aliens does ([`game.lua`](examples/assets/games/aliens/scripts/game.lua)).

The pause menu is the menu named `pause`: its actions call `onMenuAction("pause", name)`, and `onMenuOpened("pause")`
and `onMenuClosed("pause")` tell when it opens and closes. A button that should
close its menu and start something does both in the game (`main:close()` in `onMenuAction`): closing is the game's
choice, and the document's `close()` button event stays for menus that only close.

**Loading screen.** `engine.loadScene` reads the scene's models in the background and switches when they are ready.
Turn the loading screen on and a document of yours shows when that takes more than a moment:

```lua
ui.loadingScreen()    -- shows assets/ui/loading.rml; ui.loadingScreen(false) turns it off
ui.loadingScreen{ document = "ui/loading.rml", delay = 0.2, minimumTime = 0.5 }
```

```cpp
LoadingScreenOptions options;               // document, delay, minimumTime
engine.ui().loadingScreen(options);         // or engine.ui().loadingScreen(true / false)
```

It appears when a load has lasted `delay` seconds (a load that is over sooner never shows it), and stays at least
`minimumTime` seconds, so it does not flash. Its document is written against the data model `loading`: `progress`
(0 to 1) and `percent` (0 to 100, for `data-style-width="percent + '%'"` and text). **The progress is real, but coarse:**
it is the share of the scene's models that are read (`engine.sceneLoadProgress()` in Lua and C++ gives the same
number). The scene's own entities are made in one step at the end and textures upload as they are first drawn, and
neither is counted, so a scene with one or two models jumps from 0 to 1. That is why the shipped `loading.rml` also
pulses on its own with an RCSS animation: it looks alive whatever the progress does. Scenes whose models are all loaded
already switch in the frame they are asked for and never show it.

The shipped game uses all of this: `game.lua` (or `main.cpp`) shows the main menu on start, Play starts a thirty second
round, and the game over screen (`You win!` for all eight coins, `Time's up` otherwise) offers Try again and Main menu.

### Player settings

`PlayerSettings` (`engine.settings()` in C++, the `settings` table in Lua) owns every option a player can change. Each
one has a name, a type, a range and step or a list of choices, and is applied to the engine and kept in the save data
under the key it has always had, so saves from before keep working.

| Name | Type | Range or choices | Save key |
| --- | --- | --- | --- |
| `masterVolume`, `musicVolume`, `effectsVolume` | number | 0 to 1, step 0.01 | `engine.volume.master`, `.music`, `.effects` |
| `resolution` | choice | the window sizes that fit the display (`"1920 x 1080"`) and the window's own | `engine.window.width`, `engine.window.height` |
| `renderScale` | number | 0.5 to 2, step 0.05 | `engine.renderScale` |
| `dynamicResolution` | bool | | `engine.dynamicResolution` |
| `targetFps` | choice | `30`, `60`, `90`, `120`, `144`: dynamic resolution's frame rate | `engine.targetFps` |
| `msaa` | choice | `0`, `2`, `4`, `8` (`Off`, `MSAA 2x`...; the GPU may cap it) | `engine.msaa` |
| `fxaa`, `fsr` | bool | | `engine.fxaa`, `engine.fsr` |
| `fsrSharpness` | number | 0 to 2, step 0.05 | `engine.fsrSharpness` |
| `ssao` | bool | | `engine.ssao` |
| `ssaoQuality` | choice | `"low"`, `"medium"`, `"high"` | `engine.ssaoQuality` |
| `ssaoMethod` | choice | `"ssao"`, `"gtao"` | `engine.ssaoMethod` |
| `volumetricFog` | choice | `"off"`, `"low"`, `"medium"`, `"high"` | `engine.volumetricFog` |
| `taa` | bool | | `engine.taa` |
| `lodBias` | number | 0 to 4, step 0.25 (0 is off) | `engine.lodBias` |
| `occlusionCulling` | bool | | `engine.occlusionCulling` |
| `fullscreen`, `vsync` | bool | | `engine.fullscreen`, `engine.vsync` |

```lua
settings.get("msaa")                -- 4
settings.set("msaa", 2)             -- also settings.set("msaa", "MSAA 2x"); false if it does not fit
settings.step("resolution", 1)      -- the next window size; -1 the previous (a boolean flips)
settings.label("renderScale")       -- "75%"
settings.choices("msaa")            -- { "Off", "MSAA 2x", "MSAA 4x", "MSAA 8x" }
settings.enabled("fsrSharpness")    -- whether it matters now
settings.kind("msaa")               -- "choice" ("number", "bool"); settings.range("renderScale") gives min, max, step
settings.names()                    -- every name
settings.reset("msaa")              -- back to the game's default, out of the save data; settings.reset() for all
```

```cpp
engine.settings().set("msaa", 4.0);              // Value is a variant of bool, double and std::string
engine.settings().step("resolution", 1);
std::string text = engine.settings().label("msaa");
```

A number is clamped and rounded to its step. `set` and `step` apply the value, then keep what took effect in the save data
(written when the pause menu closes and when the game quits). Adding an option is one entry in the registry in
`src/engine/playerSettings.cpp`; the pause menu, Lua and the saves pick it up from there.

**Start-up order.** The player's saved choices are applied when the game starts, whether or not any menu is used: first
the engine's defaults, then the game's (`project.json`'s `window` and `graphics`, or what C++ code configured before
`Engine::run`), then what the player saved, then the game's `setup` and `onStart`. The saved choice wins. The window's
size and place are restored with the window (see the window section). A C++ game that names itself with `setGameName` in
`setup` has its own save applied at that point; call it first, before setting the game's own defaults. `reset` goes
back to the defaults of the second step. `--deterministic` runs do not read the player's save.

---

<a id="technologies"></a>

## Technologies

| Category       | Technology          |
| -------------- | ------------------- |
| Language       | Modern C++ (C++17+) |
| Graphics API   | OpenGL              |
| Build System   | CMake               |
| Window & Input | SDL3                |
| Mathematics    | GLM                 |
| Asset Loading  | Tiny_Obj, tinygltf  |
| Audio          | miniaudio           |
| UI Framework   | Dear ImGui and ImGuizmo (editor), RmlUi (game UI) |
| Dependencies   | See `external/`     |

---

<a id="contributing"></a>

## Contributing

Contributions are welcome! Please follow these steps:

1. **Fork** the repository
2. **Create** a feature branch
   ```bash
   git checkout -b feature/my-feature
   ```
3. **Commit** your changes with a descriptive message
   ```bash
   git commit -m "feat: add my feature"
   ```
4. **Push** to your fork
   ```bash
   git push origin feature/my-feature
   ```
5. **Open** a Pull Request

Check the [Issues](https://github.com/phmuni/keep/issues) and [Projects](https://github.com/phmuni/keep/projects) pages for open tasks and planned features.

---

<a id="license"></a>

## License

This project is licensed under the **MIT License** — see the [LICENSE](LICENSE) file for details.

The knight (`examples/assets/models/knight`, see its [LICENSE.txt](examples/assets/models/knight/LICENSE.txt)) is from KayKit: Adventurers by
Kay Lousberg (www.kaylousberg.com), CC0.

The libraries it is built with have licenses of their own, quoted in [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)
(written and checked by `tools/third_party_licenses.py`). Every game gets a copy in `bin/engine-assets`: keep it in what you
ship.

Third-party code in the engine's own files: the FSR 1 shaders (`assets/shaders/fsrEasu.frag`, `fsrRcas.frag`) are ports of
AMD FidelityFX Super Resolution 1.0 (`ffx_fsr1.h`), MIT License, copyright (c) 2021 Advanced Micro Devices, Inc.; the
license text is in each file's header. `assets/shaders/fxaa.frag` follows Timothy Lottes' FXAA 3.11.

---

<div align="center">

Made by [phmuni](https://github.com/phmuni) · [Report a bug](https://github.com/phmuni/keep/issues) · [Request a feature](https://github.com/phmuni/keep/issues)

</div>
