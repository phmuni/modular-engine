-- The duel's boss: asleep behind its fog, which only opens to whoever walks through it and closes until one is dead; its
-- second phase; whole and asleep again when the player dies; and gone for good, fog
-- included, once beaten. (Slots live in memory in tests.)

local Checkpoint = require("games/duel/scripts/world/checkpoint")

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, tap = Arena.waitFor, Arena.tap

test.run(function()
  local player, boss = Arena.load("arena_boss", "Boss")
  local gate = engine.find("Fog Gate")
  local me, foe = player.duelist, boss.duelist

  -- The fog is solid, and the boss sleeps behind it
  player.position, player.rotation = vec3(0, 0.95, 47), vec3(0, 0, 0)
  wait(0.3)
  input.simulateKey("W", true)
  wait(1.2)
  input.simulateKey("W", false)
  test.ok(player.position.z > 45.4, "the fog stops it: " .. player.position.z)
  test.eq(boss.state, "asleep")
  test.ok(not boss:hasTag("lockable") and not player.hud.boss)

  player.position = vec3(2.2, 0.95, 45.8)
  wait(0.2)
  test.eq(player.hud.prompt, "", "not beside the doorway")
  player.position = vec3(1.2, 0.95, 46.5)
  wait(0.2)

  local function enter()
    waitFor(function() return player.hud.prompt == "E   Walk through the fog" end, 1, "the prompt")
    tap("E")
    wait(0.2)
    test.ok(player.crossing)
    test.eq(me:receive({ damage = 50 }, boss), "dodged", "nothing hurts it on the way")
    waitFor(function() return not player.crossing end, 3, "it to be through")
  end
  enter()
  test.ok(player.position.z < 44, "on the other side")
  test.near(player.position.x, 0, 0.1, "by the middle")
  test.eq(boss.state, "fight")
  wait(0.1)
  test.ok(player.hud.boss and player.hud.foe)
  test.eq(player.hud.foeName, boss.title)
  test.eq(camera.lockTarget(), boss)
  test.eq(me:receive({ damage = 1 }, boss), "hit", "it can be hurt again")
  test.ok(gate.wall.valid, "closed behind it")
  test.eq(gate:prompt(player), nil)

  -- Its poise broken, it is open: a blow counts for more
  boss.pauseLeft = 1e6
  me.untouchable = true
  test.eq(foe:receive({ damage = 1, poise = 1000 }, player), "staggered")
  test.ok(foe.performer:doing("guardBroken"))
  foe.fighter.health = foe.fighter.maxHealth
  foe:receive({ damage = 10 }, player)
  test.eq(foe.fighter.health, foe.fighter.maxHealth - 15)

  -- Half its health gone: a roar nothing hurts it in, and the second phase
  waitFor(function() return not foe.performer:busy() end, 3, "it to recover")
  test.eq(boss.phase, 1)
  foe.fighter.health = foe.fighter.maxHealth * 0.5
  waitFor(function() return boss.state == "rage" end, 1, "the roar")
  test.eq(foe:receive({ damage = 50 }, player), "dodged")
  waitFor(function() return boss.state == "fight" end, 3, "the second phase")
  test.eq(boss.phase, 2)
  test.eq(foe:receive({ damage = 1 }, player), "hit")

  -- The player dies: it is asleep and whole again, and the fog lets the player through once more
  me.untouchable = false
  player.respawnTime = 0.3
  foe:perform("bossSweep")
  me:receive({ damage = 1e4 }, boss)
  waitFor(function() return not player.dead end, 3, "the player to come back")
  wait(0.3)
  test.eq(boss.state, "asleep")
  test.eq(boss.phase, 1)
  test.eq(foe.fighter.health, foe.fighter.maxHealth)
  test.near(boss.position, boss.start, 0.6)
  test.ok(not player.hud.boss and not camera.isLocked())
  wait(1)
  test.eq(boss.state, "asleep", "it stays asleep")
  player.position = vec3(0, 0.95, 47)
  enter()

  -- Beaten: the fog lifts, and its body goes away
  -- (from the far side, so that the view is not the one the camera starts with; and the player falls with it)
  player.position, boss.position = vec3(0, 0.95, 28), vec3(0, 1.85, 36)
  wait(1)
  local view = camera.forward()
  test.ok(view.z > 0.5)
  player.respawnTime = 0.5
  me:receive({ damage = 1e4 }, boss)
  foe:receive({ damage = 1e5 }, player)
  test.eq(boss.state, "down")
  wait(0.2)
  test.near(camera.forward(), view, 0.4, "the camera keeps its direction")
  test.eq(player.hud.message, "GREAT ENEMY FELLED")
  test.ok(gate.open and not gate.wall.valid)
  test.ok(not player.hud.boss)
  waitFor(function() return not player.dead end, 2, "the player to come back")
  test.ok(gate.open and boss.state == "down", "beaten all the same")
  waitFor(function() return not boss.valid end, 6, "its body to go")

  -- For good: a rest brings back neither it nor the fog, nor does loading the scene again
  Checkpoint.restWorld()
  engine.loadScene("games/duel/scenes/arena_boss.json")
  waitFor(function() return not engine.isLoadingScene() and engine.find("Fog Gate") end, 5, "the arena again")
  wait(0.5)
  test.eq(engine.find("Boss"), nil)
  gate = engine.find("Fog Gate")
  test.ok(gate.open and gate.wall == nil)
end)
