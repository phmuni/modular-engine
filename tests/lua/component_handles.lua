-- entity.transform, entity.light and entity.particles are handles that look the component up on every use: kept in a
-- variable past the entity's destruction or the component's removal, they are a Lua error with a clear message, never a
-- crash. The same syntax as ever works while the component is there.

local function failure(fn)
  local ok, message = pcall(fn)
  return ok, tostring(message)
end

test.run(function()
  -- the usual syntax
  local fx = engine.create("Fx", { position = vec3(1, 2, 3) })
  test.ok(fx.particles == nil, "no emitter yet")
  fx:addParticles()
  fx.particles.emitRate = 5
  test.eq(fx.particles.emitRate, 5)
  fx.particles.startColor = vec3(1, 0, 0)
  test.eq(fx.particles.startColor, vec3(1, 0, 0))
  test.eq(fx.transform.position, vec3(1, 2, 3))
  fx.transform.position = vec3(4, 5, 6)
  test.eq(fx.position, vec3(4, 5, 6), "the handle writes through")

  -- a handle kept while the component is removed
  local kept = fx.particles
  kept.maxParticles = 77
  test.eq(fx.particles.maxParticles, 77, "a kept handle works while the component is there")
  fx:removeParticles()
  local ok, message = failure(function() return kept.emitRate end)
  test.eq(ok, false, "reading a removed component's handle is an error")
  test.ok(message:find("the entity's ParticleEmitter is gone", 1, true), message)
  ok, message = failure(function() kept.emitRate = 1 end)
  test.eq(ok, false, "and so is writing")
  test.ok(message:find("is gone", 1, true), message)
  test.ok(fx.particles == nil, "the entity says nil again")
  fx:addParticles()
  test.eq(kept.maxParticles, 500, "a new emitter is found by the old handle (the defaults)")

  -- a handle kept while the entity is destroyed
  local emitter = fx.particles
  engine.loadScene("../tests/fixtures/scenes/legacy_lights_v1.json") -- replaces the scene: the entities in it are gone
  local frames = 0
  while engine.isLoadingScene() and frames < 300 do
    wait()
    frames = frames + 1
  end
  local lamp = engine.find("Lamp")
  local light = lamp.light
  local transform = lamp.transform
  test.ok(light ~= nil, "the lamp has a light")
  light.intensity = 2
  test.near(light.intensity, 2)
  lamp:destroy()
  wait()
  ok, message = failure(function() return light.intensity end)
  test.eq(ok, false)
  test.ok(message:find("the entity's Light is gone", 1, true), message)
  ok, message = failure(function() transform.position = vec3(0) end)
  test.eq(ok, false)
  test.ok(message:find("the entity's Transform is gone", 1, true), message)
  ok, message = failure(function() return emitter.count end)
  test.eq(ok, false)
  test.ok(message:find("the entity's ParticleEmitter is gone", 1, true), message)

  -- many cycles with handles kept: slots are reused, and an old handle is never another entity's
  local old = {}
  for i = 1, 300 do
    local e = engine.create("Cycle" .. i, { position = vec3(i, 0, 0) })
    e:addParticles()
    old[#old + 1] = { particles = e.particles, transform = e.transform, id = i }
    e.particles.emitRate = i
    if i % 2 == 0 then
      e:destroy()
    else
      e:removeParticles()
    end
    if i % 20 == 0 then
      wait()
    end
  end
  wait()
  local dead = 0
  for _, handles in ipairs(old) do
    local fine, _ = pcall(function() return handles.particles.emitRate end)
    if fine then
      dead = dead + 1000
    end
    local transformOk = pcall(function() return handles.transform.position end)
    if handles.id % 2 == 0 and transformOk then
      dead = dead + 1000
    end
  end
  test.eq(dead, 0, "every stale handle is an error")
  -- the entities that were kept (odd ones) still answer through their handles
  local live = engine.find("Cycle1")
  test.ok(live ~= nil)
  test.eq(old[1].transform.position, vec3(1, 0, 0), "a handle of an entity that is still there works")
  test.eq(old[2].transform ~= nil, true)
  local fine = pcall(function() return old[1].particles.emitRate end)
  test.eq(fine, false, "its emitter was removed")
end)
