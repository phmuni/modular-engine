-- Audio occlusion Lua bindings: entity.audioOcclusion, sound.playAt options table,
-- sound.setOcclusion/occlusion, sound.setOcclusionLayers/occlusionLayers, and type errors.

test.run(function()
  -- Global occlusion defaults to true
  test.eq(sound.occlusion(), true)
  sound.setOcclusion(false)
  test.eq(sound.occlusion(), false)
  sound.setOcclusion(true)
  test.eq(sound.occlusion(), true)

  -- Global occlusion layers
  local initial = sound.occlusionLayers()
  test.ok(#initial >= 7, "all built-in layers are enabled by default")
  sound.setOcclusionLayers({ "default", "static" })
  local filtered = sound.occlusionLayers()
  test.eq(#filtered, 2)
  test.eq(filtered[1], "default")
  test.eq(filtered[2], "static")

  -- Wrong types / unknown layer names fail with clear errors
  local ok, err = pcall(sound.setOcclusionLayers, "default")
  test.eq(ok, false, "non-table layer list is refused")
  test.ok(tostring(err):find("list", 1, true) ~= nil)

  ok, err = pcall(sound.setOcclusionLayers, { 123 })
  test.eq(ok, false, "non-string layer entry is refused")
  test.ok(tostring(err):find("string", 1, true) ~= nil)

  ok, err = pcall(sound.setOcclusionLayers, { "no_such_layer" })
  test.eq(ok, false, "unknown layer name is refused")
  test.ok(tostring(err):find("no_such_layer", 1, true) ~= nil)

  -- sound.playAt with and without options table
  local h1 = sound.playAt("sounds/laser.wav", vec3(0, 0, -5), 0.5, 1.0)
  test.ok(h1 ~= 0)
  local h2 = sound.playAt("sounds/laser.wav", vec3(0, 0, -5), 0.5, 1.0, { occlusion = false })
  test.ok(h2 ~= 0)
  local h3 = sound.playAt("sounds/laser.wav", vec3(0, 0, -5), 0.5, 1.0, { occlusion = true })
  test.ok(h3 ~= 0)

  ok, err = pcall(sound.playAt, "sounds/laser.wav", vec3(0, 0, -5), 0.5, 1.0, "bad")
  test.eq(ok, false, "non-table options is refused")
  test.ok(tostring(err):find("table", 1, true) ~= nil)

  ok, err = pcall(sound.playAt, "sounds/laser.wav", vec3(0, 0, -5), 0.5, 1.0, { occlusion = "yes" })
  test.eq(ok, false, "non-boolean occlusion option is refused")
  test.ok(tostring(err):find("boolean", 1, true) ~= nil)

  -- entity.audioOcclusion property (read and write)
  local e = engine.create("Radio", { position = vec3(0, 1, -5) })
  test.eq(e.audioOcclusion, false, "entity without AudioSource returns false")
  -- Entity with an AudioSource loaded from the demo scene
  engine.loadScene("scenes/audio_occlusion.json")
  local frames = 0
  while engine.isLoadingScene() and frames < 300 do
    wait(0)
    frames = frames + 1
  end
  local beacon = engine.find("Beacon Sound")
  test.ok(beacon ~= nil and beacon.valid)
  test.eq(beacon.audioOcclusion, true)
  beacon.audioOcclusion = false
  test.eq(beacon.audioOcclusion, false)
  beacon.audioOcclusion = true
  test.eq(beacon.audioOcclusion, true)
end)
