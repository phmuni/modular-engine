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
[![Vulkan](https://img.shields.io/badge/Vulkan-1.3-A41E22?logo=vulkan)](https://www.vulkan.org/)

Shape your world in the editor, bring it to life in Lua or C++, and export a game of your own.<br/>
Rendering, physics, animation, audio, navigation and UI come in the box. Open source, under the MIT License.

[Documentation](#documentation) · [Features](#features) · [Architecture](#architecture) · [Installation](#installation) · [Usage](#usage) · [Contributing](#contributing)

<br/>

<img src="docs/images/black-hole.png" alt="Black hole example: a lensed particle accretion disk" width="100%"/>

<sub>The black hole example: 86k particles on Keplerian orbits, bent by a point-mass gravitational lens.</sub>

</div>

---

## Documentation

- [Getting started](docs/getting-started.md), and a first game [in Lua](docs/first-game-lua.md) or [in C++](docs/first-game-cpp.md)
- [How a game is put together](docs/concepts.md)
- [API reference](docs/api/README.md), Lua and C++
- Each system in depth, by subject:
  - Making a game: [Projects](docs/projects.md), [Scripting in Lua](docs/scripting.md), [Games in C++](docs/cpp.md), [Scenes and streaming](docs/scenes.md), [The editor](docs/editor.md), [Input](docs/input.md), [Camera](docs/camera.md), [Saved data](docs/saving.md)
  - The world and who lives in it: [Physics and collisions](docs/physics.md), [Navigation](docs/navigation.md), [Animation](docs/animation.md), [Characters and combat](docs/characters.md), [Audio](docs/audio.md), [UI, menus and settings](docs/ui.md)
  - Rendering: [Materials and shaders](docs/materials.md), [Lighting and atmosphere](docs/lighting.md), [Terrain and large worlds](docs/large-worlds.md), [Resolution and antialiasing](docs/display.md)
  - The engine itself: [Examples and controls](docs/examples.md), [Working on the engine](docs/development.md)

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
| **Vulkan Rendering**       | A clustered forward renderer on Vulkan 1.3, on macOS, Windows and Linux, with your own GLSL shaders where you want them |
| **Instanced Rendering**    | Models sharing mesh and material are drawn in one call, in the main and shadow passes |
| **Levels of Detail**       | Meshes of 1000 triangles or more get up to three simplified versions when they load (meshoptimizer, kept in the mesh cache), and each model is drawn with the coarsest one whose error is under about a pixel on screen, in every pass; skinned models too. `engine.setLodBias`, `Model::lod`; see [Levels of detail](docs/large-worlds.md#levels-of-detail) |
| **Baked Lighting**         | A CPU path tracer bakes lightmaps (bounced light, direction, shadow masks) and light probe volumes from the static models; lights are Realtime, Mixed or Baked, and baked light follows flickering lights; see [Baked lighting](docs/lighting.md#baked-lighting-lightmaps-and-light-probes) |
| **Screen-space Effects**   | Ambient occlusion (SSAO or GTAO), reflections on opaque and transparent surfaces, refraction, volumetric fog |
| **Antialiasing & Upscaling** | MSAA, FXAA, TAA with TAAU upscaling, FSR 1, dynamic resolution |
| **Terrain & Open Worlds**  | Terrain with sculpt, paint and scatter brushes, impostors and far models for distant objects |
| **Decals**                 | Pictures stuck on surfaces, animated models included, from the scene (`Decal`) or at run time (`engine.addDecal`) |
| **Frustum Culling**        | Models outside the camera are skipped using their mesh's bounding sphere       |
| **Occlusion Culling**      | Models completely hidden behind large opaque geometry (walls, floors, pillars) are skipped in the camera's passes via a conservative CPU depth buffer, without affecting shadows or probes; `engine.setOcclusionCulling`, `Model::occluder`, `Model::occludable`; see [Occlusion culling](docs/large-worlds.md#occlusion-culling) |
| **PBR Material System**    | Per-submesh metallic-roughness materials (Cook-Torrance GGX) with base color, metallic-roughness, occlusion, normal, emission and height maps (parallax occlusion mapping); shared material files (`.mat.json`) with thumbnails, Make unique, Extract from glTF and texture sets matched by file name; see [Material files](docs/materials.md#material-files) |
| **Shader Graph**           | A node editor for surface shaders (`.shadergraph.json`): about 45 nodes, edits shown live in the scene, Export GLSL; see [Shader graph](docs/materials.md#shader-graph) |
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
| **Lighting System**        | Directional (up to 4), point, and spotlight types with intensity and cutoff controls, gamma-correct by default; clustered forward lighting handles up to 1024 visible point/spot lights, each with a `range` (inverse-square-like falloff that is exactly 0 at the range); like Unity, Godot and Unreal a light is placed and aimed by its entity (its direction and offset are local, so a spot on a child entity turns with its parent) and has no ambient of its own |
| **Transparency & Sorting** | Transparent objects are drawn back to front, each with its own opacity |
| **Audio**                  | 3D positioned sounds following the camera, one-shots, streamed music with a priority stack and crossfades, volume buses, sounds muffled behind walls, reverb zones (miniaudio); effects pause with `F7` |
| **Game UI**                | Menus and HUD as RmlUi documents (HTML/CSS-like RML/RCSS) with data binding, transitions and animations; `F9` opens its debugger |
| **Pause Menu**             | A ready-made menu (Resume, Options, Quit) on `Escape`, a document of your project written on the generic `pause_menu` data model: `engine.ui().pauseMenu(true)`, or `ui.pauseMenu(true)` in Lua; the player's options are the `settings` service |
| **Menus & Screens**        | Any RmlUi document as a menu (`ui.menu(path, options)` / `engine.ui().menu(path, options)`): a stack where only the top one takes input, options for pausing, the cursor and `Escape`, buttons that reach the game with `action('name')`; the pause menu is one of them. A loading screen for slow scene loads (`ui.loadingScreen()`). New projects ship a main menu, Options, game over and loading screens |
| **Saved Data**             | A per-game key-value store for progress and settings in the user's preferences folder, written atomically: `engine.save().values()`, or `save.get` / `save.set` in Lua. Save slots with stable entity ids, destroyed entities that stay gone, respawn and autosave (`save.useSlot`); see [Saved data](docs/saving.md) |
| **Lua Scripting**          | Entity and game scripts with hot reload, the engine's API, and C++ functions handed to them (Lua 5.4, sol2) |
| **Project Launcher**       | Creates Lua, C++ or C++ + Lua projects, builds, plays and exports them, opens them in VS Code |
| **Skeletal Animation**     | glTF skins and clips (linear, step, cubic spline), crossfades, rigid parts following their nodes, animated shadows; state machines (JSON: states, blends, parameters, transitions) |
| **Physics**                | Jolt: static, dynamic and kinematic bodies (box, sphere, capsule, convex hull, mesh), a character controller that rides moving platforms, impulses, raycasts and contact events, collision layers with a matrix, interpolation between steps |
| **Joints**                 | Hinge, slider, fixed, distance and configurable (six degrees of freedom) joints with motors, limits, springs and break forces (`setJoint`, `onJointBroken`), edited with handles in the view; see [Joints](docs/physics.md#joints) |
| **Navigation**             | A tiled navigation mesh (Recast and Detour) built from the physics world: bridges, floors above floors, stairs, ramps and ceilings, paths around obstacles (`engine.navigation().findPath`, `nav.path` in Lua), tiles rebuilt on demand (`rebuild`, `nav.rebuild`), links to jump, climb or drop over (`setNavLink`), drawn by the editor's "Show navigation" |
| **Play / Stop**            | Freeze the game, edit, Play from there and Stop back to the saved state, game components included (`Ctrl+P`) |
| **Hierarchy & Prefabs**    | Parent/child entities (`setParent`, `withParent`) and prefabs (`savePrefab`, `spawn`, nested prefabs), saved in scenes and edited in the editor |
| **Bone sockets & hitboxes** | Entities that follow a bone of an animated model (`attachTo`, `socket` in `create`, a Bone picker in the editor), swept weapon capsules that hit each target once per swing (`setHitbox`, `sweep`, drawn by "Show hitboxes"), hurtboxes fitted to each bone of any skeleton so a hit says where it landed (`setHurtboxes`, `hit.bone`), per-part visibility (`setVisible(false, part)`) |
| **Spring Bones**           | Capes, hair and flags that swing (`SpringBones`, with sphere and capsule colliders) |
| **Lock-on**                | The follow camera keeps a target in view, switching by mouse flick or stick (`camera.lockOn`) |
| **Linked Prefabs**         | Instances remember their prefab file and follow it when it changes (in the editor or on disk), keeping what they changed themselves; Apply, Revert and Unpack in the Properties panel (undoing an Apply puts the prefab file back too) |
| **Asset Browser**          | The editor's Assets panel lists `assets/` by kind with a search box: drag models and prefabs into the view, scripts and sounds onto entities, double-click to open; files and folders dropped from the Finder or Explorer are copied into the project |
| **AI Assistants (MCP)**    | Development builds serve an MCP server on 127.0.0.1 so a coding assistant can read and edit the open scene, run Lua, play and stop and take screenshots; new projects ship its configuration and an `AGENTS.md`; see [AI assistants and MCP](docs/projects.md#ai-assistants-and-mcp) |
| **Multi-select**           | Ctrl/Cmd+click, Shift+click ranges and a box in the view select several entities; the gizmo, Properties, duplicate, copy, paste and delete work on all of them |
| **Collisions**             | Axis-aligned boxes (`withCollision`, or fitted to the model with `withModelCollision`), queried by component pair (`forEachCollision<Bullet, Enemy>`) and by ray (`raycast<Enemy>`) |
| **Particle System**        | Advanced emitter with cone/sphere/box/ring shapes, attraction, and recycling   |
| **Trails**                 | A `Trail` component leaves a fading ribbon behind an edge that moves: a blade, a projectile, a dash |
| **Gravitational Lensing**  | `GravityLens` component bends particles behind it into primary and secondary images |
| **Performance Overlay**    | `F5` shows FPS, frame time, work time before the buffer swap and the worst frame |
| **Frame Profiler**         | CPU time per engine stage and GPU time per render pass, as a tree: the editor's Profiler panel (View menu), the F5 overlay, `engine.profile()` / `Engine::profile()` and `--benchmark --profile`; off unless one of them asks. See [Profiling](docs/development.md#profiling) |
| **VSync & Pause**          | `F6` toggles vsync; `F7` pauses the simulation while the camera keeps moving |
| **Scenes**                 | JSON scene files (format 4) in three layers: the Game layer (player, camera, HUD; survives scene switches), the Scene (the place, with its environment and areas) and what the game creates while running; additive scenes (`loadSceneAdditive`); see [Scenes](docs/scenes.md#scenes) |
| **Streaming**              | A scene's areas (scene files with bounds) load `always`, by `distance` from the player or by `script`, in the background with no loading screen (`streaming.load`, `onAreaLoaded`/`onAreaUnloaded`); each area can change the sky, ambient, fog, sun and music as the player walks in; what an area brings is spread over several frames; `teleport` waits for the areas at its destination (a bonfire warp); see [Streaming](docs/scenes.md#streaming) |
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
│  │  (Entities, │  │  (Vulkan,    │  │  (SDL3)       │  │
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
- A graphics card and driver with **Vulkan 1.3**
  - Windows and Linux: any from about 2018 on, with an up-to-date driver
  - macOS: Apple Silicon and macOS 26 or newer. The build needs the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac)
    ([details](docs/development.md#the-gpu-layer)); its KosmicKrisp driver goes with the programs, so players install nothing
- **Git**

---

<a id="installation"></a>

## Installation

**Clone the repository:**

```bash
git clone https://github.com/phmuni/keep.git
cd keep
```

Bundled dependencies (ImGui, stb_image, Tiny_Obj, tinygltf) live in `external/`. SDL3, GLM, nlohmann/json, miniaudio, RmlUi, FreeType and the Vulkan libraries (volk, Vulkan Memory Allocator, glslang) are fetched automatically by CPM at configure time (internet required on first build).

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
cmake --build build --config Release
```

**3. Run:**

```bash
./bin/engine              # opens in the editor (Play, Ctrl+P, starts the game; --play starts it at once): Space Aliens (a Lua game, examples/assets/games/aliens/)
./bin/engine blackhole    # Black hole
./bin/engine stress       # 2500 lit, shadowed boxes (for benchmarking)
./bin/engine view path/to/model.glb   # any OBJ or glTF/GLB, framed automatically
./bin/engine scene [file.json]        # scene files in examples/assets and assets/scenes; [ and ] switch between them
```

The [examples and their controls](docs/examples.md) have a page of their own. `F2` shows and hides the editor.

<a id="usage"></a>

## Usage

Most games start in the launcher (`./bin/launcher/launcher`): it creates a project in Lua, C++ or both, opens it in the editor and
exports it. [Getting started](docs/getting-started.md) goes through it step by step. This is a script that turns the
entity it is on:

```lua
properties = { speed = 90 }          -- degrees per second, tunable in the editor

function onUpdate(self, dt)
  local rotation = self.rotation
  rotation.y = rotation.y + self.speed * dt
  self.rotation = rotation
end
```

In C++, a game is a class with `setup()` and `update()`: see [Games in C++](docs/cpp.md).

<a id="technologies"></a>

## Technologies

| Category       | Technology          |
| -------------- | ------------------- |
| Language       | Modern C++ (C++17+) |
| Graphics API   | Vulkan 1.3          |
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
