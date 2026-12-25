-- Behavior trees from Lua (docs/ai.md): the functions of the script's `behavior` table, setBehavior / behavior /
-- enableBehavior / behaviorEnabled, memory / setMemory and engine.create{ behavior = ... }

local function said()
  local text = table.concat(game.log, ", ")
  game.log = {}
  return text
end

test.run(function()
  game.log = {}
  local prey = engine.create("Prey", { position = vec3(20, 0, 0), tags = { "prey" } })
  local guard = engine.create("Guard", {
    script = "../tests/fixtures/behaviors/guard.lua",
    behavior = "../tests/fixtures/behaviors/guard.behavior.json",
  })
  test.ok(guard:setMemory("reach", 2), "a memory before its first turn")
  test.ok(guard:has("Behavior"))
  test.ok(guard:behaviorEnabled())
  wait(0.1)
  test.eq(said(), "rest", "nothing near")

  prey.position = vec3(5, 0, 0)
  wait(0.1)
  test.eq(said(), "stop rest, stalk", "the interrupted action's script hears of it")

  prey.position = vec3(1, 0, 0)
  wait(0.1)
  test.eq(said(), "stop stalk, strike axe", "with the memory its onStart wrote")
  prey.position = vec3(20, 0, 0)
  guard.hurt = true
  wait(0.2)
  test.eq(said(), "", "`finish`: nothing interrupts the strike")
  guard.trapped = true
  wait(0.4)
  test.eq(said(), "hit, trapped, rest", "an action that returns false failed")
  guard.trapped = false
  wait(1.2)
  test.ok(said():find("^stop rest, flee, "), "tried again a while later")
  guard.hurt = false
  wait(0.1)
  said()

  -- Off and on
  guard:enableBehavior(false)
  test.eq(said(), "stop rest", "it ends at once")
  test.ok(not guard:behaviorEnabled())
  wait(0.2)
  test.eq(said(), "")
  guard:enableBehavior(true)
  wait(0.1)
  test.eq(said(), "rest")

  -- Memory
  test.eq(guard:memory("weapon"), "axe")
  test.eq(guard:memory("nothing"), nil)
  guard:setMemory("friend", prey)
  test.eq(guard:memory("friend"), prey)
  guard:setMemory("place", vec3(1, 2, 3))
  test.eq(guard:memory("place"), vec3(1, 2, 3))
  guard:setMemory("angry", true)
  test.eq(guard:memory("angry"), true)
  guard:setMemory("angry", nil)
  test.eq(guard:memory("angry"), nil)
  test.ok(not guard:setMemory("reach", 0 / 0), "a number that is not finite is refused")
  test.eq(guard:memory("reach"), 2)
  test.ok(not prey:setMemory("reach", 1), "no Behavior, no memory")
  test.ok(not pcall(function() guard:setMemory("list", {}) end), "a table is an error")

  -- Another tree keeps the memory; none takes the component off
  test.eq(guard:behavior(), "../tests/fixtures/behaviors/guard.behavior.json")
  guard:setBehavior("../tests/fixtures/behaviors/counter.behavior.json")
  test.eq(said(), "stop rest")
  wait(0.1)
  test.eq(guard:memory("weapon"), "axe")
  guard:setBehavior("")
  test.ok(not guard:has("Behavior"))
  test.eq(guard:behavior(), "")

  -- A walker: the patrol's points are its own
  engine.create("Floor", { model = "box", position = vec3(0, -0.5, 30), scale = vec3(30, 1, 10), body = "static" })
  engine.create("PostA", { position = vec3(-3, 0, 30) })
  engine.create("PostB", { position = vec3(3, 0, 30) })
  wait()
  test.ok(nav.build({ agentRadius = 0.35, agentHeight = 1.8 }))
  local walker = engine.create("Walker", { position = vec3(0, 0, 30), agent = { stoppingDistance = 0.4 } })
  walker:setBehavior("../tests/fixtures/behaviors/walker.behavior.json")
  walker:setMemory("round", "PostA, PostB")
  walker:setMemory("place", "there")
  local left, right = false, false
  for _ = 1, 50 do
    wait(0.1)
    left = left or walker.position.x < -2.4
    right = right or (left and walker.position.x > 2.4)
  end
  test.ok(left and right, "it went to one point and then to the other")
  test.eq(walker:memory("rounds"), "there", "a `set` with another memory's value")

  -- An action may destroy its own entity, and an error in one stops that script alone
  local bomb = engine.create("Bomb", {
    script = "../tests/fixtures/behaviors/guard.lua",
    behavior = "../tests/fixtures/behaviors/guard.behavior.json",
  })
  bomb:setMemory("reach", 0)
  bomb.hurt, bomb.explodes = true, true
  wait(0.1)
  test.ok(not bomb.valid, "it is gone")
  said()
  test.expectError("it stumbled")
  local clumsy = engine.create("Clumsy", {
    script = "../tests/fixtures/behaviors/guard.lua",
    behavior = "../tests/fixtures/behaviors/guard.behavior.json",
  })
  clumsy:setMemory("reach", 0)
  clumsy.hurt, clumsy.stumbles = true, true
  wait(0.3)
  test.eq(said(), "flee", "the error is said once")
end)
