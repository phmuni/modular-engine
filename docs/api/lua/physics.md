<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# physics

### RaycastHit

What physics.raycast found.

| Field | Type | |
| --- | --- | --- |
| `entity` | `Entity\|nil` |  |
| `point` | `vec3` |  |
| `normal` | `vec3` |  |
| `distance` | `number` |  |
| `bone` | `string` (optional) | entity:sweep only: the bone of the hurtbox hit, on an entity with hurtboxes (Entity:setHurtboxes) |

Physics bodies.

### RaycastOptions

Options for the physics queries: physics.raycast, physics.raycastBoxes, physics.overlapSphere and physics.overlapBox.

| Field | Type | |
| --- | --- | --- |
| `layers` | `string[]` (optional) | Only bodies on these collision layers count, e.g. {"enemy", "static"}; a name that is no layer is an error. Every layer without it |
| `ignore` | `Entity\|Entity[]` (optional) | An entity (or a list of them) the query skips, e.g. `self` for a ray cast from the entity's own body |
| `characters` | `boolean` (optional) | Physics bodies only: let it hit character controllers too, as the character's entity. Defaults to false: rays pass through characters (and overlap queries leave them out) |

### `physics.raycast(origin, direction, distance, options)`

Casts a ray and returns the first thing it hits, or nil.

| Argument | Type | |
| --- | --- | --- |
| `origin` | `vec3` |  |
| `direction` | `vec3` |  |
| `distance` | `number` (optional) | Defaults to 1000 |
| `options` | `RaycastOptions` (optional) |  |

Returns `RaycastHit|nil`.

### `physics.raycastBoxes(origin, direction, distance, options)`

Like physics.raycast, for Collision boxes (`collision = true` in engine.create) instead of physics bodies. Takes `layers` and `ignore` (`characters` does nothing here).

| Argument | Type | |
| --- | --- | --- |
| `origin` | `vec3` |  |
| `direction` | `vec3` |  |
| `distance` | `number` (optional) | Defaults to 1000 |
| `options` | `RaycastOptions` (optional) |  |

Returns `RaycastHit|nil`.

### `physics.overlapSphere(center, radius, options)`

The entities whose physics bodies overlap a sphere (sensors count), each once. The options are the raycast's: `layers`, `ignore`, and `characters` (character controllers are left out by default).

| Argument | Type | |
| --- | --- | --- |
| `center` | `vec3` |  |
| `radius` | `number` |  |
| `options` | `RaycastOptions` (optional) |  |

Returns `Entity[]`.

### `physics.overlapBox(center, halfExtents, rotation, options)`

The entities whose physics bodies overlap a box (sensors count), each once. The options are the raycast's.

| Argument | Type | |
| --- | --- | --- |
| `center` | `vec3` |  |
| `halfExtents` | `vec3` | Half the box's size on each axis |
| `rotation` | `vec3` (optional) | Euler angles in degrees, like an entity's `rotation`. Defaults to no rotation |
| `options` | `RaycastOptions` (optional) |  |

Returns `Entity[]`.

### `physics.sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options)`

Sweeps a capsule from segment `fromStart..fromTip` to `toStart..toTip` (both translation and rotation), `radius` thick, and returns each hit entity once (earliest hit first) with its contact point and surface normal.

| Argument | Type | |
| --- | --- | --- |
| `fromStart` | `vec3` |  |
| `fromTip` | `vec3` |  |
| `toStart` | `vec3` |  |
| `toTip` | `vec3` |  |
| `radius` | `number` |  |
| `options` | `RaycastOptions` (optional) |  |

Returns `RaycastHit[]`.

### `physics.raycastModels(origin, direction, distance)`

Casts a ray against the triangles of visible models, and returns the nearest hit with the surface normal there, or nil.

| Argument | Type | |
| --- | --- | --- |
| `origin` | `vec3` |  |
| `direction` | `vec3` |  |
| `distance` | `number` (optional) | Unlimited without it |

Returns `RaycastHit|nil`.

### `physics.addLayer(name)`

Defines a collision layer (up to 32 in all; "default", "static", "player", "enemy", "projectile" and "trigger" always exist). Layers are for entity.layer, `layer =` in engine.create and the editor's dropdowns; a Lua project can also list them in project.json: `"layers": { "names": ["water"], "ignore": [["enemy", "enemy"]] }`.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

### `physics.layers()`

The names of the collision layers.

Returns `string[]`.

### `physics.setLayersCollide(a, b, collide)`

Says whether things on two layers collide. Everything collides until told otherwise, e.g. physics.setLayersCollide("enemy", "enemy", false) makes enemies pass through each other, and ("projectile", "player", false) lets bullets through the player. It applies to physics bodies, characters and Collision boxes, and takes effect at once. A name that is no layer is an error.

| Argument | Type | |
| --- | --- | --- |
| `a` | `string` |  |
| `b` | `string` |  |
| `collide` | `boolean` |  |

### `physics.layersCollide(a, b)`

Whether things on two layers collide.

| Argument | Type | |
| --- | --- | --- |
| `a` | `string` |  |
| `b` | `string` |  |

Returns `boolean`.

### `physics.gravity()`

The current gravity.

Returns `vec3`.

### `physics.setGravity(gravity)`

Sets the gravity.

| Argument | Type | |
| --- | --- | --- |
| `gravity` | `vec3` |  |

### `physics.interpolation()`

Whether bodies and characters are shown between the last two physics steps (smooth at any frame rate, up to one step late). On by default, off in --deterministic runs.

Returns `boolean`.

### `physics.setInterpolation(on)`

Turns the smoothing between physics steps on or off; off, each frame shows the last step as it is (and at once).

| Argument | Type | |
| --- | --- | --- |
| `on` | `boolean` |  |
