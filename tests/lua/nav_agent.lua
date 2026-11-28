-- NavAgent from Lua: engine.create{ agent = ... }, moveTo / stopMoving / agentState / agentVelocity / setAgentSpeed,
-- canSee and distanceTo

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(40, 1, 40), body = "static" })
  engine.create("Wall", { model = "box", position = vec3(0, 1, 0), scale = vec3(1, 2, 10), body = "static" })
  local walker = engine.create("Walker", { position = vec3(-6, 0.9, 0), character = true, agent = { maxSpeed = 2, stoppingDistance = 0.5 } })
  local plain = engine.create("Plain", { position = vec3(-6, 0, 8), agent = true })
  local bystander = engine.create("Bystander", { position = vec3(0, 0.9, 12), character = true })
  wait()

  test.ok(walker:has("NavAgent"), "the component is there")
  test.ok(not bystander:has("NavAgent"), "and not on the others")
  test.ok(not walker:moveTo(vec3(5, 0, 0)), "no map yet: refused")
  test.ok(nav.build({ agentRadius = 0.35, agentHeight = 1.8 }), "the map is built")
  wait(2)

  test.eq(walker:agentState(), "idle", "nowhere to go yet")
  test.ok(not bystander:moveTo(vec3(5, 0, 12)), "an entity with no NavAgent cannot be sent")
  test.ok(not walker:moveTo(vec3(300, 0, 300)), "no ground near the point")
  test.ok(walker:moveTo(vec3(6, 0, 0)), "sent across the wall")
  test.eq(walker:agentState(), "moving")
  test.ok(plain:moveTo(vec3(6, 0, 8)), "the one with no character is sent too")

  wait(0.5)
  local velocity = walker:agentVelocity()
  test.near(velocity:length(), 2, 0.3, "at its own top speed")
  test.near(velocity.y, 0, 1e-6, "on the ground")
  walker:setAgentSpeed(1)
  wait(0.8)
  test.near(walker:agentVelocity():length(), 1, 0.2, "slowed down")
  walker:setAgentSpeed(3)

  local arrived = false
  for _ = 1, 20 do
    wait(0.5)
    if walker:agentState() == "arrived" then arrived = true break end
  end
  test.ok(arrived, "arrived")
  test.near(walker.position.x, 6, 0.8, "at the target")
  test.near(plain.position.x, 6, 0.8, "the other one too")
  test.near(plain.position.y, 0, 0.05, "at its feet")

  -- Sent back and told to stop on the way
  walker:moveTo(vec3(-6, 0, 0))
  wait(0.5)
  walker:stopMoving()
  test.eq(walker:agentState(), "idle")
  local stopped = walker.position
  wait(0.5)
  test.near((walker.position - stopped):length(), 0, 0.05, "it stays where it stopped")
  test.near(walker:agentVelocity():length(), 0, 0.01)

  -- Sight and distance
  test.near(walker:distanceTo(bystander), (walker.position - bystander.position):length(), 1e-4)
  walker.rotation = vec3(0, 0, 0) -- faces -Z
  bystander.position = walker.position + vec3(0, 0, -5)
  wait(2)
  test.ok(walker:canSee(bystander), "in front of it, in the open")
  test.ok(not walker:canSee(bystander, { range = 3 }), "past the range")
  walker.rotation = vec3(0, 180, 0)
  test.ok(not walker:canSee(bystander), "behind it")
  test.ok(walker:canSee(bystander, { angle = 360 }), "all around")
  walker.rotation = vec3(0, 0, 0)
  bystander.position = vec3(8, 0.9, 0) -- the wall is between the two
  walker.position = vec3(-4, 0.9, 0)
  walker.rotation = vec3(0, 270, 0) -- faces +X
  wait(2)
  test.ok(not walker:canSee(bystander), "behind the wall")
end)
