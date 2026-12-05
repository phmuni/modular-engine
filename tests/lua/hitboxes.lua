-- Weapon hitboxes from Lua: entity:setHitbox{ start, tip, radius, characters, layers, ignore }, sweep(active) (once per target
-- per swing), resetHitbox, removeHitbox, hasHitbox, fitHitbox, engine.create{ hitbox = ... } and physics.sweepCapsule.

test.run(function()
  local post = engine.create("Post", { model = "box", position = vec3(0.35, 1, -0.6), scale = vec3(0.2, 1, 0.2), body = "static" })
  local sword = engine.create("Sword", {
    position = vec3(0, 1, 0),
    hitbox = { start = vec3(0), tip = vec3(1, 0, 0), radius = 0.05 },
  })
  test.eq(sword:hasHitbox(), true)
  test.eq(sword:has("Hitbox"), true)
  wait(0.1)

  -- a swing that turns 120 degrees between two frames crosses the post at 60 degrees, where neither pose touches it
  test.eq(#sword:sweep(true), 0, "the pose it starts from touches nothing")
  sword.rotation = vec3(0, 120, 0)
  local hits = sword:sweep(true)
  test.eq(#hits, 1, "the swing crossed the post")
  test.eq(hits[1].entity, post)
  test.ok(hits[1].point ~= nil and hits[1].normal ~= nil and hits[1].distance >= 0, "a hit says where")
  test.eq(#sword:sweep(true), 0, "once per swing")
  sword:sweep(false) -- the swing is over
  sword.rotation = vec3(0)
  sword:sweep(true)
  sword.rotation = vec3(0, 120, 0)
  test.eq(#sword:sweep(true), 1, "the next swing hits it again")

  -- a swing with no memory of where it started only sees where it is
  sword:resetHitbox()
  sword.rotation = vec3(0)
  sword:sweep(true)
  sword:resetHitbox()
  sword.rotation = vec3(0, 120, 0)
  test.eq(#sword:sweep(true), 0, "reset forgets the previous pose")

  -- layers and characters
  local foe = engine.create("Foe", { model = "box", position = vec3(0.5, 1, 0.4), scale = vec3(0.2, 1, 0.2), body = "static", layer = "enemy" })
  local crate = engine.create("Crate", { model = "box", position = vec3(0.8, 1, 0.4), scale = vec3(0.2, 1, 0.2), body = "static" })
  local guard = engine.create("Guard", { position = vec3(0.65, 0.9, 0.9), character = true, layer = "enemy" })
  wait(0.1)
  sword:setHitbox({ start = vec3(0), tip = vec3(1, 0, 0), radius = 0.5, layers = { "enemy" }, characters = false })
  sword.rotation = vec3(0)
  local names = {}
  for _, hit in ipairs(sword:sweep(true)) do names[hit.entity.name] = true end
  test.ok(names["Foe"], "the enemy layer is hit")
  test.ok(not names["Crate"], "the default layer is not")
  test.ok(not names["Guard"], "characters = false")
  sword:sweep(false)
  sword:setHitbox({ start = vec3(0), tip = vec3(1, 0, 0), radius = 0.5, ignore = foe })
  names = {}
  for _, hit in ipairs(sword:sweep(true)) do names[hit.entity.name] = true end
  test.ok(not names["Foe"], "ignore skips an entity")
  test.ok(names["Crate"], "and nothing else")
  test.eq(pcall(sword.setHitbox, sword, { layers = { "no such layer" } }), false)

  -- the wielder's own hierarchy is never struck
  local wielder = engine.create("Wielder", { position = vec3(5, 1, 5), character = true })
  local blade = engine.create("Blade", { position = vec3(5, 1, 5), hitbox = { start = vec3(0), tip = vec3(1, 0, 0), radius = 0.3 } })
  blade:setParent(wielder)
  wait(0.1)
  test.eq(#blade:sweep(true), 0, "not the wielder")

  -- without a hitbox there is nothing to sweep; fit and remove
  test.eq(#post:sweep(true), 0)
  local pole = engine.create("Pole", { model = "models/tentacle/tentacle.glb" })
  test.eq(pole:hasHitbox(), false)
  pole:setHitbox()
  test.eq(pole:hasHitbox(), true, "fitted to the model")
  pole:removeHitbox()
  test.eq(pole:hasHitbox(), false)
  pole:setHitbox({ radius = 0.3 })
  pole:fitHitbox()
  test.eq(pole:hasHitbox(), true)

  -- the sweep on its own
  local between = physics.sweepCapsule(vec3(-3, 1, -0.6), vec3(-2, 1, -0.6), vec3(3, 1, -0.6), vec3(4, 1, -0.6), 0.1, {})
  test.ok(#between >= 1, "a capsule that slides across a body hits it")
  local first = between[1]
  test.ok(first.entity ~= nil and first.point ~= nil, "with its contact point")
end)
