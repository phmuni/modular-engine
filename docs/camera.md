# Camera

Following an entity and locking on to a target. Part of the [documentation](README.md).

## Camera follow

A `CameraRig` component on the active camera's entity makes the camera trail another entity, found by its name. The
offset is in the target's frame (x to its right, y up, z behind it), `lookAhead` looks in front of it, the smoothing
times (seconds to catch up, 0 for rigid) calm position and turning, `avoidWalls` (off by default) brings the camera closer when
a wall, a static or kinematic body or terrain, is between it and the target, and `orbit` turns around the target with the mouse
(while it is captured, or with the right button) and the gamepad's right stick. The rig is saved in scene files and
edited in the Properties panel, or set up from code (the same fields; it adds a rig to the active camera):

```lua
camera.follow(player, { offset = vec3(0, 4, 7), lookAhead = 2, smoothing = 0.1 })   -- camera.stopFollow() to end it
```
```cpp
CameraRig rig;  rig.offset = {0.0f, 4.0f, 7.0f};  rig.lookAhead = 2.0f;  rig.positionSmoothing = 0.1f;
engine.camera().follow(player, rig);
```

CameraSystem moves the camera after physics and the game's update, so it never trails a frame behind a character. Who
wins: the free camera (Settings, off by default) switches the rig off, like it does `lookAt` (so does flying the editor's view while editing, until the game runs again: see
[the editor's view](editor.md#play-and-stop), which leaves the scene's camera alone), and a `lookAt` in a frame wins over the
rig for that frame (the rig takes over again, from where it should be, when `lookAt` stops). A scene load replaces the
camera entity: call `follow` again in `onSceneLoaded`, or keep the rig in the scene file.

## Lock-on

While the camera follows an entity, `camera.lockOn()` keeps a target in view from behind it, looking toward it. Without
an argument it picks, of the entities tagged `lockable` within 15 units and in sight, the one nearest the middle of the
screen; `camera.lockOn(enemy)` takes that one. A quick mouse flick (with the cursor captured or the right button held)
or the right stick pushed to a side switches targets (`camera.switchLockTarget(-1 / 1)` from code). The lock lets go
when the target is destroyed, loses the tag, gets past 20 units, or stays out of sight for 2 seconds; the rig's `lockTag`,
`lockRange`, `lockBreakRange`, `lockHeight` and `lockLostSight` change those.

```lua
if input.pressed("lock") then
  if camera.isLocked() then camera.unlock() else camera.lockOn() end
end
function onLockChanged(self, target) end   -- the followed entity's script; the game script gets onLockChanged(target)
```

In C++: `engine.camera().lockOn()`, `unlock()`, `lockTarget()`, `isLocked()`, `switchLockTarget(direction)` and
`Engine::onLockChanged`. The [knight example](animation.md#animation-layers) locks with the middle button or Tab.
