-- decals: sticking them on, the options, taking them off, and what is refused.

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(10, 1, 10) })
  local other = engine.create("Other", { model = "box", position = vec3(20, 0, 0) })
  wait()

  test.eq(engine.decalCount(), 0)
  local id = engine.addDecal { position = vec3(0, 0, 0) }
  test.ok(id, "the defaults are enough on a floor")
  test.ok(engine.addDecal {
    position = vec3(1, 0, 0), normal = vec3(0, 1, 0), texture = "textures/decals/hole.png", color = vec3(1, 0.5, 0.5),
    opacity = 0.5, width = 2, height = 1, depth = 0.2, rotation = 45, maxAngle = 30, blend = "multiply",
    roughness = 0.5, metallic = 0.5, life = 100, fade = 2,
  })
  test.eq(engine.decalCount(), 2)
  test.eq(engine.addDecal { position = vec3(0, 50, 0) }, nil, "nothing there")
  test.eq(engine.addDecal { position = vec3(0, 0, 0), entity = other }, nil, "not on that one")
  test.ok(engine.addDecal { position = vec3(20, 0.5, 0), entity = other })
  wait()

  test.ok(engine.removeDecal(id))
  test.ok(not engine.removeDecal(id))
  test.eq(engine.decalCount(), 2)
  engine.clearDecals()
  test.eq(engine.decalCount(), 0)

  engine.setMaxDecals(2)
  test.eq(engine.maxDecals(), 2)
  for _ = 1, 4 do
    engine.addDecal { position = vec3(0, 0, 0) }
  end
  test.eq(engine.decalCount(), 2)

  test.ok(not pcall(engine.addDecal, {}), "it needs a place")
  test.ok(not pcall(engine.addDecal, { position = vec3(0, 0, 0), blend = "add" }))
  test.ok(not pcall(engine.addDecal, { position = vec3(0, 0, 0), entity = 5 }))
end)
