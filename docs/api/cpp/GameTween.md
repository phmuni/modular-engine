<!-- Written by tools/generate_api_docs.py from src/engine/gameTween.h: edit the comments there, not this file. -->

# GameTween

Declared in [`engine/gameTween.h`](../../../src/engine/gameTween.h).

The game API for tweens: animating an entity's position, rotation, scale or color, or any number, over a time with an easing curve. Lua's `tween` table is this class (see scripting/lua), reached from C++ as engine.tween().

Tweens run on game time like timers (GameTime): a paused game, or one in slow motion, holds them. A tween of an entity that is destroyed meanwhile stops without calling its completion callback. They are cancelled when a play session ends, like timers. Lua has `wait` for sequencing inside a coroutine; C++ has no coroutines, so chain tweens and timers with the completion callback and GameTime::after instead.

Tweens set the value each frame before the game's update, so tweening the Position of an entity that physics moves (a dynamic body, a character) fights the physics: tween kinematic bodies and plain entities.

### `to`

Moves a property of the entity from what it is now to `target` over `seconds`, ending exactly on it, then calls `onComplete`. Rotation is in degrees (turned the way given, not the short way), Color and Emission need a model, Intensity a Light. A tween already running on the same property of the entity is replaced. Returns a handle for cancel (0: nothing started, for a missing entity or a property its components do not have).

```cpp
int to(const GameEntity &entity, TweenProperty property, const glm::vec3 &target, float seconds,
       Ease ease = Ease::Linear, std::function<void()> onComplete = nullptr);
```

### `value`

Calls `onValue` each frame with a number going from `from` to `to`, ending exactly on `to` `owner` is the entity whose script made the tween (-1: the game's): cancelOwned stops its tweens when that entity goes away (see ScriptSystem).

```cpp
int value(float from, float to, float seconds, Ease ease, std::function<void(float)> onValue,
          std::function<void()> onComplete = nullptr, Entity owner = -1);
```

### `cancel`

Stops it where it is, without calling onComplete; one that has finished (or never existed) is not an error

```cpp
void cancel(int tween);
```
