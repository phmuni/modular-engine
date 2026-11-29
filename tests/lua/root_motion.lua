-- Root motion from Lua: a manual play with the option (true, or { scale, rotation }), entity:rootMotionActive() on the
-- model and on the character it moves, entity:rootMotionDelta(), the move of the character being the animation's while
-- it lasts, and the options being checked. The clips are those of tests/fixtures/models/rootwalker.glb.

local MODEL = "../tests/fixtures/models/rootwalker.glb"
local MACHINE = "../tests/fixtures/animators/rootmotion.json"

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(80, 1, 80), body = "static" })
  local body = engine.create("Body", { position = vec3(0, 0.9, 0), character = true })
  local model = engine.create("Model", { model = MODEL })
  model:setParent(body)
  test.eq(model:rootMotionActive(), false, "nothing yet")
  test.eq(model:rootMotionDelta(), vec3(0))

  -- play with the option on the character's child: the capsule moves two units a second
  model:play("Walk", { fade = 0, rootMotion = true })
  wait(0.1)
  test.eq(model:rootMotionActive(), true)
  test.eq(body:rootMotionActive(), true, "the character is moved by it")
  test.near(model:rootMotionDelta().z, 2 / 60, 0.004, "a frame's worth, in the world")
  local z = body.position.z
  wait(1.0)
  test.near(body.position.z - z, 2.0, 0.06, "two units in a second")

  -- the character's own move is the animation's while it lasts
  body:move(vec3(6, 0, 0))
  wait(0.5)
  test.near(body.position.x, 0, 0.01, "a script's move is ignored")

  -- play with a table without the option: the mesh carries the movement again, the body stays
  model:play("Walk", { fade = 0 })
  wait(0.1)
  test.eq(model:rootMotionActive(), false)
  z = body.position.z
  wait(0.5)
  test.near(body.position.z, z, 0.01, "the body is not moved")

  -- scale and the older form of play (fade, loop)
  model:play("Walk", { fade = 0, rootMotion = { scale = 0.5 } })
  wait(0.1)
  z = body.position.z
  wait(1.0)
  test.near(body.position.z - z, 1.0, 0.05, "half of it")
  model:play("Idle", 0.1, true)
  wait(0.4)
  test.eq(model:rootMotionActive(), false, "an ordinary play ends it")

  -- a state machine's: "rootMotion" in the state
  model:setAnimator(MACHINE)
  model:setParam("mode", 1)
  wait(0.2)
  test.eq(model.animationState, "walk")
  test.eq(model:rootMotionActive(), true)

  local ok, message = pcall(function() model:play("Walk", { rootMotion = "yes" }) end)
  test.eq(ok, false, "an option that is not true, false or a table is an error")
  test.ok(tostring(message):find("rootMotion is true, false or", 1, true), tostring(message))
end)
