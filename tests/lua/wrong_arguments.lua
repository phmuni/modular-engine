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
