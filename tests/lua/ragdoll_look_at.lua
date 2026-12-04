-- entity:ragdoll(on, { impulse, at, blendBack }), entity:isRagdoll(), entity:lookAt(target, options) and
-- entity:isLookingAt() from Lua, on the knight (assets/models/knight) hung under a capsule like the example scene.

local MODEL = "models/knight/knight.glb"
local MACHINE = "../tests/fixtures/animators/footik.json"

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(80, 1, 80), body = "static" })
  local body = engine.create("Body", { position = vec3(0, 1.0, 0), character = true })
  local model = engine.create("Model", { model = MODEL, position = vec3(0, 0.1, 0), scale = vec3(0.8, 0.8, 0.8) })
  model:setParent(body)
  model:setAnimator(MACHINE)
  wait(1.0)
  test.eq(model:isRagdoll(), false)
  test.eq(body.onGround, true)

  -- look-at: a point, an entity, nil
  test.eq(model:isLookingAt(), false)
  model:lookAt(vec3(5, 1.6, 0), { maxAngle = 50, speed = 20, bones = { "head" } })
  test.eq(model:isLookingAt(), true)
  local marker = engine.create("Marker", { model = "sphere", position = vec3(0, 1.6, 4), scale = vec3(0.2, 0.2, 0.2) })
  model:lookAt(marker, { weight = 0.5, offset = vec3(0, 0.1, 0) })
  test.eq(model:isLookingAt(), true)
  wait(0.3)
  model:lookAt(nil)
  test.eq(model:isLookingAt(), false)
  wait(0.3)
  local ok, message = pcall(function() model:lookAt("the player") end)
  test.eq(ok, false, "a target that is not a vec3, an entity or nil is an error")
  test.ok(tostring(message):find("lookAt: the target is", 1, true), tostring(message))

  -- ragdoll: on from the character or from the model, with a push; the capsule follows the hips
  local before = body.position
  test.eq(body:ragdoll(true, { impulse = vec3(0, 0, 150), at = vec3(0, 1.2, 0) }), true)
  test.eq(body:isRagdoll(), true)
  test.eq(model:isRagdoll(), true, "asked of the model, the character, either")
  wait(1.5)
  test.ok(body.position.z - before.z > 0.2, "it went the way of the push")
  test.eq(body.onGround, false, "the controller is out of the world while it is limp")

  -- off: blends back, the character stands where it ended
  test.eq(model:ragdoll(false, { blendBack = 0.4 }), true)
  test.eq(model:isRagdoll(), false)
  wait(1.5)
  test.eq(body.onGround, true)
  test.near(body.position.y, 0.95, 0.1, "on the ground again")

  -- no skinned model: refused, and the options are checked
  local box = engine.create("Box", { model = "box", position = vec3(3, 1, 0) })
  test.eq(box:ragdoll(true), false)
  test.eq(box:isRagdoll(), false)
end)
