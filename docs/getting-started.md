# Getting started

## 1. Build the engine

You need CMake, git and a C++17 compiler ([what to install on each system](../README.md#prerequisites)). In the
engine's folder:

```bash
cmake -B build && cmake --build build --config Release -j 8
```

The first build downloads the dependencies and takes several minutes.

## 2. Create a project

```bash
./bin/launcher/launcher
```

**New project** asks for a name, a folder, the code and what to start from. From a terminal:

```bash
./bin/launcher/launcher --create ~/Games/Dodge lua --empty
```

| Code | Choose it when |
| --- | --- |
| `lua` | You want to start fast: nothing to compile, and scripts reload when saved |
| `cpp` | You want C++ too, for your own components and systems or for the whole game; scripts are there if you want them |

Not sure? Take `lua`: [C++ can be added later](projects.md#adding-c-to-a-project), with the game as it is.

Without `--empty` the project starts as a small finished game (Dodge: meteors, menus and a best time), good for reading.

## 3. Run it

A Lua project runs at once:

```bash
cd ~/Games/Dodge && ./bin/Dodge
```

One with C++ is built first, also after each change to it:

```bash
cd ~/Games/Dodge && cmake -B build && cmake --build build --config Release -j 8 && ./bin/Dodge
```

## 4. Look around the editor

Press `F2` in the game, or start with `./bin/Dodge --edit`.

- Click an entity to select it; `W` `E` `R` move, rotate and scale it.
- **Properties** shows its components; **+ Add Component** adds one.
- `Ctrl+P` plays and stops. **Stop puts the scene back as it was at Play**, so what a test breaks is not kept.
  When you open the editor over a running game, the first `Ctrl+P` only freezes it; the next one plays.

The empty project's level is `assets/scenes/level.json`: a light, a sky and a floor. The camera is in `assets/game.json`,
which stays loaded when the scene changes.

## 5. Give it to players

```bash
./bin/launcher/launcher --export ~/Games/Dodge ~/Desktop
```

The result has no editor, sources or debug keys ([details](projects.md#exporting-updating-and-building)).

Next: a first game, [in Lua](first-game-lua.md) or [in C++](first-game-cpp.md).
