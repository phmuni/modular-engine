# Examples and controls

The programs in [`examples/`](../examples/), and the keys that work in all of them. Part of the [documentation](README.md).

- [Space Aliens](#space-aliens)
- [Other examples](#other-examples)
- [Controls](#controls)
- [Screenshots and scene files from the command line](#screenshots-and-scene-files-from-the-command-line)

```bash
cd bin
./engine              # Space Aliens (a Lua game), open in the editor; --play starts it at once
./engine blackhole    # black hole
./engine stress       # 2500 lit, shadowed boxes (for benchmarking)
./engine view path/to/model.glb   # any OBJ or glTF/GLB, framed automatically
./engine scene [file.json]        # scene files in examples/assets and assets/scenes; [ and ] switch between them
```

| Space Aliens | Black Hole |
| --- | --- |
| <img src="images/space-aliens.png" alt="Space Aliens example"/> | <img src="images/black-hole.png" alt="Black hole example"/> |

## Space Aliens

In Space Aliens a chase camera follows the ship: `W` `A` `S` `D` or the arrows (or a gamepad's left stick) fly up, down and sideways, `Space` fires, `Esc` pauses, and four waves of aliens fly in from the far end into formations, shoot at the ship and dive at it.

**Space Aliens is the reference for making a game with the engine**, and it is written the way a new game is: in Lua, with no C++ of its own (`bin/engine` plays its [`project.json`](../examples/assets/games/aliens/project.json) as the Lua runner does). Everything is in [`examples/assets/games/aliens/`](../examples/assets/games/aliens/):

| File | What it shows |
| --- | --- |
| [`scene.json`](../examples/assets/games/aliens/scene.json) | The scene file: camera, sky, three directional lights, a particle starfield, the ship and the reticle (an entity with four children), and the collision layers that keep aliens and shots from hitting each other |
| [`scripts/game.lua`](../examples/assets/games/aliens/scripts/game.lua) | The game script: formations, waves as a coroutine (`engine.run`, `wait`), dives and enemy fire, score and lives, the menus (`ui.menu`, `ui.pauseMenu`, `onMenuAction`), the HUD, saved best score (`save`), sounds and music |
| [`scripts/ship.lua`](../examples/assets/games/aliens/scripts/ship.lua), [`alien.lua`](../examples/assets/games/aliens/scripts/alien.lua), [`shot.lua`](../examples/assets/games/aliens/scripts/shot.lua), [`explosion.lua`](../examples/assets/games/aliens/scripts/explosion.lua), [`camera.lua`](../examples/assets/games/aliens/scripts/camera.lua) | Entity scripts with `properties` (tunable in the editor's Properties panel), input actions and axes, tweens (`tween.value` flies an alien into its slot), collision events (`onOverlap`), ray tests against collision boxes (`physics.raycastBoxes`) and `camera.lookAt` (with an `up` that banks the chase camera with the ship) |
| [`prefabs/`](../examples/assets/games/aliens/prefabs/) | The alien, the two kinds of shot and the explosion (one prefab for every color and size: its emitter is set from Lua and burst), spawned with `engine.spawn` |
| [`ui/`](../examples/assets/games/aliens/ui/) | The HUD (a data model made with `ui.model`: `{{ score }}`, `data-class-*`) and the main menu, pause menu, Options and game over documents, built on the generic menu data model |
| [`input.json`](../examples/assets/games/aliens/input.json) | The actions and axes, for keys and a gamepad |

[`tools/smoke/aliens.lua`](../tools/smoke/aliens.lua) plays it from the main menu to the game over screen, and [`tests/lua/aliens.lua`](../tests/lua/aliens.lua) tests its rules.

## Other examples

In the black hole example and the model viewer the camera orbits on its own: `←` `→` orbit, `↑` `↓` change the elevation and `W` `S` zoom.

## Controls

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
| Hold the right mouse button in the view | Editor camera, while editing (**Edit**): the mouse looks, `W` `A` `S` `D` fly (`Q` up, `E` or `Ctrl` down, `Shift` faster, the wheel changes the speed). The cursor stays where the button went down. The game gets none of it, and `W` `E` `R` `T` keep their gizmo meaning off the button. With the free camera on (Settings) it works in any mode |
| `W` `A` `S` `D`, `Q` up, `E` down, `Shift` faster + mouse | Free camera with the cursor locked (`Right Alt`), when it is on in Settings or while editing |
| `Tab` | Editor: hide or show every panel; the editor stays on (selecting, the gizmo, the camera). Settings > Interface has the UI scale (75 % to 200 %, automatic from the display by default, kept in `imgui.ini`) |
| Left click in the scene | Editor: select the model under the cursor (empty space clears the selection; debug UI shown, cursor unlocked) |
| `Ctrl` + `P` | Editor: freeze the game to edit the scene, Play from there, Stop to put the scene back (also the bar at the top) |
| `Ctrl` + `Z` / `Ctrl` + `Shift` + `Z` or `Ctrl` + `Y` | Editor: undo / redo the last scene edit (also the Undo and Redo buttons in the bar at the top) |
| `W` / `E` / `R` / `T` | Editor gizmo on the selected entity: move / rotate / scale / resize (cursor unlocked; `Ctrl` snaps; **Resize** puts a handle on each face, and dragging one moves that face alone; **Solid** in the Properties panel stops it where its triangles touch another model's, and it slides along; **Align to surface** makes the move gizmo place it on the surface under the cursor, tilted to its slope) |

## Screenshots and scene files from the command line

To save a frame without a window manager screenshot, pass `--screenshot <file.bmp> [seconds]`; the engine waits that long (3 seconds by default), saves the frame and exits:

```bash
./bin/engine blackhole --screenshot black-hole.bmp 4
```

To turn what an example builds into a scene file, pass `--save-scene <file.json> [seconds]`; the engine runs that long (0 by default), saves and exits:

```bash
./bin/engine blackhole --save-scene ../examples/assets/scenes/black_hole.json 0.5
```
