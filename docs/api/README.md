<!-- Written by tools/generate_api_docs.py from the pages beside it: edit the comments there, not this file. -->

# API reference

The game API in Lua and in C++. Both are the same code: a Lua function converts its arguments and calls the C++ method. New here? Start with the [guide](../README.md).

## Lua

| | |
| --- | --- |
| [Script callbacks](lua/script-callbacks.md) | The functions the engine calls in a script |
| [vec3](lua/vec3.md) | Vectors: positions, rotations, colors |
| [Components](lua/components.md) | The component handles an entity gives (`self.light`, `self.particles`...) |
| [Entity](lua/entity.md) | One entity: `self`, `other`, and what `engine.find` returns |
| [engine](lua/engine.md) | Entities, scenes, the window, sky, fog and graphics |
| [streaming](lua/streaming.md) | Worlds loaded by distance |
| [game](lua/game.md) | The table every script shares |
| [camera](lua/camera.md) | Follow, lock-on, shake |
| [time](lua/time.md) | Timers, pause, slow motion |
| [tween](lua/tween.md) | Values animated over time |
| [input](lua/input.md) | Actions, keys, mouse, gamepads |
| [physics](lua/physics.md) | Rays, overlaps, gravity, collision layers |
| [nav](lua/nav.md) | The walkable map and paths |
| [sound](lua/sound.md) | Effects and music |
| [save](lua/save.md) | Saved values and slots |
| [settings](lua/settings.md) | The player's options |
| [ui](lua/ui.md) | Documents, menus, the HUD |

## C++

| | |
| --- | --- |
| [App](cpp/App.md) | The game's own class: what the engine calls |
| [Project](cpp/Project.md) | `project.json` as C++ sees it, and `runProject`, a game's `main` |
| [Engine](cpp/Engine.md) | Start-up, scenes, entities and components, and the way to everything below |
| [GameEntity](cpp/GameEntity.md) | One entity: transform, looks, physics, animation, combat (Lua: `Entity`) |
| [GameCamera](cpp/GameCamera.md) | `engine.camera()`: follow, lock-on, shake |
| [GameGraphics](cpp/GameGraphics.md) | `engine.graphics()`: sky, fog, antialiasing, render scale |
| [GameInput](cpp/GameInput.md) | `engine.input()`: keys, mouse, gamepads, actions |
| [GameNavigation](cpp/GameNavigation.md) | `engine.navigation()`: the walkable map and paths |
| [GamePhysics](cpp/GamePhysics.md) | `engine.physics()`: rays, contacts, gravity, collision layers |
| [GameSave](cpp/GameSave.md) | `engine.save()`: saved values and slots |
| [GameSound](cpp/GameSound.md) | `engine.sound()`: effects and music |
| [GameStreaming](cpp/GameStreaming.md) | `engine.streaming()`: worlds loaded by distance |
| [GameTime](cpp/GameTime.md) | `engine.time()`: timers, pause, slow motion |
| [GameTween](cpp/GameTween.md) | `engine.tween()`: values animated over time |
| [GameUI](cpp/GameUI.md) | `engine.ui()`: documents, menus, the HUD |
| [PlayerSettings](cpp/PlayerSettings.md) | `engine.settings()`: the player's options |
| [Components](cpp/components.md) | The values of each component, also in scene files |
