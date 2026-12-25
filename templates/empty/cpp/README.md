# MyGame

An empty game on [Keep](https://github.com/phmuni/keep), in C++ and Lua.

```bash
cmake -B build && cmake --build build --config Release -j 8   # Release; add -DCMAKE_BUILD_TYPE=Debug to debug
./bin/MyGame
```

- `project.json` says where the game starts: its scene, game script and input file, and optionally its window, graphics
  and collision layers. `main` reads it, so none of it is repeated in C++.
- `src/main.cpp` is the C++ side, with `setup` and `update` ready to fill in; every `.cpp` in `src/` is built. It can
  hand functions to the scripts through `engine.scripts().lua()` (`hello()` is one).
- `assets/scripts/game.lua` is the Lua side, with `onStart` and `onUpdate` ready to fill in. Scripts reload when
  saved, without a rebuild. An entity's script (its Script component in the editor) gets `onStart(self)`,
  `onUpdate(self, dt)`, `onContact` and `onOverlap`. For a game in C++ alone, take `"script"` out of `project.json`.
- `assets/scenes/level.json` is the level: a light, a sky and a floor. The camera is in `assets/game.json`, which stays
  when the scene changes. In the game, `F2` opens the editor, `Ctrl+P` plays and stops.
- `assets/ui/pauseMenu.rml` and `pauseMenu.rcss` are the engine's pause menu (Resume, Options, Quit), there to edit. It is
  off until `game.lua` calls `ui.pauseMenu(true)` (a line is there to uncomment): then `Escape` opens it.
- `assets/input.json` maps keys and gamepad buttons to the actions and axes.
- `bin/` is where it builds. The launcher's **Export** makes the game to give to players.

Install the **Lua** extension (`sumneko.lua`; VS Code offers it when you open the folder) for autocomplete and type
hints on the engine's API in your scripts: `.luarc.json` and `types/engine.lua` set it up.
