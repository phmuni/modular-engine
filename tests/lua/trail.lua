-- entity:addTrail and entity.trail from Lua: a ribbon while it moves, and a handle that knows when the trail is gone

test.run(function()
  local blade = engine.create("Blade", { model = "box" })
  test.eq(blade.trail, nil, "none yet")
  local trail = blade:addTrail()
  test.ok(blade:has("Trail"))
  trail.start, trail.tip = vec3(0, 0, 0), vec3(0, 1, 0)
  trail.lifetime = 0.3
  trail.startColor, trail.startAlpha = vec3(1, 0.5, 0), 0.8
  trail.endColor, trail.endAlpha = vec3(1, 0, 0), 0.1
  test.eq(blade.trail.tip, vec3(0, 1, 0))
  test.near(blade.trail.startColor, vec3(1, 0.5, 0))
  test.near(blade.trail.startAlpha, 0.8)
  test.near(blade.trail.endColor, vec3(1, 0, 0))
  test.near(blade.trail.endAlpha, 0.1)
  test.eq(trail.additive, true)

  for i = 1, 10 do
    blade.position = vec3(i * 0.1, 0, 0)
    wait()
  end
  test.ok(trail.count > 2, "a ribbon behind it")
  trail.active = false
  wait(0.6)
  test.eq(trail.count, 0, "faded")

  blade:removeTrail()
  test.eq(blade.trail, nil)
  local ok, message = pcall(function() return trail.active end)
  test.ok(not ok and tostring(message):find("Trail is gone", 1, true), tostring(message))
end)
