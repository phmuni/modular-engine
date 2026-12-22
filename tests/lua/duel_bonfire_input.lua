-- The duel's bonfire: lit once, then rested at; a dead guard stays dead over a scene load, where it fell, until a rest or
-- the player's death brings it back; and the player comes back to the last bonfire. (Slots live in memory in tests.)

local Checkpoint = require("games/duel/scripts/world/checkpoint")

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, tap = Arena.waitFor, Arena.tap

test.run(function()
  local player, guard = Arena.load()
  guard.sightRange = 0.1 -- nobody fights here
  local bonfire = engine.find("Bonfire")
  test.eq(Checkpoint.get(), nil, "none yet")
  test.ok(not bonfire.lit)
  test.eq(bonfire.light.dimmer, 0)

  -- Out of reach the key does nothing
  tap("E")
  wait(0.1)
  test.ok(not bonfire.lit)

  -- The first use lights it, and makes it the place to come back to; it does not rest
  player.position = vec3(-6, 0.95, 53.2)
  wait(0.3)
  test.eq(player.hud.prompt, "E   Light the bonfire")
  tap("E")
  wait(0.1)
  test.ok(bonfire.lit and not player.resting)
  test.eq(bonfire.light.dimmer, 1)
  test.near(Checkpoint.get(), player.position, 0.05)

  -- A guard killed stays dead when its scene is loaded again, and lies where it fell
  guard.position = vec3(8, 0.95, 40)
  wait(0.2)
  guard.duelist:receive({ damage = 1000 }, player)
  wait(1)
  engine.loadScene("games/duel/scenes/arena.json")
  waitFor(function()
    guard, bonfire = engine.find("Guard"), engine.find("Bonfire")
    return not engine.isLoadingScene() and guard and guard.duelist and bonfire and bonfire.use
  end, 5, "the arena again")
  wait(0.5)
  test.eq(guard.state, "down")
  test.ok(guard.duelist.fighter:dead())
  test.ok(guard.duelist.model:isRagdoll() and guard.duelist.model.visible)
  test.near(guard.position.x, 8, 1)
  test.ok(not guard:hasTag("lockable"))
  test.ok(bonfire.lit, "a lit bonfire stays lit")

  -- A rest: the player is whole and cannot be hurt meanwhile, and the guard is back at its post
  player.position = vec3(-6, 0.95, 53.2)
  wait(0.3)
  player.duelist.fighter.health = 10
  tap("E")
  waitFor(function() return player.resting end, 0.5, "the rest")
  test.eq(player.duelist:receive({ damage = 50 }, guard), "dodged")
  waitFor(function() return not player.resting end, 2, "the rest to end")
  test.eq(player.duelist.fighter.health, 100)
  test.eq(guard.duelist.fighter.health, guard.duelist.fighter.maxHealth)
  test.eq(guard:savedState("dead"), nil)
  test.near(guard.position, guard.start, 0.6)
  test.ok(guard:hasTag("lockable") and guard.state ~= "down")
  test.eq(player.duelist:receive({ damage = 1 }, guard), "hit", "it can be hurt again")

  -- Dead, the player comes back at the bonfire and not where the level starts; the dead guard comes back too
  guard.duelist:receive({ damage = 1000 }, player)
  player.position = vec3(5, 0.95, 45)
  player.respawnTime = 0.3
  wait(0.2)
  -- (the others first: the engine waits for the areas around the last one to teleport, which has to be the player)
  local returned, where = guard.duelist.onPlayerReturned, nil
  guard.duelist.onPlayerReturned = function()
    where = player.position
    returned()
  end
  player.duelist:receive({ damage = 1000 }, guard)
  wait(1)
  guard.duelist.onPlayerReturned = returned
  test.ok(where and where:distance(Checkpoint.get()) > 3, "the world rests before the player is moved")
  test.ok(not player.dead)
  test.near(player.position, Checkpoint.get(), 0.3)
  test.ok(not guard.duelist.fighter:dead())

  -- A guard in the middle of a chase forgets it
  guard.position = vec3(12, 0.95, 30)
  guard.sightRange, guard.sightAngle = 100, 360
  waitFor(function() return guard.state == "chase" and guard:agentState() == "moving" end, 3, "the chase")
  guard.sightRange = 0.1
  Checkpoint.restWorld()
  wait(1.5)
  test.eq(guard.state, "patrol")
  test.near(guard.position, guard.start, 0.3, "it stays at its post")

  -- The game started again: the scene is entered at the bonfire
  player.position = vec3(5, 0.95, 45)
  player.scene = nil
  wait(0.2)
  test.near(player.position, Checkpoint.get(), 0.1)

  -- Forgotten by a rest while it is not loaded: alive when its scene comes back
  guard.duelist:receive({ damage = 1000 }, player)
  wait(0.1)
  save.respawn()
  engine.loadScene("games/duel/scenes/arena.json")
  waitFor(function()
    guard = engine.find("Guard")
    return not engine.isLoadingScene() and guard and guard.duelist
  end, 5, "the arena a third time")
  test.ok(not guard.duelist.fighter:dead())
end)
