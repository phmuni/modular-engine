-- Paired animations from Lua: entity:pair with its options, pairedWith, stopPair, and onPairEnded on the scripts of both

local MODEL = "../tests/fixtures/models/rootwalker.glb"
local MACHINE = "../tests/fixtures/animators/paired.json"

local function fighter(name, z)
  local body = engine.create(name, { position = vec3(0, 0.9, z), character = true,
    script = "../tests/fixtures/pair_listener.lua" })
  local model = engine.create(name .. "Model", { model = MODEL, position = vec3(0, 0, z) })
  model:setParent(body)
  model:setAnimator(MACHINE)
  return body, model
end

test.run(function()
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 0), scale = vec3(80, 1, 80), body = "static" })
  local attacker, attackerModel = fighter("Attacker", 1.5)
  local victim, victimModel = fighter("Victim", 0)
  wait(0.1)
  test.eq(attacker:pairedWith(), nil, "in no pair")

  test.ok(attacker:pair(victim, { state = "stand", targetState = "struck", offset = vec3(0, 0, -1.2), turn = 0, blend = 0.1 }))
  test.eq(attacker:pairedWith(), victim)
  test.eq(victim:pairedWith(), attacker)
  test.ok(not victim:pair(attacker), "already in one")
  wait(0.3)
  test.near(attacker.position.z - victim.position.z, 1.2, 0.02, "behind it")
  test.eq(attackerModel.animationState, "stand")
  test.eq(victimModel.animationState, "struck")
  wait(2)
  test.eq(attacker.calls, "Victim:false ", "over with its state")
  test.eq(victim.calls, "Attacker:false ")
  test.eq(attacker:pairedWith(), nil)
  wait(0.7)

  test.ok(attacker:pair(victim, { clip = "Walk", targetClip = "Idle", bringTarget = true, fade = 0, hold = false }))
  wait(0.3)
  test.near(victim.position.z - attacker.position.z, -1, 0.02, "the target was brought")
  victim:stopPair()
  test.eq(attacker:pairedWith(), nil, "let go at once")
  wait()
  wait()
  test.eq(victim.calls, "Attacker:false Attacker:true ", "and told so")

  test.ok(not attacker:pair(victim, { state = "nowhere" }), "a state that is not there")
  test.ok(not attacker:pair(victim, { bone = "nowhere" }), "nor a bone")
  test.ok(attacker:pair(victim, { bone = "Root", offset = vec3(0, 1.5, 0), bringTarget = true }))
  wait(0.4)
  test.near(victim.position.y, 1.5, 0.05, "held up by a bone")
  attacker:stopPair()
  wait(0.8)
  test.near(victim.position.y, 0.9, 0.05, "and down again")
  test.ok(attacker:pair(victim))
  victim:destroy()
  wait()
  wait()
  test.eq(attacker.calls, "Victim:false Victim:true Victim:true nobody:true ")
end)
