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
  game's own that `setup` registers, holds its speeds, and `update` loops over every entity that has one.
- `assets/scripts/` is the Lua side. Scripts reload when saved, without a rebuild. `game.lua` runs for the whole game
  (the menus, the clock, the score); `player.lua` and `coin.lua` run for their entity (`onStart`, `onUpdate`,
  `onContact`, `onOverlap`).
- The two meet in the player: the same entity has the C++ component and a script, and `player.lua` calls `glow(0.5)`, a
  C++ function `setup` hands to the scripts through `engine.scripts().lua()` (with sol2). Both sides use the same API:
  the entity handle in C++ (`player.move(...)`) is the `Entity` scripts get, and paths are relative to `assets/` in both.
- `assets/game.json` is the Game layer, what stays when the scene changes: the camera and the player.
  `assets/scenes/level.json` is the level, its sky color (the `Sky` entity) included. `F2` in the game opens the editor,
  `Ctrl+P` plays and stops.
- `assets/prefabs/coin.json` is the coin: a prefab, an entity saved to a file, that `game.lua` copies into the level
  with `engine.spawn("prefabs/coin.json", position)`. To change every coin, run the game, press `F2`, click a coin,
  edit it in the Properties panel (color, size, its script's `spin` and `bob`...) and press **Save as prefab**
  (set the path to `../assets/prefabs/coin.json` first: it suggests the entity's name). The next coins use it.
- The game starts on a main menu (Play, Options, Quit), a round lasts thirty seconds, and a game over screen (Try
  again, Main menu) ends it. `game.lua` has the flow (`ui.menu`, `onMenuAction`), and the screens are documents in
  `assets/ui` with a `.rcss` for their style, yours to edit. `Escape` opens the pause menu while playing. The engine's
  `docs/ui.md`, under Menu documents and screens, has the options.
- `assets/input.json` maps keys and gamepad buttons to the actions and axes.
- `bin/` is where it builds. The launcher's **Export** makes the game to give to players.

Install the **Lua** extension (`sumneko.lua`; VS Code offers it when you open the folder) for autocomplete and type
hints on the engine's API in your scripts: `.luarc.json` and `types/engine.lua` set it up.
