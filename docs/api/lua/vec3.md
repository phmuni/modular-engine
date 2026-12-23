<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# vec3

A 3D vector (positions, rotations in degrees, colors 0-1, velocities).

- `vec3 + vec3`
- `vec3 - vec3`
- `vec3 * vec3`
- `vec3 * number`
- `vec3 / number`
- `-vec3`
- `vec3()`
- `vec3(v: number)`
- `vec3(x: number, y: number, z: number)`

| Field | Type | |
| --- | --- | --- |
| `x` | `number` |  |
| `y` | `number` |  |
| `z` | `number` |  |

### `vec3.length(self)`

Its length.

Returns `number`.

### `vec3.normalized(self)`

The same direction with length 1 (the vector itself when its length is 0).

Returns `vec3`.

### `vec3.dot(a, b)`

The dot product.

| Argument | Type | |
| --- | --- | --- |
| `a` | `vec3` |  |
| `b` | `vec3` |  |

Returns `number`.

### `vec3.cross(a, b)`

The cross product.

| Argument | Type | |
| --- | --- | --- |
| `a` | `vec3` |  |
| `b` | `vec3` |  |

Returns `vec3`.

### `vec3.distance(a, b)`

The distance between two points.

| Argument | Type | |
| --- | --- | --- |
| `a` | `vec3` |  |
| `b` | `vec3` |  |

Returns `number`.

### `vec3.lerp(a, b, t)`

The point between a (t = 0) and b (t = 1).

| Argument | Type | |
| --- | --- | --- |
| `a` | `vec3` |  |
| `b` | `vec3` |  |
| `t` | `number` |  |

Returns `vec3`.
