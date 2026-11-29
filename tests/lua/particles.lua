-- An entity's ParticleEmitter from Lua: fields read and write, burst emits at once (the emitter active or not),
-- clearParticles, and adding and removing the component.

test.run(function()
  local fx = engine.create("Fx", { position = vec3(0, 1, 0) })
  test.ok(fx.particles == nil, "no emitter yet")
  test.eq(fx:has("ParticleEmitter"), false)
  fx:burst(5) -- without an emitter: nothing, no error
  fx:clearParticles()

  local p = fx:addParticles()
  test.eq(fx:has("ParticleEmitter"), true)
  test.ok(fx:addParticles() ~= nil, "adding again returns the one it has")
  test.eq(fx.particles.maxParticles, 500, "the defaults")
  test.eq(p.active, true)

  -- Fields
  p.active = false
  p.emitRate = 40
  p.lifetime = 3
  p.speed = 5
  p.size = 0.3
  p.gravity = vec3(0, -9, 0)
  p.spread = 0.25
  p.maxParticles = 50
  p.shape = "sphere"
  p.radius = 0.5
  p.additive = false
  test.eq(fx.particles.active, false)
  test.eq(fx.particles.emitRate, 40)
  test.eq(fx.particles.lifetime, 3)
  test.eq(fx.particles.gravity, vec3(0, -9, 0))
  test.eq(fx.particles.maxParticles, 50)
  test.eq(fx.particles.shape, "sphere")
  test.eq(fx.particles.additive, false)
  test.ok(not pcall(function() p.shape = "cube" end), "a shape that is not one is an error")
  test.eq(p.shape, "sphere", "and changes nothing")

  -- Colors: rgb as a vec3, the alpha apart, so setting the color keeps the alpha
  p.startColor = vec3(1, 0.5, 0.25)
  test.eq(p.startColor, vec3(1, 0.5, 0.25))
  test.near(p.startAlpha, 1, 0.001, "the default start alpha stays")
  p.endAlpha = 0.4
  p.endColor = vec3(0, 0, 1)
  test.near(p.endAlpha, 0.4, 0.001, "setting the color kept the alpha")
  p.startAlpha = 0.5
  test.near(p.startAlpha, 0.5)
  test.eq(p.startColor, vec3(1, 0.5, 0.25))

  -- burst emits at once, though the emitter is not active
  test.eq(p.count, 0)
  fx:burst(20)
  test.eq(p.count, 20)
  wait(0.1)
  test.eq(p.count, 20, "an inactive emitter emits nothing by itself, and its particles live on")
  fx:burst(100)
  test.eq(p.count, 50, "burst stops at maxParticles")
  fx:clearParticles()
  test.eq(p.count, 0)

  -- Active, it emits by itself; burst adds to that
  p.active = true
  p.emitRate = 200
  wait(0.15)
  test.ok(p.count > 5, "active emitters emit")
  fx:clearParticles()
  test.eq(p.count, 0)
  p.active = false
  fx:burst(7)
  test.eq(p.count, 7)

  -- Removing it
  fx:removeParticles()
  test.eq(fx:has("ParticleEmitter"), false)
  test.ok(fx.particles == nil)
  fx:burst(3)
  fx:destroy()
  test.ok(not fx.valid)
  fx:burst(3) -- on a destroyed entity: nothing
  test.ok(fx:addParticles() == nil)
end)
