<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# tween

### Easing

Easing curves for tweens: how the speed changes from start to end. "Back" pulls back first (in) or overshoots the end and settles (out), "Elastic" swings like a spring and "Bounce" bounces like a ball; they leave the start-to-end range on the way, and still end exactly on the value.

- `"linear"`
- `"easeInQuad"`
- `"easeOutQuad"`
- `"easeInOutQuad"`
- `"easeInCubic"`
- `"easeOutCubic"`
- `"easeInOutCubic"`
- `"easeInSine"`
- `"easeOutSine"`
- `"easeInOutSine"`
- `"easeInBack"`
- `"easeOutBack"`
- `"easeInOutBack"`
- `"easeInElastic"`
- `"easeOutElastic"`
- `"easeInOutElastic"`
- `"easeInBounce"`
- `"easeOutBounce"`
- `"easeInOutBounce"`

Animates an entity's properties or a number over time, on game time (a paused game holds them). The end value is reached exactly.

### `tween.to(entity, property, value, seconds, easing, onComplete)`

Moves a property of the entity from what it is now to a value: "position", "rotation" (degrees) or "scale" take a vec3 (a number for all three axes), "color" a vec3 (the entity needs a model), "emission" a vec3 glow color (needs a model; its strength stays as it is, or 1 if it did not glow), "intensity" a number for the entity's Light (needs one). A tween of the same property that is running is replaced; one whose entity is destroyed stops without calling onComplete. Tweening the position of a dynamic body fights the physics.

```lua
tween.to(self, "position", vec3(0, 5, 0), 0.5, "easeOutQuad", function() self:destroy() end)
```

| Argument | Type | |
| --- | --- | --- |
| `entity` | `Entity` |  |
| `property` | `"position"\|"rotation"\|"scale"\|"color"\|"emission"\|"intensity"` |  |
| `value` | `vec3\|number` |  |
| `seconds` | `number` |  |
| `easing` | `Easing` (optional) | Defaults to "linear" |
| `onComplete` | `fun()` (optional) |  |

Returns `integer` handle For tween.cancel (0 if nothing started).

### `tween.value(from, to, seconds, easing, onValue, onComplete)`

Calls a function every frame with a number going from `from` to `to` (ending exactly on `to`). From an entity script, the tween is cancelled when the entity goes.

| Argument | Type | |
| --- | --- | --- |
| `from` | `number` |  |
| `to` | `number` |  |
| `seconds` | `number` |  |
| `easing` | `Easing` (optional) | Defaults to "linear" |
| `onValue` | `fun(value: number)` |  |
| `onComplete` | `fun()` (optional) |  |

Returns `integer` handle For tween.cancel.

### `tween.cancel(handle)`

Stops a tween where it is, without calling onComplete (nothing for one that already finished).

| Argument | Type | |
| --- | --- | --- |
| `handle` | `integer` |  |
