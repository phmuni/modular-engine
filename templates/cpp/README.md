# MyGame

A game on [Keep](https://github.com/phmuni/keep), in C++ and Lua.

```bash
cmake -B build && cmake --build build --config Release -j 8   # Release; add -DCMAKE_BUILD_TYPE=Debug to debug
./bin/MyGame
```

- `project.json` says where the game starts: its scene, its game script and its input file, and optionally its window,
  graphics and collision layers. `main` reads it (`runProject`), so none of it is repeated in C++ and changing it needs
  no rebuild.
- `src/` is the C++ side, built from every `.cpp` in it. `src/main.cpp` moves the player: `Player`, a component of the
  game's own that `setup` registers, holds its speed, and `update` loops over every entity that has one.
- `assets/scripts/` is the Lua side. Scripts reload when saved, without a rebuild. `game.lua` runs for the whole game
  (the menus, the clock, the meteors); `player.lua` and `meteor.lua` run for their entity (`onStart`, `onUpdate`,
  `onContact`, `onOverlap`).
- The two meet in the player: the same entity has the C++ component and a script, and `player.lua` calls `flare(0.8)`, a
  C++ function `setup` hands to the scripts through `engine.scripts().lua()` (with sol2). Both sides use the same API:
  the entity handle in C++ (`player.move(...)`) is the `Entity` scripts get, and paths are relative to `assets/` in both.
- `assets/game.json` is the Game layer, what stays when the scene changes: the camera.
  `assets/scenes/level.json` is the level, its sky color (the `Sky` entity) included. `F2` in the game opens the editor,
  `Ctrl+P` plays and stops.
- `assets/prefabs/` has what `game.lua` copies into the level with `engine.spawn("prefabs/meteor.json", position)`: the
  meteor, the player and the burst of an impact. A prefab is an entity saved to a file, so changing `meteor.json`
  changes every meteor: its color, its light, its trail, its script's `speed` and `radius`. To do it in the editor,
  press `F2`, place it with **Add Entity**, edit it in the Properties panel and press **Apply**.
- The game starts on a main menu (Play, Options, Quit), a round lasts until a meteor hits the player, and a game over
  screen (Try again, Main menu) shows the time. `game.lua` has the flow (`ui.menu`, `onMenuAction`), and the screens are documents in
  `assets/ui` with a `.rcss` for their style, yours to edit. `Escape` opens the pause menu while playing. The engine's
  `docs/ui.md`, under Menu documents and screens, has the options.
- `assets/input.json` maps keys and gamepad buttons to the actions and axes.
- `bin/` is where it builds. The launcher's **Export** makes the game to give to players.

Install the **Lua** extension (`sumneko.lua`; VS Code offers it when you open the folder) for autocomplete and type
hints on the engine's API in your scripts: `.luarc.json` and `types/engine.lua` set it up.
