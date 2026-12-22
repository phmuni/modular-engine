-- An argument of the wrong type is an error the script can catch, whatever kind of binding gets it, and the game goes on.
-- With clang-cl it used to end the game (see MODULAR_ENGINE_LUA_AS_CXX in CMakeLists.txt).

test.run(function()
  local box = engine.create("Box", { model = "box" })
  local calls = {
    { "a function", function() camera.shake("much") end },
    { "a vector", function() camera.lookAt("here", vec3(0, 0, 0)) end },
    { "a constructor", function() return vec3("x", 0, 0) end },
    { "a property", function() box.position = "there" end },
    { "a method", function() box:addClips(12) end },
    { "a method without its object", function() box.addClips("box") end },
  }
  for _, call in ipairs(calls) do
    for _ = 1, 20 do
      local ok, message = pcall(call[2])
      test.ok(not ok, call[1] .. " refuses it")
      test.ok(type(message) == "string" and #message > 0, call[1] .. " says why")
    end
  end

  -- What may be left out is refused too when it is of another type, and the error names the field of a table
  local function refused(what, call, says)
    local ok, message = pcall(call)
    test.ok(not ok, what .. " is refused")
    test.ok(tostring(message):find(says, 1, true), what .. " says \"" .. says .. "\", not: " .. tostring(message))
  end
  refused("shake's seconds", function() camera.shake(1, "long") end, "number")
  refused("shake's frequency", function() camera.shake(1, 0.1, {}) end, "number")
  refused("a number for a table", function() engine.create("X", 3) end, "table")
  refused("a number for a vec3", function() engine.spawn("none.json", 3) end, "expected")
  refused("a field", function() engine.create("X", { mass = "heavy" }) end, "mass must be a number, not a string")
  refused("a vec3 field", function() engine.create("X", { position = { 1, 2, 3 } }) end, "position must be a vec3")
  refused("true or a table", function() engine.create("X", { character = "yes" }) end, "character must be true or false")
  refused("a list", function() engine.create("X", { tags = { "a", 2 } }) end, "tags must be a list of strings")
  refused("a field inside", function() engine.create("X", { character = { radius = "wide" } }) end, "radius must be")
  refused("play's fade", function() box:play("Idle", "slow") end, "fade")
  refused("a camera option", function() camera.follow(box, { orbit = 1 }) end, "orbit must be true or false")
  refused("a joint option", function() box:setJoint({ min = "low" }) end, "min must be a number")
  refused("a query option", function() physics.overlapSphere(vec3(0, 0, 0), 1, { layers = "enemy" }) end, "layers must be")
  refused("a fraction for a whole number", function() input.click(1.5) end, "")

  refused("a number too low", function() input.startText("", -1) end, "whole number")
  refused("a part", function() box:setVisible(false, {}) end, "a part is")
  refused("half a part", function() box:setColor(vec3(1, 0, 0), 1.5) end, "a part is")
  refused("play's loop after a nil", function() box:play("Idle", nil, "x") end, "boolean")
  test.ok(box:isVisible(), "still seen")

  -- A whole number may be the result of a division, 2.0
  input.click(4 / 2)
  box:setColor(vec3(1, 0, 0), 2 / 2 - 1)
  box:setVisible(true, nil)

  -- Left out, nil included, is still the default
  camera.shake(1, nil, 20)
  camera.shake(1, nil, nil)
  camera.stopShake()
  test.ok(engine.create("Y", nil).valid, "nil options")
  test.ok(engine.create("Y", { mass = nil, tags = {} }).valid, "nil field")
  test.ok(physics.raycast(vec3(0, 500, 0), vec3(0, 1, 0), nil, nil) == nil, "nil in the middle")
  camera.follow(nil)

  -- The same inside a coroutine, which still yields afterwards
  local thread = coroutine.create(function()
    local ok = pcall(camera.shake, "much")
    coroutine.yield(ok)
    camera.shake("much")
  end)
  local resumed, ok = coroutine.resume(thread)
  test.ok(resumed and ok == false, "caught inside a coroutine")
  test.ok(not coroutine.resume(thread), "uncaught, it ends the coroutine alone")

  wait()
  box.position = vec3(1, 2, 3)
  test.near(box.position, vec3(1, 2, 3), 1e-4)
end)
