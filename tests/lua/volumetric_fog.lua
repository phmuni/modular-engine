-- volumetric_fog: engine.setVolumetricFog changes only the fields given and turns it on and off, and its quality is one
-- of four words; frames are drawn with each.

test.run(function()
  wait()
  test.eq(engine.volumetricFog().enabled, false, "off by default")
  engine.setVolumetricFog { density = 0.05, color = vec3(1, 0.5, 0.25) }
  local fog = engine.volumetricFog()
  test.eq(fog.enabled, true, "a table turns it on")
  test.near(fog.density, 0.05, 1e-6)
  test.near(fog.color.y, 0.5, 1e-6)
  test.near(fog.anisotropy, 0.5, 1e-6, "untouched")
  wait()
  engine.setVolumetricFog { height = 2, falloff = 0.2, anisotropy = 0.1, distance = 30, ambient = 0.5 }
  fog = engine.volumetricFog()
  test.near(fog.density, 0.05, 1e-6, "kept")
  test.near(fog.height, 2, 1e-6)
  test.near(fog.falloff, 0.2, 1e-6)
  test.near(fog.anisotropy, 0.1, 1e-6)
  test.near(fog.distance, 30, 1e-6)
  test.near(fog.ambient, 0.5, 1e-6)

  test.eq(engine.volumetricFogQuality(), "medium")
  for _, quality in ipairs { "low", "high", "off", "medium" } do
    engine.setVolumetricFogQuality(quality)
    test.eq(engine.volumetricFogQuality(), quality)
    wait()
  end
  test.eq(pcall(engine.setVolumetricFogQuality, "ultra"), false, "not one of them")
  test.eq(pcall(engine.setVolumetricFog, 3), false, "a table or false")

  -- With temporal antialiasing, whose pattern turns
  engine.setTaa(true)
  wait()
  wait()
  test.eq(engine.taa(), true)
  engine.setVolumetricFog(false)
  test.eq(engine.volumetricFog().enabled, false)
  test.near(engine.volumetricFog().density, 0.05, 1e-6, "its settings are kept")
  wait()
end)
