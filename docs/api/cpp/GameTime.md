<!-- Written by tools/generate_api_docs.py from src/engine/gameTime.h: edit the comments there, not this file. -->

# GameTime

Declared in [`engine/gameTime.h`](../../../src/engine/gameTime.h).

The game API for time: the time scale, pausing, the game clock and timers. Lua's `time` table is this class (see scripting/lua), reached from C++ as engine.time().

Game time is what frames advance by: the real frame time times the scale, and nothing while paused or while the editor has the game frozen. Timers run on it, so a paused game keeps its timers where they were.

### `scale`, `setScale`

1 is normal, 0.5 slow motion, 0 stands still (sounds follow the pitch); never negative

```cpp
float scale() const;
void setScale(float scale);
```

### `isPaused`, `setPaused`

The same pause as F7 and the pause menu

```cpp
bool isPaused() const;
void setPaused(bool paused);
```

### `elapsed`, `delta`

Seconds of game time since the game started, and the length of this frame in it

```cpp
float elapsed() const;
float delta() const;
```

### `after`, `every`

Calls `action` once after `seconds` of game time, or every `seconds`; returns a handle for cancel. Called between frames, so an action can create and destroy entities. Timers belong to the game, not to a scene: they outlive loadScene, and a stopped play session (the editor's Stop) cancels them. `owner` is the entity whose script made the timer (-1: the game's, which nothing ends): cancelOwned drops its timers when that entity goes away (see ScriptSystem).

```cpp
int after(float seconds, std::function<void()> action, Entity owner = -1);
int every(float seconds, std::function<void()> action, Entity owner = -1);
```

### `cancel`

A timer that has already run (or never existed) is not an error

```cpp
void cancel(int timer);
```
