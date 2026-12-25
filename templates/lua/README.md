# MyGame

A game on [Keep](https://github.com/phmuni/keep), written in Lua: nothing to compile.

```bash
./bin/MyGame
```

- `assets/scripts/` holds the game's behavior. `game.lua` runs for the whole game; an entity's script (its Script
  component) runs for that entity: `onStart(self)`, `onUpdate(self, dt)`, `onContact(self, other, point, normal)`,
  `onContactEnd(self, other)`, `onOverlap(self, other)`, `onJointBroken(self, force, torque)`. Save a script while the game runs and it reloads, keeping each entity's state. Its
  `properties` table (speed, radius...) is what the Properties panel lets you tune, per entity.
- `player.lua` moves the player, `meteor.lua` marks where a meteor lands and blows it up there, and `game.lua` drops them,
  faster and faster, and ends the round. The camera follows the player with one call, `camera.follow(game.player,
  { ... })`; `tween.to(...)` fills the marks and fades the flashes, and `entity:run(function() ... wait(1) ... end)` gives a script
  waits.
- `assets/scenes/level.json` is the level, its sky color too (the `Sky` entity; `engine.setSkyColor(vec3(...))` changes it
  from a script). In the game, `F2` opens the editor: click to select, `W` `E` `R` `T` to move,
  rotate, scale and resize, the Properties panel to edit (and to give an entity a script), Settings to save.
  `Ctrl+P` freezes the game, plays it from there and puts the level back on Stop.
- The game starts on a main menu (Play, Options, Quit), a round lasts until a meteor hits the player, and a game over
  screen (Try again, Main menu) shows the time. `game.lua` has the whole flow.
  The screens are documents in `assets/ui` with a `.rcss` for their style: `mainMenu.rml`, `gameOver.rml`,
  `options.rml`, `controls.rml` and `loading.rml`, yours to edit (the title is in `mainMenu.rml`): double-click one in the
  editor's Assets panel for the UI Editor, or change it as text, and the running game shows it when it is saved. `ui.menu("ui/mainMenu.rml", { escape = "none" })`
  shows one, and a button with `data-event-click="action('play')"` calls `function onMenuAction(menu, name)` in
  `game.lua`. Opening a menu pauses the game under it; `open('ui/options.rml')` in a document shows another one over it
  (the Options screen is shared by the main menu and the pause menu, and opens Controls, where the player chooses the
  keys and buttons of the actions in `assets/input.json`). `ui.loadingScreen()` turns on `loading.rml`,
  which shows when an `engine.loadScene` takes more than a moment. The options of menus and of the loading screen are
  in the engine's `docs/ui.md`, under Menu documents and screens.
- `Escape` opens the pause menu while playing (`ui.pauseMenu(true)` in `game.lua`): Resume, Options (volumes, window,
  graphics, controls) and Quit. It is the file `assets/ui/pauseMenu.rml` (with `pauseMenu.rcss`): edit it to change the screens
  and the style. A button with `data-event-click="action('restart')"` calls `onMenuAction("pause", "restart")` in `game.lua`, and `ui.pauseMenu{ pause = false }` keeps the game
  running under the menu. The player's options are in `settings` (`settings.set("masterVolume", 0.5)`). The best time is kept
  between runs with `save.set` / `save.get` (see `game.lua`).
- `assets/prefabs/` has what `game.lua` copies into the level with `engine.spawn("prefabs/meteor.json", position)`: the
  meteor, the player and the burst of an impact. A prefab is an entity saved to a file, so changing `meteor.json`
  changes every meteor: its color, its light, its trail, its script's `speed` and `radius`. To do it in the editor,
  press `F2`, place it with **Add Entity**, edit it in the Properties panel and press **Apply**.
- `assets/input.json` maps keys and gamepad buttons to the actions and axes the scripts read.
- `project.json` says where the game starts: its scene, its game script and its input file. An optional `"window": { "width": 1280, "height": 720, "fullscreen": false, "renderScale": 1.0 }` sets the window and the 3D render scale. An optional `"graphics": { "msaa": 2, "fxaa": false, "taa": false, "taaSharpness": 0.5, "fsr": false, "fsrSharpness": 0.2 }` sets antialiasing (MSAA 0, 2, 4 or 8, FXAA, TAA) and FSR upscaling (used when the render scale is below 1 and TAA is off; with TAA on, TAA upscales by itself), `"dynamicResolution": true, "targetFps": 60, "minRenderScale": 0.6` lowers the render scale while the GPU cannot keep up, and `"ssao": true, "ssaoQuality": "medium", "ssaoMethod": "ssao"` the ambient occlusion (`"low"`, `"medium"` or `"high"`; `"ssao"` or `"gtao"`), and `"volumetricFog": "medium"` how finely volumetric fog is drawn (or `"off"`, `"low"`, `"high"`); `"ssrQuality": "medium", "ssrHalfResolution": true` set how finely the reflections of the scenes that have them are traced.
- `bin/` is the engine's Lua runner, named after the game. The launcher's **Export** makes the game to give to
  players.

Script errors show on screen with their file and line, and the game keeps running.

Install the **Lua** extension (`sumneko.lua`; VS Code offers it when you open the folder) for autocomplete and type
hints on the engine's API in your scripts: `.luarc.json` and `types/engine.lua` set it up.
