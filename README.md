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
[![CMake](https://img.shields.io/badge/CMake-3.19%2B-064F8C?logo=cmake)](https://cmake.org/)
[![Vulkan](https://img.shields.io/badge/Vulkan-1.3-A41E22?logo=vulkan)](https://www.vulkan.org/)

Shape your world in the editor, bring it to life in Lua or C++, and export a game of your own.<br/>
Rendering, physics, animation, audio, navigation and UI come in the box. Open source, under the MIT License.

[Features](#features) · [Getting started](#getting-started) · [Examples](#examples) · [Documentation](#documentation) · [Architecture](#architecture) · [Contributing](#contributing)

<br/>

<img src="docs/images/black-hole.png" alt="Black hole example: a lensed particle accretion disk" width="100%"/>

<sub>The black hole example: 86k particles on Keplerian orbits, bent by a point-mass gravitational lens.</sub>

</div>

---

<a id="features"></a>

## Features

| | |
| --- | --- |
| **Modern rendering** | Clustered forward renderer on Vulkan 1.3, with PBR materials, HDR and bloom, cascaded shadows, baked lighting, volumetric fog and screen-space reflections. [Lighting](docs/lighting.md) · [Materials](docs/materials.md) |
| **A full editor** | Edit the scene in place, press Play, and Stop puts everything back. Gizmos, linked prefabs, undo, an asset browser and a shader graph. [The editor](docs/editor.md) |
| **Lua and C++** | One API for both: scripts that reload when saved, native code where it counts, or a mix of the two. [Lua](docs/scripting.md) · [C++](docs/cpp.md) |
| **Physics and navigation** | Jolt bodies, joints and a character controller; navigation meshes built from the physics world with Recast. [Physics](docs/physics.md) · [Navigation](docs/navigation.md) |
| **Animation and combat** | State machines, layers, root motion, foot IK, ragdolls, spring bones, hitboxes and lock-on. [Animation](docs/animation.md) · [Characters](docs/characters.md) |
| **Large worlds** | Terrain, areas streamed in the background, automatic levels of detail, impostors and occlusion culling. [Large worlds](docs/large-worlds.md) · [Streaming](docs/scenes.md#streaming) |
| **Audio, UI and saves** | 3D sound with reverb and occlusion, menus and HUD in HTML/CSS-like documents, and save slots. [Audio](docs/audio.md) · [UI](docs/ui.md) · [Saves](docs/saving.md) |
| **From project to player** | A launcher that creates, builds and exports your game. [Projects](docs/projects.md) |

---

<a id="installation"></a>

## Getting started

### Prerequisites

- **Git**, **CMake 3.19+** and a **C++17 compiler**
- A graphics card and driver with **Vulkan 1.3**
  - **Windows and Linux:** any from about 2018 on, with an up-to-date driver
  - **macOS:** Apple Silicon, macOS 26 or newer, and the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac) to build ([details](docs/development.md#the-gpu-layer)). Players install nothing

### Build

```bash
git clone https://github.com/phmuni/keep.git
cd keep
cmake -S . -B build
cmake --build build --config Release -j 8
```

The first build downloads the dependencies, so it needs internet and takes several minutes.

### Make a game

```bash
./bin/launcher/launcher
```

The launcher creates a project in Lua, or with C++ too, opens it in the editor and exports it. A script is as small as this
one, which turns the entity it is on:

```lua
properties = { speed = 90 }          -- degrees per second, tunable in the editor

function onUpdate(self, dt)
  local rotation = self.rotation
  rotation.y = rotation.y + self.speed * dt
  self.rotation = rotation
end
```

**Next:** follow the [getting started guide](docs/getting-started.md), then make a first game [in Lua](docs/first-game-lua.md)
or [in C++](docs/first-game-cpp.md).

---

<a id="examples"></a>

## Examples

<div align="center">

<img src="docs/images/space-aliens.png" alt="Space Aliens example: a ship facing rows of invaders" width="80%"/>

<sub>Space Aliens, a small game written in Lua.</sub>

</div>

```bash
./bin/engine                          # Space Aliens, in the editor: Ctrl+P plays (or start with --play)
./bin/engine blackhole                # the black hole above
./bin/engine stress                   # 2500 lit, shadowed boxes
./bin/engine view path/to/model.glb   # any OBJ or glTF/GLB model
./bin/engine scene [file.json]        # browse scene files with [ and ]
```

`F2` shows and hides the editor. The other keys are in [Examples and controls](docs/examples.md).

---

<a id="documentation"></a>

## Documentation

| | |
| --- | --- |
| **Learn** | [Getting started](docs/getting-started.md) · [How a game is put together](docs/concepts.md) |
| **Look up** | [All guides, by subject](docs/README.md) · [API reference](docs/api/README.md) for Lua and C++ |
| **Work on the engine** | [Tests, benchmarks and profiling](docs/development.md) |

---

<a id="architecture"></a>

## Architecture

Keep is an **Entity-Component-System** engine: components hold the data, systems hold the logic, and an entity is whatever
components you give it. Any plain struct works as a component.

```
src/
├── foundation/    # ECS, config, logger, profiler, worker threads
├── components/    # Component definitions and their JSON form
├── rendering/     # Renderer, meshes, materials, textures
├── systems/       # Animation, audio, physics, render, scene, UI
├── gpu/           # The Vulkan layer
├── engine/        # The API games use
├── scripting/     # Lua scripts and bindings
├── editor/        # The editor
└── mcp/           # MCP server, for AI assistants
```

**Built with** Vulkan, SDL3, Jolt, Recast and Detour, Lua and sol2, RmlUi, Dear ImGui, miniaudio, GLM, tinygltf and
meshoptimizer.

---

<a id="contributing"></a>

## Contributing

Contributions are welcome! Fork the repository, work on a branch (`feature/my-feature`), write descriptive commits
(`feat: add my feature`) and open a pull request. [Working on the engine](docs/development.md) shows how to run the tests.

Open tasks and planned features are in [Issues](https://github.com/phmuni/keep/issues) and
[Projects](https://github.com/phmuni/keep/projects).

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
