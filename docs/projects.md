# Projects

Creating, building and exporting a game, and working on it with an AI assistant. Part of the [documentation](README.md).

- [What a project is](#what-a-project-is)
- [Creating a game](#creating-a-game)
- [Adding C++ to a project](#adding-c-to-a-project)
- [Exporting, updating and building](#exporting-updating-and-building)
- [AI assistants and MCP](#ai-assistants-and-mcp)

## What a project is

Every game is the same project, a folder of its own:

```
Asteroids/
  project.json      where the game starts and how it is set up
  assets/           scenes, scripts, models, screens
  types/            the Lua API's definitions, for the editor (generated)
  bin/              the program and the engine's own files (generated)
  src/              C++ code       } only in a project
  CMakeLists.txt    how it builds  } with C++ too
```

A project is written in Lua, and can have a C++ side:

| | The game's code | Build |
| --- | --- | --- |
| **Lua** | Scripts in `assets/scripts/` | None: `bin/` has the engine's prebuilt runner, and scripts reload when saved |
| **C++ + Lua** | The same, and `src/*.cpp` | CMake for the C++; scripts still reload when saved |

C++ is something a project has on top, not another kind of project: `project.json`, the scenes and the scripts are the
same in both, and it [can be added later](#adding-c-to-a-project). A game in C++ alone is one whose `project.json` names
no `"script"`.

**`project.json`** says where the game starts. Paths in it are relative to `assets/`, and all of it is optional:

| Key | What it is |
| --- | --- |
| `"name"` | The window's title, the program's name in `bin/`, and the folder the [saved data](saving.md) is kept in |
| `"game"` | The [Game layer](scenes.md): what stays when the scene changes (camera, player, HUD) |
| `"scene"` | The first scene |
| `"script"` | The game script, started once the first scene is in |
| `"input"` | The [actions and axes](input.md) |
| `"layers"` | The [collision layers](physics.md) |
| `"window"` | [Size, fullscreen and render scale](display.md#window-and-render-resolution) |
| `"graphics"` | [Antialiasing, upscaling](display.md#antialiasing-and-upscaling), ambient occlusion, reflections and fog |
| `"developerTools"` | `false` turns off the editor, the debug keys and the command line options |

The program reads it with [`runProject`](../src/engine/project.h), which is all of the Lua runner and all of a C++
game's `main`:

```cpp
#include "engine/project.h"

class Asteroids : public App {
  void setup(Engine &engine) override { /* register components, hand functions to the scripts */ }
  void update(Engine &engine, float deltaTime) override { /* every frame */ }
};

int main(int argc, char **argv) { return runProject<Asteroids>(argc, argv); }
```

The order at the start: the window, the layers and the input bindings, then the class's `setup`, then the Game layer and
the scene; once the scene is in, `onSceneLoaded`, then the game script. The script starts once and goes on through
scene changes, while `onSceneLoaded` is called after each. What `setup` changes wins over `project.json`.

## Creating a game

The **launcher** creates, builds and opens projects. Build the engine once, then open it:

```bash
cmake -B build && cmake --build build --config Release -j 8
./bin/launcher/launcher
```

**New project** asks for a name, a folder, the code (Lua, or C++ + Lua) and what to start from (an example game or an
empty project). Each project in the list then has **Open** (the editor, with the game stopped until Play; one with C++
builds what changed first), **Build** (with C++), **Export** and **VS Code**, and under **...**: **Add C++**, **Update
engine**, **Open folder** and **Remove from list**. From a terminal, the same:

```bash
./bin/launcher/launcher --create ~/Games/Asteroids lua           # or cpp, for C++ + Lua
./bin/launcher/launcher --create ~/Games/Asteroids lua --empty   # an empty project
./bin/launcher/launcher --create ~/Games/Asteroids lua --example aliens   # or knight, dodge (the default)
python3 tools/new_game.py ~/Games/Asteroids lua                  # the same as --create, building the launcher if needed
```

The first example is Dodge, the game of the [first-game guide](first-game-lua.md) with a main menu, options and a game
over screen: meteors fall on an arena, and you last as long as you can. Its level is a scene file you edit in the game
with `F2`. An **empty project** has a light, a sky and a floor, a camera in the Game layer, a game script with
its functions stubbed, the input bindings and the pause menu's files (`assets/ui/pauseMenu.rml`, off until the code
calls `ui.pauseMenu(true)`).

The files come from [`templates/`](../templates), one layer over the other:

| Layer | Goes in |
| --- | --- |
| `templates/lua` | The example game. An empty project takes only what [`empty/keep.txt`](../templates/empty/keep.txt) lists, with `templates/empty/lua` over it |
| `templates/common` | Every project: `types/`, and the settings of the editors and AI assistants |
| `templates/cpp` | A project with C++. An empty one, or one that gets its C++ later, has the `src/` of `templates/empty/cpp` |

`CMakeLists.txt` points at this checkout (`KEEP_DIR`; left empty, the engine is downloaded from GitHub) and builds
`src/*.cpp` with `keep_add_project()`, which takes the program's name from `project.json`. Either way `bin/` holds `bin/engine-assets` (the engine's shaders, fonts and basic
models) and SDL's library, asset paths are written relative to `assets/` (`"prefabs/meteor.json"`, in C++ and Lua alike),
and the folder is the whole game, runnable from anywhere. Every game gets `--edit` (open in the editor),
`--screenshot`, `--benchmark`, `--deterministic` and `--save-scene` on its command line.

## Adding C++ to a project

**... > Add C++** in the launcher, or:

```bash
./bin/launcher/launcher --add-cpp ~/Games/Asteroids
```

It adds `src/main.cpp`, with an empty `App`, and `CMakeLists.txt`; the launcher then builds it. The scripts, the scenes,
the assets and `project.json` stay as they are, so the game plays as before, now from a program of its own. Two files
follow: `.gitignore` also leaves out `build/` and `bin/`, and `AGENTS.md` becomes the one for C++, unless you changed it.

It needs CMake (3.19 or newer) and a compiler, a `project.json` whose name is letters, digits and `_` (it names the C++
class), and no `src/` in the folder yet. When something stops it, the project is left as it was. If the build fails, the files stay: fix the code and press **Build**. To go back to Lua alone,
delete `src/` and `CMakeLists.txt` and run **Update engine**, which puts the runner back in `bin/`.

**A C++ game with a `main` of its own**, from before projects with C++ had a `project.json`, is moved by hand:

1. Write its `project.json`: the `"name"`, and the Game layer, scene, script, input file and window it set up in code.
   The name is the saves' folder: with another than `setGameName` had, the players' saves are not found.
2. In `setup`, take out what the file says now: `setWindowTitle`, `setGameName`, `loadBindings`, `loadGameLayer`,
   `loadScene`, and `runGameScript` in `onSceneLoaded`.
3. Move the `registerComponent` calls from `main` to the start of `setup`.
4. Replace `main` with `int main(int argc, char **argv) { return runProject<MyGame>(argc, argv); }` and include
   `engine/project.h`.
5. In `CMakeLists.txt`, replace `keep_add_game(...)` and the list of sources with `keep_add_project()`.

## Exporting, updating and building

**Export** (a button per project, or `./bin/launcher/launcher --export ~/Games/Asteroids ~/Desktop`) makes the game
to give to players: only the program, SDL's library, `engine-assets`, `project.json` and the project's `assets/`,
without sources, build folders or caches. A project with C++ is built in Release first, in its own `build-release/`, so
your Debug `build/` and `bin/` are left alone. A Lua project gets the engine's player runner, `bin/runner-player`
(in a checkout, Export builds it first when the engine changed). An export replaces an earlier one in the same place, and
nothing else: it refuses to write over the project or a folder that is not an exported game.

An exported game is the one players get, with nothing of the developer's:

- No editor (`F2`) and none of the engine's other keys (`F5` stats, `F12` screenshot...): only those the game binds.
- No script error banner, and a log with warnings and errors alone, not what scripts `print`.
- No question about unsaved changes when it closes.
- Scripts are not loaded again when their files change.
- No engine options on its command line (`--script`, `--benchmark`, `--edit`...): they are all left to the game.
- No function names in the program, nor paths of the computer that built it. Hidden files in `assets/` stay out.
- On Windows, no console window.

A game with C++ is built with `-DKEEP_DEVELOPER_TOOLS=OFF` and a Lua one runs on `runner-player`: both are so whatever
`project.json` says (Export writes `"developerTools": false` there too). Games can do the same with their own cheats:
`engine.developerTools()` (C++ `Engine::developerTools()`) is false there. The scripts, shaders and scenes are plain
files, which players can read: leave out of `assets/` what they should not.

On macOS the result is `<Name>.app` (the program and SDL in `Contents/MacOS`, `assets/` and `project.json` in
`Contents`, `engine-assets` in `Contents/Resources`, which is where SDL says an app's files are); elsewhere a `<Name>/`
folder with `bin/` and `assets/`. The texture and mesh caches normally go in `bin/cache`; inside an `.app` they go to
`~/Library/Application Support/Keep/<Name>/cache` instead. The app is signed ad hoc, enough to run on this Mac; to give
it to others it needs your own Apple signing and notarization.

**Update engine** (under **...**, or `./bin/launcher/launcher --update ~/Games/Asteroids`) brings a project made
with an older engine to the launcher's. A Lua project gets the new runner, SDL's library and `engine-assets` in `bin/`
(in a checkout the runner is built first); one with C++ has its `CMakeLists.txt` pointed at this checkout (from a
package, it keeps the engine it had) and is built again. Both get the API's definitions in `types/`. Your `assets/`, `src/`,
`project.json` and documents are never written. Close the game first: Windows does not replace a program that is running.

On Windows, `--config Release` matters: Visual Studio's build folders hold every configuration, and `cmake --build`
without it makes a Debug one, which runs many times slower. The launcher always asks for Release. A game opened from the
launcher has no console window; to read its log, start it from a terminal (`bin\Asteroids.exe --edit`).

**Without a compiler**: `python3 tools/package_engine.py` builds the launcher and runner in Release and gathers
`dist/keep-<platform>/` (`bin/launcher`, `bin/runner`, `bin/runner-player`, `templates`, `examples/assets`, `docs`, the
README, the LICENSE and `THIRD_PARTY_LICENSES.txt`). Whoever gets
that folder creates, plays and exports Lua projects with its launcher, with no toolchain and no sources. A project with
C++ made from it has an empty `KEEP_DIR`, so it downloads the engine from GitHub when built.

Setting the `CPM_SOURCE_CACHE` environment variable to a folder shares the dependency downloads (SDL, RmlUi...)
between projects with C++.

C++ builds need CMake and a compiler. The launcher looks for `cmake` on the `PATH`, then in the usual places (Homebrew,
CMake.app, `C:\Program Files\CMake`), so it also works when opened from the Finder, which does not pass the shell's
`PATH`. If something is missing, it says what to install (macOS: `xcode-select --install`, `brew install cmake` and the
[Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac), which the engine's own build may have found already;
Windows: Visual Studio Build Tools with C++ and CMake; Linux: compiler, git and cmake from the package manager). Lua
projects need none of it.

## AI assistants and MCP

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
