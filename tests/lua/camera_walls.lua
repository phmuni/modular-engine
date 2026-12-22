-- camera.follow's avoidWalls: the camera comes closer than a wall between it and the target, at once, goes back when it is
-- clear, and is moved neither by a loose body nor by the target's own body; off, it goes through

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.4, 0), scale = vec3(30, 1, 30), body = "static" })
  local player = engine.create("Player", { position = vec3(0, 1, 0), character = true })
  local function back() return camera.position().z end
  camera.follow(player, { offset = vec3(0, 1, 6), avoidWalls = true, followRotation = false })
  wait(0.2)
  test.near(back(), 6, 0.05, "nothing in the way")

  local wall = engine.create("Wall", { model = "box", position = vec3(0, 1, 3.5), scale = vec3(8, 8, 1), body = "static" })
  wait(0.1)
  test.ok(back() < 2.8 and back() > 2.3, "just this side of the wall: " .. back())
  wall:destroy()
  wait(0.1)
  test.ok(back() > 2.8 and back() < 5.5, "on its way back, not there yet: " .. back())
  wait(1.5)
  test.near(back(), 6, 0.05, "back")

  -- Right behind the target: near, but never on it
  wall = engine.create("Wall", { model = "box", position = vec3(0, 1, 1), scale = vec3(8, 8, 1), body = "static" })
  wait(0.1)
  test.ok(camera.position():distance(player.position) > 0.35)
  test.ok(back() < 0.5)
  wall:destroy()

  local crate = engine.create("Crate", { model = "box", position = vec3(0, 1.1, 3), scale = vec3(1, 2, 1), body = "dynamic" })
  wait(1.5)
  test.near(back(), 6, 0.1, "a loose body")
  crate:destroy()

  -- A kinematic body does, and a character that went limp does not
  local door = engine.create("Door", { model = "box", position = vec3(0, 1, 3.5), scale = vec3(4, 6, 1), body = "kinematic" })
  wait(0.1)
  test.ok(back() < 2.8, "a kinematic body")
  door:destroy()
  local fallen = engine.create("Fallen", { model = "models/knight/knight.glb", position = vec3(0, 1, 3), character = true, ragdoll = true })
  wait(1.2)
  test.near(back(), 6, 0.1, "a character")
  fallen:ragdoll(true)
  local least = 6
  for _ = 1, 40 do
    wait()
    least = math.min(least, back())
  end
  test.ok(fallen:isRagdoll())
  test.near(least, 6, 0.1, "a ragdoll")
  fallen:destroy()

  camera.follow(player, { offset = vec3(0, 1, 6), followRotation = false })
  engine.create("Wall", { model = "box", position = vec3(0, 1, 3.5), scale = vec3(8, 8, 1), body = "static" })
  wait(0.1)
  test.near(back(), 6, 0.05, "off, it goes through")
end)
