-- ssr: player SSR permission is on by default, settings clamp, player setting "ssr" toggles it, and wrong types
-- raise clear Lua errors naming the field.

test.run(function()
  wait()

  test.eq(engine.ssr(), true, "player setting on by default")
  test.eq(engine.ssrActive(), false, "off without a skybox: no scene asked for it, even with the player allowing it")
  local s = engine.ssrSettings()
  test.eq(s.quality, "medium", "default quality")
  test.near(s.maxDistance, 30.0, 1e-6, "default maxDistance")
  test.near(s.thickness, 0.3, 1e-6, "default thickness")
  test.near(s.maxRoughness, 0.5, 1e-6, "default maxRoughness")
  test.near(s.intensity, 1.0, 1e-6, "default intensity")
  test.eq(s.halfResolution, true, "default halfResolution")

  engine.setSsr(false)
  test.eq(engine.ssr(), false)
  test.eq(engine.ssrActive(), false)
  engine.setSsr(true)
  test.eq(engine.ssr(), true)
  test.eq(engine.ssrActive(), false, "still off: the scene has no skybox asking for SSR")
  wait()

  -- Partial update leaves unspecified fields untouched
  engine.setSsrSettings { maxDistance = 45, quality = "high" }
  s = engine.ssrSettings()
  test.near(s.maxDistance, 45.0, 1e-6)
  test.eq(s.quality, "high")
  test.near(s.thickness, 0.3, 1e-6, "thickness untouched")
  test.near(s.maxRoughness, 0.5, 1e-6, "maxRoughness untouched")
  test.near(s.intensity, 1.0, 1e-6, "intensity untouched")
  test.eq(s.halfResolution, true, "halfResolution untouched")
  wait()

  -- Clamping
  engine.setSsrSettings { maxDistance = 9999, thickness = -5, maxRoughness = 3, intensity = 5, halfResolution = false }
  s = engine.ssrSettings()
  test.near(s.maxDistance, 200.0, 1e-6, "maxDistance clamped high")
  test.near(s.thickness, 0.01, 1e-6, "thickness clamped low")
  test.near(s.maxRoughness, 1.0, 1e-6, "maxRoughness clamped high")
  test.near(s.intensity, 1.0, 1e-6, "intensity clamped high")
  test.eq(s.halfResolution, false)
  wait()

  -- Case-insensitive quality names
  engine.setSsrSettings { quality = "LOW" }
  test.eq(engine.ssrSettings().quality, "low")

  -- Player setting "ssr"
  test.eq(settings.get("ssr"), true, "settings.get reflects engine.ssr")
  settings.set("ssr", false)
  test.eq(engine.ssr(), false, "settings.set turns SSR off")
  wait()
  settings.set("ssr", true)
  test.eq(engine.ssr(), true, "settings.set turns SSR on")
  wait()
  settings.set("ssr", false)
  test.eq(engine.ssr(), false)

  -- Wrong types raise Lua errors naming the field
  local function expectError(fn, needle, label)
    local ok, err = pcall(fn)
    test.eq(ok, false, label .. " should error")
    test.eq(tostring(err):find(needle, 1, true) ~= nil, true, label .. " error should mention " .. needle .. ", got: " .. tostring(err))
  end

  expectError(function() engine.setSsr("yes") end, "enabled", "setSsr string")
  expectError(function() engine.setSsrSettings { quality = 123 } end, "quality", "quality number")
  expectError(function() engine.setSsrSettings { quality = "ultra" } end, "quality", "quality unknown")
  expectError(function() engine.setSsrSettings { maxDistance = "far" } end, "maxDistance", "maxDistance string")
  expectError(function() engine.setSsrSettings { thickness = true } end, "thickness", "thickness bool")
  expectError(function() engine.setSsrSettings { maxRoughness = "smooth" } end, "maxRoughness", "maxRoughness string")
  expectError(function() engine.setSsrSettings { intensity = {} } end, "intensity", "intensity table")
  expectError(function() engine.setSsrSettings { halfResolution = 1 } end, "halfResolution", "halfResolution number")
end)
