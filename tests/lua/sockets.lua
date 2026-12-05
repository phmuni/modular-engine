-- Bone sockets from Lua: entity:attachTo(model, "bone", { offset, rotation, scale, keepWorld }), attachTo(nil) and
-- detach(), attachedBone(), bones(), engine.create{ socket = { target, bone, ... } } and per-part visibility. The model
-- is tentacle.glb: joints Joint0..Joint3 and a cube "Tip" hanging from the last one, swaying in its "Sway" clip.

local MODEL = "models/tentacle/tentacle.glb"

test.run(function()
  local model = engine.create("Tentacle", { model = MODEL, position = vec3(1, 0, 2), rotation = vec3(0, 30, 0) })
  model:play("Sway", 0, true)

  -- the bones of the skeleton
  local bones = model:bones()
  local has = {}
  for _, name in ipairs(bones) do has[name] = true end
  test.ok(has["Joint0"] and has["Joint3"] and has["Tip"], "the skeleton's bones are listed")
  test.eq(#engine.create("Plain", { model = "box" }):bones(), 0, "a model with no skeleton has none")

  -- attached: it sits on the bone, follows it, and says which
  local ball = engine.create("Ball", { model = "sphere", scale = vec3(0.2) })
  test.eq(ball:attachedBone(), "", "free")
  test.eq(ball:attachTo(model, "Joint3"), true)
  test.eq(ball:attachedBone(), "Joint3")
  test.eq(ball:parent(), model, "the model is its parent")
  wait(0.1)
  local first = ball.position
  local farthest = 0
  for _ = 1, 60 do
    wait(1 / 60)
    farthest = math.max(farthest, (ball.position - first):length())
  end
  test.ok(farthest > 0.05, "it moves with the bone")

  -- offset, rotation and scale are relative to the bone; a failed attach says so and changes nothing
  local nudged = engine.create("Nudged", { model = "sphere" })
  test.eq(nudged:attachTo(model, "Joint2", { offset = vec3(0.5, 0, 0), rotation = vec3(0, 90, 0), scale = vec3(0.1) }), true)
  test.near(nudged.scale, vec3(0.1), 1e-3, "the scale it was given")
  local other = engine.create("Other", { model = "sphere" })
  test.eq(other:attachTo(model, "no such bone"), false)
  test.eq(other:attachedBone(), "")
  test.eq(other:attachTo(engine.create("Plain2", { model = "box" }), "Joint0"), false, "no skeleton there")

  -- keepWorld: it stays where it was
  local kept = engine.create("Kept", { model = "sphere", position = vec3(3, 1, 1), scale = vec3(0.3) })
  test.eq(kept:attachTo(model, "Joint3", { keepWorld = true }), true)
  test.near(kept.position, vec3(3, 1, 1), 1e-3, "keeps its place")

  -- detach (and attachTo(nil)) keep the place in the world
  wait(0.2)
  local where = ball.position
  ball:detach()
  test.eq(ball:attachedBone(), "")
  test.eq(ball:parent(), nil, "no parent any more")
  wait(0.3)
  test.near(ball.position, where, 1e-3, "it stays where the bone left it")
  nudged:attachTo(nil)
  test.eq(nudged:attachedBone(), "")

  -- created on a bone
  local made = engine.create("Made", {
    model = "sphere",
    scale = vec3(0.2),
    socket = { target = model, bone = "Joint1", offset = vec3(0, 0.1, 0) },
  })
  test.eq(made:attachedBone(), "Joint1")
  test.eq(made:parent(), model)
  local viaPosition = engine.create("Via", { model = "sphere", socket = { target = model, bone = "Joint2" }, position = vec3(0, 0.2, 0) })
  test.eq(viaPosition:attachedBone(), "Joint2")
  test.eq(viaPosition:has("Parent"), true)
  test.eq(pcall(engine.create, "Bad", { socket = { target = model } }), false, "a socket needs its bone")

  -- parts: hide one, the others stay
  test.eq(model:isVisible("Tip"), true)
  model:setVisible(false, "Tip")
  test.eq(model:isVisible("Tip"), false)
  test.eq(model:isVisible("Tube"), true)
  test.eq(model:isVisible(1), false, "by number too")
  test.eq(model:isVisible(), true, "the entity is still shown")
  test.eq(model.visible, true)
  model:setVisible(true, 1)
  test.eq(model:isVisible("Tip"), true)
  model:setVisible(false)
  test.eq(model:isVisible(), false)
  test.eq(model:isVisible(0), false, "a hidden entity shows no part")
  model:setVisible(true)

  -- the model going away takes its sockets
  model:destroy()
  wait(0.1)
  test.eq(made.valid, false, "a socket goes with the model it hangs from")
end)
