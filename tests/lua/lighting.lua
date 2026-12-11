-- Baked lighting from Lua: a light's mode, and the calls on a scene with no lightmap or light probe volume (what a bake does is in
-- tests/cpp/lightProbeTests.cpp)

test.run(function()
  engine.loadScene("../tests/fixtures/lamp.json")
  local frames = 0
  while engine.isLoadingScene() and frames < 300 do
    wait()
    frames = frames + 1
  end
  wait(0.1)
  local lamp = engine.find("Lamp")
  test.eq(lamp.light.mode, "realtime")
  lamp.light.mode = "mixed"
  test.eq(lamp.light.mode, "mixed")
  lamp.light.mode = "baked"
  test.eq(lamp.light.mode, "baked")
  lamp.light.mode = "mixed"
  test.eq(pcall(function() lamp.light.mode = "baked please" end), false, "an unknown mode is an error")
  test.eq(lamp.light.mode, "mixed")

  test.eq(engine.bakeLighting(), 0, "nothing to bake")
  test.eq(engine.clearLighting(), 0)
  test.eq(engine.isLightingStale(lamp), false)
end)
