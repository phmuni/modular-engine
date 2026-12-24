# Projects

Creating, building and exporting a game, and working on it with an AI assistant. Part of the [documentation](README.md).

## Creating a game

A game is its own project, in one of three kinds:

| Kind | The game's code | Build |
| --- | --- | --- |
| **Lua** | Scripts in `assets/scripts/` | None: the engine's prebuilt runner plays it, and scripts reload when saved |
| **C++** | `src/*.cpp`, against the engine as a library | CMake |
| **C++ + Lua** | Both: C++ hands functions to the scripts | CMake for the C++; scripts reload when saved |

The **launcher** creates, builds and opens them. Build the engine once, then open it:

```bash
cmake -B build && cmake --build build --config Release -j 8
./bin/launcher/launcher
```

**New project** asks for a name, a folder, the kind and what to start from (the example game or an empty project); each project in the list then has **Open** (the editor, with
the game stopped until Play; a C++ project builds what changed first), **Build**, **Export**, **Update engine**, **VS Code** and **Folder**. From a terminal, the same:

```bash
./bin/launcher/launcher --create ~/Games/Asteroids lua     # or cpp, mixed
python3 tools/new_game.py ~/Games/Asteroids --type lua     # the same, in Python (asks the kind when left out)
./bin/launcher/launcher --create ~/Games/Asteroids lua --empty   # an empty project (new_game.py has --empty too)
```

By default each kind starts as the same small game (walk, jump, push the crates, collect coins: [`templates/`](../templates)),
whose level is a scene file you edit in the game with `F2`. An **empty project** (`--empty`) is the same kind without
the game: a level with a camera, a light, a sky and a floor, a game script or `main.cpp` with the lifecycle functions
stubbed and commented, `project.json`, the input bindings, the Lua types and VS Code settings, and the pause menu's
files (`assets/ui/pauseMenu.rml`, off until the code calls `ui.pauseMenu(true)`). It builds, runs and opens in the
editor. It is made from the example template's files listed in [`templates/empty/keep.txt`](../templates/empty/keep.txt)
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

**Update engine** (a button per project, or `./bin/launcher/launcher --update ~/Games/Asteroids`) brings a project made
with an older engine to the launcher's. A Lua project gets the new runner, SDL's library and `engine-assets` in `bin/`
and the API's definitions in `types/` (in a checkout the runner is built first); a C++ one has its `CMakeLists.txt`
pointed at this checkout (from a package, it keeps the engine it had) and is built again. Your `assets/`, `src/`,
`project.json` and documents are never written. Close the game first: Windows does not replace a program that is running.

On Windows, `--config Release` matters: Visual Studio's build folders hold every configuration, and `cmake --build`
without it makes a Debug one, which runs many times slower. The launcher always asks for Release. A game opened from the
launcher has no console window; to read its log, start it from a terminal (`bin\Asteroids.exe --edit`).

**Without a compiler**: `python3 tools/package_engine.py` builds the launcher and runner in Release and gathers
`dist/keep-<platform>/` (`bin/launcher`, `bin/runner`, `bin/runner-player`, `templates`, `examples/assets`, `docs`, the
README, the LICENSE and `THIRD_PARTY_LICENSES.txt`). Whoever gets
that folder creates, plays and exports Lua projects with its launcher, with no toolchain and no sources. A C++ project
made from it has an empty `KEEP_DIR`, so it downloads the engine from GitHub when built.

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
