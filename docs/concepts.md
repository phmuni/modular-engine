# How a game is put together

## The project

```
Dodge/
  project.json      where a Lua game starts: scene, game script, input file
  src/              a C++ game's code
  assets/
    game.json       the Game layer: what stays when the scene changes (camera, player, HUD)
    scenes/         levels
    prefabs/        entities saved to a file, to copy into a scene
    scripts/        Lua
    ui/             screens and HUD
    input.json      actions and axes, mapped to keys, mouse and gamepad
  bin/              the program and the engine's own files; do not edit
```

Paths in code and data are relative to `assets/`: `"scenes/level.json"`.

## Entities and components

An entity is a name with components: a `Transform` places it, a `Model` draws it, a `RigidBody` makes it physical, a
`Script` gives it behavior. The [components page](api/cpp/components.md) lists them all. Three ways to make one:

| | Use it for |
| --- | --- |
| In the editor, saved in a scene | What is always in the level |
| `engine.spawn("prefabs/coin.json", position)` | Many copies of something you edit once |
| `engine.create("Rock", { ... })` | Something simple, built in code |

One unit is a meter, y is up, and angles are in degrees. An entity faces -Z when it is not rotated.

## Scenes and layers

- `engine.loadScene` replaces the level, and the models load first while the current scene keeps running.
- `engine.loadSceneAdditive` opens one more beside it.
- **The Game layer** (`assets/game.json`) stays through all of that.
- For a world too big to hold at once, [streaming](../README.md#streaming) loads areas by distance.

## Scripts

The **game script** (`assets/scripts/game.lua`) runs for the whole game. An **entity's script** runs for that entity, and
gets it as `self`.

- Fields you set on `self` belong to that entity. The `game` table is shared by every script.
- What an entity's script opens (a document, music, a timer) goes away with the entity. What the game script opens stays.
- An error shows on screen with its file and line, and the game goes on. One in a callback such as `onUpdate` stops that
  script until you save it again; one in a timer or a coroutine is only reported.

In C++ the same roles are your `App` class and your components.
[One API for C++ and Lua](../README.md#one-api-for-c-and-lua) puts the two side by side.

## Physics bodies and collision boxes

They are two different things, with their own rays and callbacks:

| | Physics body | Collision box |
| --- | --- | --- |
| Component | `RigidBody`, `CharacterController` | `Collision` |
| What it does | Falls, blocks, pushes | Only tells you that two boxes overlap |
| Good for | Floors, walls, crates, characters | Pick-ups, simple bullets, triggers |
| Lua callback | `onContact`, `onContactEnd` | `onOverlap` |
| Ray | `physics.raycast` | `physics.raycastBoxes` |

[Collision layers](../README.md#collision-layers) say which bodies hit which.

## What is saved

- **Scenes** are what you save in the editor. What the game creates while it runs is not saved in them.
- **`save.set` and `save.get`** keep values for the whole game: a record, an option.
- **Slots** (`save.useSlot`) are one playthrough each: their own values, and which entities are gone.
  See [Saved data](../README.md#saved-data).

## Checking a change without playing

```bash
./bin/Dodge --deterministic --script check.lua --screenshot shot.bmp 5
```

Every run is the same (fixed frames, seeded randomness), `check.lua` can drive the game with `input.simulateKey`, and the
picture is taken after five seconds.
