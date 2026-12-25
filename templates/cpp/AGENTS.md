# MyGame: instructions for AI coding assistants

A game on Keep (C++17 engine: Vulkan, Jolt physics, RmlUi screens), written in **C++ and Lua 5.4**: C++ for
what is built, Lua scripts for what reloads while the game runs. Read this file before changing the project.

## Where things are

- `project.json`: where the game starts. `"scene"` (the first scene), `"script"` (the game script), `"game"` (the Game
  layer, a scene that stays loaded across `engine.loadScene`), `"input"` (key bindings), optional `"layers"`,
  `"window"` and `"graphics"`. C++ does not repeat any of it: `runProject` in `main` reads it.
- `src/*.cpp`: the C++ side. Every `.cpp` in `src/` is built (`CMakeLists.txt` globs them). `src/main.cpp` has the
  `App` subclass: `setup(engine)` once, before the scenes load (register components, hand functions to the scripts),
  `update(engine, deltaTime)` every frame, `onSceneLoaded(engine, path)` after a scene arrives, before the game script
  starts, and `onPlayStopped(engine)` after the editor's Stop.
- The engine: the checkout named by `KEEP_DIR` in `CMakeLists.txt` (or downloaded from GitHub when it is
  empty). Its headers are **the API reference**; read them instead of guessing:
  - `src/engine/engine.h`: `Engine` (create, find, spawn, scenes, physics queries, screenshots...)
  - `src/engine/gameEntity.h`: `GameEntity`, the entity handle (`position`, `move`, `setColor`, `destroy`...),
    and `EntityDesc` for `engine.create(name, desc)`
  - `src/engine/gameUI.h`, `gameCamera.h`, `gameTime.h`, `gameTween.h`, `playerSettings.h`: `engine.ui()`,
    `engine.camera()`, `engine.time()`, `engine.tween()`, `engine.settings()`
  - `src/engine/app.h`: `App`, the callbacks a game overrides; `src/engine/project.h`: `project.json` and `runProject`
  Do not edit the engine from this project.
- `assets/`: the game's files. All paths in code and data are **relative to `assets/`**: `"prefabs/meteor.json"`,
  `"ui/hud.rml"`.
  - `assets/scenes/*.json`: levels (`"format": "keep-scene"`): entities, each with a name and components.
  - `assets/prefabs/*.json`: entities saved to a file, copied in with `engine.spawn("prefabs/x.json", position)`. A
    game component registered in `setup` keeps its fields in them.
  - `assets/ui/*.rml` + `*.rcss`: screens and HUD (RmlUi: HTML-like markup and CSS). The editor's UI Editor edits these
    same files, and a running game reads them again when they are saved.
  - `assets/input.json`: actions and axes ("moveX") mapped to keys, mouse and gamepad.
  - Files the editor makes and reads: `assets/materials/*.mat.json`, `*.shadergraph.json` and `*.glsl` (custom surface
    shaders), `assets/animators/*.json` (animation state machines), `assets/ai/*.behavior.json` (behavior trees: what a
    character does and when; its script's `behavior` table, or `engine.registerAction`, has the actions they call).
- `assets/scripts/*.lua`: the Lua side. The game script (`game.lua`) runs for the whole game; an entity's script (its
  `Script` component) runs for that entity. Saving a script reloads it without a rebuild. C++ hands functions to the
  scripts through `engine.scripts().lua()` (sol2; see `src/main.cpp`).
- `types/engine.lua`: **the complete Lua API** (every function, field and callback, with types and notes), generated
  from the engine and kept complete by its CI. Look a name up there instead of guessing; do not edit it.
- `bin/`: where the game is built, with `bin/engine-assets` (the engine's shaders, fonts and basic models). Generated.

## Building

```bash
cmake -B build && cmake --build build --config Release -j 8
```

Always give `-j` a number: a bare `-j` starts a compiler per file and can freeze the computer. The first configure
downloads the engine's dependencies and takes minutes; later builds only rebuild what changed. The game is
`bin/MyGame`.

## How the code works

- The same API exists in Lua (the entity handle in C++ is the `Entity` Lua scripts get), so the Lua examples in the
  engine's `docs/` translate one to one.
- No `wait` in C++: sequence with `engine.time().after(seconds, fn)` and tweens' completion callbacks.
- Vectors are `glm::vec3`; angles are degrees; y is up; one unit is a meter.
- Errors and warnings go to the log (stdout), prefixed `ERR` and `WRN`.

## How the Lua scripts work

- Callbacks are optional global functions. Entity script: `onStart(self)`, `onUpdate(self, dt)`,
  `onContact(self, other, point, normal)`, `onContactEnd(self, other)`, `onOverlap(self, other)` and the others listed
  at the top of `types/engine.lua`. Game script: the same names without `self`, plus `onMenuAction(menu, name)`,
  `onSceneLoaded(path)`.
- `self` is the entity (an `Entity` handle: `self.position`, `self:destroy()`, `self:setColor(...)`...). Fields you set on
  `self` are that entity's own state. The game script's `game` table is shared by every script.
- A script's top-level `properties = { speed = 5 }` table lists tunable values: the editor shows them per entity, and
  they are set on `self` before `onStart` (`self.speed`).
- Waiting: `engine.run(function() ... wait(1) ... end)` (or `self:run(...)`, which stops when the entity goes).
  Timers: `time.after(seconds, fn)`, `time.every(...)`. Animation of values: `tween.to(...)`.
- What an entity's script opens (UI documents, music, timers, tweens) is closed when the entity goes away.
- An error in a callback is printed with its file and line (also on screen), and that script stops until the file is
  saved again; the game keeps running. Saving a script while the game runs reloads it.
- Vectors are `vec3(x, y, z)`; angles are degrees; y is up; one unit is a meter.

## Editing data files by hand

- Scenes and prefabs: copy an existing entity's shape for components you add; the editor writes every field it knows.
  Keep the `"id"` of existing entities (saves and streaming find entities by it); a new entity may leave it out.
- A value of the wrong type is refused with an error in the log: run the game and read the log after a change.
- In the game, `F2` opens the editor (select, move, edit components, save scenes and prefabs). Prefer telling the user to
  adjust visual placement there when exact positions matter.

## The open editor: MCP tools

While the user has the game open in the editor (any development run: not an exported game, not `--deterministic`), the
engine serves MCP tools at `http://127.0.0.1:<port>/mcp`, on this project's own port: the one in its `.mcp.json`
(Claude Code), `.vscode/mcp.json` (VS Code) and `.cursor/mcp.json` (Cursor), so they reach this project's editor and no
other. The log says `[MCP] Listening on ...`. With them you can work on the live game instead of only its files:

- `get_state` (play mode, open scenes and whether they are unsaved, the selection), `list_entities`, `get_entity`.
- `set_components`, `create_entity`, `delete_entity`, `select`: edits the user sees at once, each one undo step in
  the editor. They are not on disk until `scene` with `action: "save"`; ask the user before saving their scenes.
- `run_lua`: runs Lua in the game's state with the whole API (`types/engine.lua`); returns values and what it printed.
- `play_control` (play, stop, pause, resume), `screenshot` (the game view or the whole window), `get_log`.

What a test (Play) changes is thrown away by Stop. The editor does not reread a scene file you edited on disk until it
is opened again (`scene` with `action: "open"`): edit an open scene through the tools, or ask the user first. When no
engine is open, the tools are not there: use the files and the command line below.

## Checking a change: run the game yourself

Build, then run from the project folder:

```bash
./bin/MyGame --deterministic --script check.lua --screenshot shot.bmp 5
```

- `--deterministic`: fixed 1/60 s frames, seeded randomness, no sound: the same run every time.
- `--script <file.lua>`: runs a Lua file beside the game, even in a C++ game (`onStart`, `onUpdate`, `engine.run`).
  Drive the game from it: `ui.click("[data-event-click*=play]")` presses a button, `input.simulateKey("Space", true)`
  holds a key, `engine.find("Player").position` reads state. `print(...)` writes to the output and `engine.quit()` ends
  the run. Raise an `error(...)` for a failed check; print a marker line (`print("CHECK OK")`) for a passed one and
  look for it in the output, since errors do not change the exit code. The Lua API is in `types/engine.lua`.
- `--screenshot <file.bmp> [seconds]`: saves a frame after that long (3 s by default) and quits. Look at the image to
  check what the player sees.
- `--save-scene <file.json> [seconds]`: writes what the game built as a scene file, to inspect its state.
- `--benchmark [seconds]` (with `--profile`): frame-time statistics, to check performance.
- `--edit` opens in the editor with the game stopped; `--play` starts the game at once.

A window opens for each run (the engine needs a display).

## More

The engine's `docs/` folder (in its repository) explains each system in depth: scenes and streaming areas, the editor, physics,
animation, UI menus and data models, saves, materials and shaders. This project's `README.md` describes what it holds.
