-- NavLink from Lua: setNavLink / removeNavLink, onNavLink on the agent's script, navLink and finishNavLink

test.run(function()
  engine.create("Near", { model = "box", position = vec3(-6.5, -0.5, 0), scale = vec3(10, 1, 10), body = "static" })
  engine.create("Far", { model = "box", position = vec3(6.5, -0.5, 0), scale = vec3(10, 1, 10), body = "static" })
  local link = engine.create("Gap", { position = vec3(-2, 0, 0) })
  link:setNavLink({ type = "jump", to = vec3(4, 0, 0), jumpHeight = 1 })
  local agent = engine.create("Agent", { position = vec3(-5, 0.9, 0), character = true, agent = { maxSpeed = 4 },
    script = "../tests/fixtures/nav_link_listener.lua" })
  wait()
  test.ok(link:has("NavLink"), "the component is there")
  test.ok(nav.build({ min = vec3(-12, -3, -6), max = vec3(12, 8, 6) }), "the map is built")
  test.ok(agent:navLink() == nil, "on no link")
  test.ok(not agent:finishNavLink(), "nothing to finish")
  test.ok(agent:moveTo(vec3(8, 0, 0)), "sent across the gap")
  for _ = 1, 20 do
    wait(0.5)
    if agent:agentState() == "arrived" then break end
  end
  test.eq(agent:agentState(), "arrived")
  test.eq(agent.calls, "start:Gap:true end:Gap:false ", "its script heard of the crossing")

  link:removeNavLink()
  wait(0.1)
  test.ok(not link:has("NavLink"), "taken off")
  test.ok(nav.path(vec3(-8, 0, 0), vec3(8, 0, 0)) == nil, "no way without it")
  test.ok(not pcall(function() link:setNavLink({ type = "fly" }) end), "an unknown type is an error")
  test.ok(not pcall(function() link:setNavLink({ radius = 0 / 0 }) end), "and a value that is no number")
end)
