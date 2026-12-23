<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# camera

The active camera.

### `camera.lookAt(from, target, up)`

Points the camera from a position at a target (does nothing while the free camera in Settings is on). A lookAt made in a frame wins over camera.follow for that frame. `up` is what the top of the screen points at (the world's up when left out), so the camera can roll: banking by `r` radians around the line of sight is `camera.lookAt(from, target, vec3(math.sin(r), math.cos(r), 0))` for a camera that looks along -Z. Only the part of `up` across the view counts. A lookAt without `up` straightens the view.

| Argument | Type | |
| --- | --- | --- |
| `from` | `vec3` |  |
| `target` | `vec3` |  |
| `up` | `vec3` (optional) |  |

### `camera.up()`

What the top of the screen points at (a unit vector; it tilts when lookAt was given an `up`).

Returns `vec3`.

### CameraFollowOptions

Options for camera.follow. Everything is optional.

| Field | Type | |
| --- | --- | --- |
| `offset` | `vec3` (optional) | Where the camera sits from the target: x to its right, y up, z behind it. Defaults to vec3(0, 4, 7) |
| `lookAhead` | `number` (optional) | How far in front of the target (along its facing) the camera looks. Defaults to 0 |
| `smoothing` | `number` (optional) | Seconds the camera takes to catch up, for position and rotation together. 0 (the default) is rigid |
| `positionSmoothing` | `number` (optional) | Same, for the position only (wins over smoothing) |
| `rotationSmoothing` | `number` (optional) | Same, for the target's facing and the point looked at (wins over smoothing) |
| `followRotation` | `boolean` (optional) | The offset turns with the target, staying behind it. Defaults to true; false keeps the offset in world axes |
| `avoidWalls` | `boolean` (optional) | Comes closer when a wall (a static or kinematic body, or terrain) is between the target and the camera, and goes back smoothly when it is clear. Defaults to false |
| `orbit` | `boolean` (optional) | Turns around the target with the mouse (while the cursor is captured, or the right button is held) and the gamepad's right stick |
| `orbitSensitivity` | `number` (optional) | Degrees per pixel of mouse movement. Defaults to 0.15 |
| `orbitSpeed` | `number` (optional) | Degrees per second at full stick. Defaults to 120 |
| `lockTag` | `string` (optional) | camera.lockOn() picks among the entities with this tag. Defaults to "lockable" |
| `lockRange` | `number` (optional) | How far from the followed entity a target can be picked. Defaults to 15 |
| `lockBreakRange` | `number` (optional) | Farther than this, the lock lets go. Defaults to 20 |
| `lockHeight` | `number` (optional) | The point looked at, this far above the target's position. Defaults to 0.5 |
| `lockLostSight` | `number` (optional) | Seconds out of sight (behind a wall) before the lock lets go. Defaults to 2 |

### `camera.follow(target, options)`

Makes the active camera trail an entity, from behind, after physics and scripts have moved it (so it does not jitter). Replaces the camera's follow settings and lets a lock-on go; for the target it already follows, an orbiting camera keeps its direction. It stands aside while the free camera in Settings is on, and camera.lookAt in the same frame wins. It survives engine.loadScene: the request (target name and options) is put on the new scene's camera, found by name, unless that camera has a CameraRig of its own in the scene file, which wins (the request stays for later scenes). camera.stopFollow forgets it. Also a CameraRig component in the scene file, edited in the Properties panel.

| Argument | Type | |
| --- | --- | --- |
| `target` | `Entity` |  |
| `options` | `CameraFollowOptions` (optional) |  |

### `camera.stopFollow()`

Stops following (removes the camera's rig); the camera stays where it is.

### `camera.lockOn(target)`

Lock-on: the camera, following an entity (camera.follow), keeps a target in view from behind it, looking toward it. With no argument it picks the target: of the entities tagged lockTag ("lockable") within lockRange and in sight, the one nearest the middle of the screen. With one, it takes that entity (no tag or range needed). Returns the target, or nil when there is none. While locked, a quick mouse flick or the right stick pushed to a side switches targets, and the lock lets go when the target is destroyed, loses the tag, gets farther than lockBreakRange or stays out of sight lockLostSight seconds. Every change is told as onLockChanged(self, target) to the followed entity's script and onLockChanged(target) to the game script (target nil when it let go).

| Argument | Type | |
| --- | --- | --- |
| `target` | `Entity` (optional) |  |

Returns `Entity|nil`.

### `camera.unlock()`

Lets go of the lock-on target.

### `camera.lockTarget()`

The lock-on target, or nil.

Returns `Entity|nil`.

### `camera.isLocked()`

Whether the camera is locked on a target.

Returns `boolean`.

### `camera.switchLockTarget(direction)`

Switches the lock-on target to the next one to the left (direction &lt; 0) or right (> 0) on screen; false when there is none that way.

| Argument | Type | |
| --- | --- | --- |
| `direction` | `integer` |  |

Returns `boolean`.

### `camera.isFollowing()`

Whether the active camera has a follow rig.

Returns `boolean`.

### `camera.position()`

Where the camera is.

Returns `vec3`.

### `camera.forward()`

The direction the camera looks at.

Returns `vec3`.

### `camera.shake(degrees, seconds, frequency)`

Shakes what is seen: up to `degrees` (1 is a blow, 3 an explosion), dying away over `seconds` of real time (a hit stop does not hold it still, the pause does). Shakes add up, to 15 degrees at most. The camera itself does not move: camera.position(), camera.forward() and what follows it stay as they are.

| Argument | Type | |
| --- | --- | --- |
| `degrees` | `number` |  |
| `seconds` | `number` (optional) | Defaults to 0.3 |
| `frequency` | `number` (optional) | About how many times a second it changes direction. Defaults to 12 |

### `camera.stopShake()`

Ends every shake at once.

### `camera.fov()`

The vertical field of view in degrees.

Returns `number`.

### `camera.viewDistance()`

How far the camera sees, in world units.

Returns `number`.

### `camera.setViewDistance(distance)`

Sets how far the camera sees, in world units (100 unless the scene says otherwise); nothing further is drawn.

| Argument | Type | |
| --- | --- | --- |
| `distance` | `number` |  |

### `camera.shadowDistance()`

How far the sun's shadows go, in world units.

Returns `number`.

### `camera.setShadowDistance(distance)`

Sets how far the sun's shadows go (80 unless the scene says otherwise). Farther is less sharp up close.

| Argument | Type | |
| --- | --- | --- |
| `distance` | `number` |  |

### `camera.setFov(degrees)`

Sets the vertical field of view in degrees (between 1 and 179).

| Argument | Type | |
| --- | --- | --- |
| `degrees` | `number` |  |
