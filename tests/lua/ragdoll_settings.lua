-- Ragdoll settings from Lua: entity:setRagdollSettings{ asset, massScale, startLimp, blendBack }, removeRagdollSettings,
-- has("Ragdoll"), engine.create{ ragdoll = ... } and the blend a get-up takes without a blendBack, on the knight
-- (assets/models/knight) hung under a capsule like the ragdoll script does.

local MODEL = "models/knight/knight.glb"
local MACHINE = "../tests/fixtures/animators/footik.json"

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(80, 1, 80), body = "static" })
  local body = engine.create("Body", {
    position = vec3(0, 1.0, 0),
    character = true,
    ragdoll = { startLimp = true, blendBack = 0.3 },
  })
  local model = engine.create("Model", { model = MODEL, position = vec3(0, 0.1, 0), scale = vec3(0.8, 0.8, 0.8) })
  model:setParent(body)
  model:setAnimator(MACHINE)
  test.eq(body:has("Ragdoll"), true, "engine.create{ ragdoll = ... } adds the component")
  test.eq(model:isRagdoll(), false, "not limp before the game runs it")
  wait(0.5)
  test.eq(model:isRagdoll(), true, "startLimp made it go limp")

  -- A get-up without blendBack takes the component's 0.3 s; the bodies are gone at once
  test.eq(model:ragdoll(false), true)
  test.eq(model:isRagdoll(), false)
  wait(0.1)
  test.eq(model:isRagdoll(), false, "still blending back")
  wait(0.5)
  test.eq(model:isRagdoll(), false, "and standing again")

  -- Adding, updating and removing the settings of another character
  local other = engine.create("Other", { position = vec3(4, 1.0, 0), character = true })
  test.eq(other:has("Ragdoll"), false)
  other:setRagdollSettings({ massScale = 2, startLimp = false })
  test.eq(other:has("Ragdoll"), true)
  other:setRagdollSettings({ massScale = 3 })
  other:removeRagdollSettings()
  test.eq(other:has("Ragdoll"), false, "removed")
  other:removeRagdollSettings()
  test.eq(other:has("Ragdoll"), false, "removing twice is harmless")
end)
