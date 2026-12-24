-- Hurtboxes from Lua: entity:setHurtboxes{ scale, bones }, removeHurtboxes, setHurtboxEnabled, isHurtboxEnabled,
-- hurtboxBones, engine.create{ hurtboxes = ... }, and the switch `hurtboxes` of the ragdoll settings, where it was
-- before. The model is the knight (assets/models/knight) hung under a capsule.

local MODEL = "models/knight/knight.glb"

test.run(function()
  local body = engine.create("Body", {
    position = vec3(0, 1.0, 0),
    character = true,
    hurtboxes = { scale = 1.2, bones = { head = false, ["upperarm.l"] = { start = vec3(0, 0, 0), tip = vec3(0, 0.2, 0), radius = 0.1 } } },
  })
  test.eq(body:has("Hurtboxes"), true, "engine.create{ hurtboxes = ... } adds the component")
  test.eq(#body:hurtboxBones(), 0, "no animated model yet")
  test.eq(body:setHurtboxEnabled("head", true), false, "so no bone to turn on")
  local model = engine.create("Model", { model = MODEL, position = vec3(0, 0.1, 0), scale = vec3(0.8, 0.8, 0.8) })
  model:setParent(body)
  wait(0.1)
  test.eq(#body:hurtboxBones() > 10, true, "a bone each")
  test.eq(body:isHurtboxEnabled("head"), false, "off from the start")
  test.eq(body:isHurtboxEnabled("upperarm.l"), true)
  test.eq(body:setHurtboxEnabled("head", true), true)
  test.eq(body:isHurtboxEnabled("head"), true, "on again")
  test.eq(body:setHurtboxEnabled("tail", false), false, "no such bone")
  test.eq(body:isHurtboxEnabled("tail"), false)

  body:setHurtboxes()
  test.eq(body:isHurtboxEnabled("head"), true, "without a table: as fitted")
  test.eq(pcall(body.setHurtboxes, body, { bones = { head = 3 } }), false, "neither on or off nor a capsule")
  test.eq(pcall(body.setHurtboxes, body, { bones = { head = { tip = vec3(0, 1, 0) } } }), false, "half a capsule")
  test.eq(pcall(body.setHurtboxes, body, { bones = { "head" } }), false, "a list instead of names")
  body:removeHurtboxes()
  test.eq(body:has("Hurtboxes"), false)
  body:removeHurtboxes()

  -- The older way
  body:setRagdollSettings({ hurtboxes = true })
  test.eq(body:has("Hurtboxes"), true, "the ragdoll settings' switch adds the component")
  body:setHurtboxEnabled("head", false)
  body:setRagdollSettings({ massScale = 2, hurtboxes = true })
  test.eq(body:isHurtboxEnabled("head"), false, "and leaves one that is there as it is")
  body:setRagdollSettings({ massScale = 3 })
  test.eq(body:has("Hurtboxes"), true, "not named: not touched")
  body:setRagdollSettings({ hurtboxes = false })
  test.eq(body:has("Hurtboxes"), false)
  local other = engine.create("Other", { position = vec3(4, 1, 0), character = true, ragdoll = { hurtboxes = true } })
  test.eq(other:has("Hurtboxes"), true)
end)
