-- Reverb zones from a script: entity:setReverbZone with a preset and overrides, wrong values refused, sound.reverb
-- following the camera into the zone and fading once the zone is gone. The mix is smoothed on the wall clock, which
-- runs far slower than the frames here: the settled values are checked from C++ (audioReverbTests.cpp).

test.run(function()
  camera.lookAt(vec3(0, 1.5, 0), vec3(0, 1.5, -1))
  local cave = engine.create("Cave", { position = vec3(40, 1.5, 0) })
  cave:setReverbZone{ preset = "cave", radius = 6, blendDistance = 2 }
  test.ok(cave:has("ReverbZone"), "the zone is on the entity")

  local ok, err = pcall(function() cave:setReverbZone{ preset = "stadium" } end)
  test.eq(ok, false, "an unknown preset is refused")
  test.ok(tostring(err):find("stadium", 1, true) ~= nil, "naming it: " .. tostring(err))
  ok = pcall(function() cave:setReverbZone{ wet = 0 / 0 } end)
  test.eq(ok, false, "NaN is refused")

  wait(0.2)
  test.eq(sound.reverb().wet, 0, "far from the cave: dry")

  camera.lookAt(vec3(40, 1.5, 0), vec3(40, 1.5, -1))
  wait(0.5)
  local now = sound.reverb()
  test.ok(now.wet > 0 and now.wet <= 0.55, "inside the cave: fading in toward its wet, at " .. now.wet)
  test.near(now.roomSize, 0.95, 0.001, "in its room from the start")
  test.near(now.damping, 0.25, 0.001, "with its damping")

  cave:removeReverbZone()
  test.ok(not cave:has("ReverbZone"), "removed")
  local before = sound.reverb().wet
  wait(0.5)
  test.ok(sound.reverb().wet < before, "and the reverb fades out")
end)
