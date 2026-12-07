-- Lock-on (camera.lockOn): picking the target nearest the middle of the screen among the lockable ones in range and in
-- sight, switching left and right (by call, mouse flick and none that way), the camera turning toward the target,
-- onLockChanged, and the lock letting go by itself (tag gone, too far, out of sight, destroyed). The flick moves the
-- mouse, so this runs with the other input tests.

local changes = {}
function onLockChanged(target) changes[#changes + 1] = target or false end

local function lockable(name, position)
  return engine.create(name, { model = "box", position = position, tags = { "lockable" } })
end

local function flat(v)
  return vec3(v.x, 0, v.z):normalized()
end

test.run(function()
  local player = engine.create("Player", { model = "box", position = vec3(0, 0, 0) })
  camera.follow(player, { offset = vec3(0, 2, 5), orbit = true, followRotation = false, lockLostSight = 0.5 })
  local middle = lockable("Middle", vec3(0, 0, -8))
  local left = lockable("Left", vec3(-4, 0, -8))
  local right = lockable("Right", vec3(4, 0, -8))
  lockable("Far", vec3(0, 0, -30))                 -- out of range
  lockable("Behind", vec3(0, 0, 9))                -- behind the camera
  engine.create("Plain", { model = "box", position = vec3(0.2, 0, -5) }) -- in the middle, but no tag
  wait(2)

  test.eq(camera.lockTarget(), nil)
  test.ok(not camera.isLocked())
  test.eq(camera.lockOn(), middle, "the lockable one nearest the middle of the screen")
  test.ok(camera.isLocked())
  test.eq(camera.lockTarget(), middle)
  wait(2)
  test.eq(changes, { middle }, "onLockChanged tells the game script")

  test.ok(camera.switchLockTarget(1))
  test.eq(camera.lockTarget(), right, "the next one to the right")
  test.ok(not camera.switchLockTarget(1), "none farther right")
  test.ok(camera.switchLockTarget(-1))
  test.eq(camera.lockTarget(), middle)
  test.ok(camera.switchLockTarget(-1))
  test.eq(camera.lockTarget(), left)

  -- The camera turns to look from behind the player toward the target
  wait(1.5)
  test.near(flat(camera.forward()), flat(left.position - player.position), 0.05, "looks toward the target")

  -- A quick mouse flick to the right (with the right button held, as the orbit takes the mouse) switches back
  input.simulateMouseMove(300, 200)
  wait()
  input.simulateMouseButton(3, true)
  wait()
  input.simulateMouseMove(420, 200)
  wait()
  input.simulateMouseMove(520, 200) -- the same flick going on: one switch only
  wait()
  wait()
  input.simulateMouseButton(3, false)
  test.eq(camera.lockTarget(), middle, "flicked to the next one on the right")

  -- Losing the tag lets go
  middle:removeTag("lockable")
  wait()
  test.eq(camera.lockTarget(), nil, "no longer lockable")
  test.eq(changes[#changes], false, "onLockChanged(nil)")
  middle:addTag("lockable")

  -- A target given by hand needs no tag or range, but the break range still lets go
  local far = engine.find("Far")
  test.eq(camera.lockOn(far), far)
  wait()
  test.eq(camera.lockTarget(), nil, "farther than lockBreakRange")

  -- A wall hides the middle one: it is not picked, and locked by hand it lets go after lockLostSight
  engine.create("Wall", { model = "box", position = vec3(0, 1, -4), scale = vec3(3, 3, 0.5), body = "static" })
  wait(2)
  local picked = camera.lockOn()
  test.ok(picked ~= nil and picked ~= middle, "one in sight: " .. tostring(picked))
  test.eq(camera.lockOn(middle), middle)
  wait(0.2)
  test.eq(camera.lockTarget(), middle, "still locked for a moment")
  wait(0.6)
  test.eq(camera.lockTarget(), nil, "out of sight too long")

  -- Destroyed: lets go
  test.eq(camera.lockOn(right), right)
  right:destroy()
  wait()
  test.eq(camera.lockTarget(), nil, "the target is gone")
  camera.unlock() -- nothing locked: nothing happens

  -- The followed entity gone: the lock lets go too
  local player2 = engine.create("Player 2", { model = "box", position = vec3(50, 0, 0) })
  local target2 = engine.create("Target 2", { model = "box", position = vec3(50, 0, -6), tags = { "lockable" } })
  camera.follow(player2, { offset = vec3(0, 2, 5) })
  wait(2)
  test.eq(camera.lockOn(), target2)
  player2:destroy()
  wait(0.5)
  test.eq(camera.lockTarget(), nil, "nothing followed, nothing locked")
end)
