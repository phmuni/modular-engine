-- The boss's blow that takes two (combat/critical.lua): it lifts the player on its blade and throws them down; and the one
-- its broken poise opens it to

local Critical = require("games/duel/scripts/combat/critical")

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, click = Arena.waitFor, Arena.click

local function pairOver(entity)
  waitFor(function() return entity:pairedWith() == nil end, 4, "the two to let go")
end

test.run(function()
  local player, boss = Arena.load("arena_boss", "Boss")
  local me, foe = player.duelist, boss.duelist
  boss.pause = 1e6 -- it begins nothing by itself
  boss:awaken(player)
  local function stand(distance)
    waitFor(function() return not foe.performer:busy() and not me.performer:busy() end, 5, "both to be idle")
    boss.pauseLeft, boss.walkSpeed, boss.chaseSpeed = 1e6, 0, 0
    boss.position, boss.rotation = vec3(0, 1.85, 28), vec3(0, 180, 0)
    player.position, player.rotation = vec3(0, 0.95, 28 + distance), vec3(0, 0, 0)
    me.fighter:revive()
    wait(0.2)
  end

  -- It runs its blade through whoever stands there, shield or not, lifts them on it and throws them down
  stand(2.5)
  input.simulateMouseButton(3, true)
  wait(0.4)
  test.ok(me:guarding())
  test.ok(foe:perform("bossImpale"))
  waitFor(function() return player:pairedWith() == boss end, 2, "the blade to reach")
  input.simulateMouseButton(3, false)
  wait(0.5)
  test.eq(me.performer.name, "impaled")
  test.eq(me.fighter.health, 100)
  waitFor(function() return player.position.y > 2.8 end, 3, "the player to be lifted")
  test.eq(foe.performer.name, "bossHoist")
  test.ok(not player.onGround)
  pairOver(player)
  test.eq(me.fighter.health, 100 - Critical.kinds.impale.blow.damage)
  test.eq(me.performer.name, "floored")
  wait(0.2)
  test.eq(me:receive({ damage = 50 }, boss), "dodged", "not while it is down")
  waitFor(function() return Arena.state(player) == "rise" end, 3, "the player to get up")
  test.eq(me.performer.name, "floored", "still the same")
  test.near(player.position.y, 0.9, 0.1, "on the ground again")
  test.ok(player.position.z > 30.5, "thrown off")
  stand(2.5)

  -- Something takes the player off the blade: they fall, unhurt, and are soon free
  test.ok(foe:perform("bossImpale"))
  waitFor(function() return player.position.y > 2.8 end, 5, "the player to be lifted again")
  boss:stopPair()
  waitFor(function() return me.performer.name == "floored" end, 0.2, "the player to fall")
  test.eq(me.fighter.health, 100)
  waitFor(function() return not me.performer:busy() end, 3, "the player to be free")
  stand(2.5)

  -- A dodge goes through it
  me.untouchable = true
  test.ok(foe:perform("bossImpale"))
  waitFor(function() return not foe.performer:busy() end, 5, "the thrust to end")
  test.eq(me.fighter.health, 100)
  me.untouchable = false

  -- Its back is no weaker, but its broken poise opens it
  stand(2.2)
  boss.rotation = vec3(0, 0, 0)
  test.eq(Critical.find(me), nil)
  boss.rotation = vec3(0, 180, 0)
  foe.performer:start("guardBroken", true)
  wait(0.1)
  click(1)
  waitFor(function() return player:pairedWith() == boss end, 0.5, "the riposte")
  pairOver(player)
  test.eq(foe.fighter.health, 300 - Critical.kinds.riposte.blow.damage)

  -- The player comes back from the dead in the middle of one (another's blow): the boss is where it slept, as it stood
  stand(2.2)
  foe.performer:start("guardBroken", true)
  wait(0.1)
  click(1)
  waitFor(function() return player:pairedWith() == boss end, 0.5, "another riposte")
  foe.onPlayerReturned()
  wait(0.2)
  test.eq(player:pairedWith(), nil)
  test.eq(me.critical, nil)
  test.near(boss.position, boss.start, 0.1)
  test.near(math.cos(math.rad(boss.rotation.y - boss.startRotation.y)), 1, 0.001)
  test.eq(foe.fighter.health, 300, "whole")
  waitFor(function() return not me.performer:busy() and not foe.performer:busy() end, 3, "both to be free")
end)
