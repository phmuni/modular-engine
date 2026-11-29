-- occlusion: occlusion culling is on by default, toggles cleanly between frames while a wall hides models behind it,
-- and is exposed as the player setting "occlusionCulling".

test.run(function()
  camera.lookAt(vec3(0, 0, 0), vec3(0, 0, -1))
  engine.create("Wall", { model = "box", position = vec3(0, 0, -4), scale = vec3(10, 8, 0.4), body = "static" })
  engine.create("Crate", { model = "box", position = vec3(0, 0, -10) })
  wait()

  test.eq(engine.occlusionCulling(), true, "on by default")
  test.eq(settings.get("occlusionCulling"), true)
  test.eq(settings.label("occlusionCulling"), "On")

  engine.setOcclusionCulling(false)
  test.eq(engine.occlusionCulling(), false)
  wait()

  engine.setOcclusionCulling(true)
  test.eq(engine.occlusionCulling(), true)
  wait()

  -- PlayerSettings writes to save data and drives the engine toggle
  test.eq(settings.set("occlusionCulling", false), true)
  test.eq(engine.occlusionCulling(), false)
  test.eq(settings.label("occlusionCulling"), "Off")
  test.eq(save.get("engine.occlusionCulling"), false)
  wait()

  settings.reset("occlusionCulling")
  test.eq(engine.occlusionCulling(), true)
  test.eq(settings.get("occlusionCulling"), true)
end)
