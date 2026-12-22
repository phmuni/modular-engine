-- The moves of the duel's boss: how far each reaches and what it does, the wave of a slam, and that left to itself it uses
-- several of them. (The encounter is duel_boss_input.lua's.)

local Moves = require("games/duel/scripts/combat/moves")

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor = Arena.waitFor

test.run(function()
  local player, boss = Arena.load("arena_boss", "Boss")
  local me, foe = player.duelist, boss.duelist
  boss:awaken(player)

  -- One of its moves alone, against someone that stands still `distance` away: the damage it did
  local function strike(move, distance, dodging)
    waitFor(function() return not foe.performer:busy() end, 4, "the boss to be idle")
    boss.pauseLeft, boss.walkSpeed, boss.chaseSpeed = 1e6, 0, 0
    boss.position, boss.rotation = vec3(0, 1.85, 28), vec3(0, 180, 0)
    player.position = vec3(0, 0.95, 28 + distance)
    me.fighter:revive()
    me.fighter.health = 1000
    wait(0.1)
    me.untouchable = dodging or false
    test.ok(foe:perform(move))
    boss.waved = false
    waitFor(function() return not foe.performer:busy() end, 4, move)
    me.untouchable = false
    return 1000 - me.fighter.health
  end
  test.eq(strike("bossSweep", 2.5), Moves.bossSweep.blow.damage)
  test.eq(strike("bossChop", 2.5), Moves.bossChop.blow.damage)
  test.eq(strike("bossLunge", 6), Moves.bossLunge.blow.damage, "it reaches far")
  local slam, wave = Moves.bossSlam.blow.damage, Moves.bossSlam.wave.blow.damage
  test.eq(strike("bossSlam", 2.5), slam + wave, "the blade and the wave")
  test.eq(strike("bossSlam", 5.3), wave, "the wave goes farther")
  test.eq(strike("bossSlam", 2.5, true), 0)

  -- Left to itself it fights
  boss.pauseLeft, boss.walkSpeed, boss.chaseSpeed = 0.1, 1.5, 3
  boss.phase = 2
  me.untouchable = true
  player.position = vec3(3, 0.95, 36)
  local struck = {}
  for _ = 1, 60 * 5 do
    wait()
    local move = foe.performer.name
    if move then
      struck[move] = true
    end
  end
  local kinds = 0
  for _ in pairs(struck) do
    kinds = kinds + 1
  end
  test.ok(kinds >= 2, "moves used: " .. kinds)

  -- The fog's wall goes with its gate (an area streamed out and in again would leave one behind)
  local gate = engine.find("Fog Gate")
  local wall = gate.wall
  test.ok(wall.valid)
  test.near(wall.position, vec3(0, 1.8, 45), 0.01)
  gate:destroy()
  wait(0.1)
  test.ok(not wall.valid)
end)
