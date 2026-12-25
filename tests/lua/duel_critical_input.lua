-- The duel's blows that take two (combat/critical.lua): the stab in the back and the one at a broken
-- guard. (The boss's is in duel_critical_boss_input.lua.)

local Critical = require("games/duel/scripts/combat/critical")

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, faceOff, click = Arena.waitFor, Arena.faceOff, Arena.click

local function pairOver(entity)
  waitFor(function() return entity:pairedWith() == nil end, 4, "the two to let go")
end

test.run(function()
  local player, guard = Arena.load()
  local me, foe = player.duelist, guard.duelist
  local kinds = Critical.kinds

  -- Behind it, a light attack is a stab in the back
  faceOff(1.4)
  guard.turnSpeed = 0
  guard.rotation = vec3(0, 0, 0)
  wait()
  click(1)
  waitFor(function() return player:pairedWith() == guard end, 0.5, "the stab")
  test.eq(me.performer.name, "stab")
  test.eq(foe.performer.name, "stabbed")
  test.near(me.fighter.stamina.value, 100 - 18, 0.1)
  wait(0.3)
  local way = guard.position - player.position
  test.near(vec3(way.x, 0, way.z), vec3(0, 0, -kinds.backstab.distance), 0.05, "right behind it")
  test.eq(foe:receive({ damage = 50 }, player), "dodged", "nobody else has a say")
  test.eq(me:receive({ damage = 50 }, guard), "dodged")
  test.eq(foe.fighter.health, 130, "the blade is not out yet")
  pairOver(player)
  test.eq(foe.fighter.health, 130 - kinds.backstab.blow.damage)
  test.eq(foe.performer.name, "stabbed", "it reels on")
  waitFor(function() return not foe.performer:busy() and not me.performer:busy() end, 4, "both to be free")

  -- From the front it is a swing
  faceOff(1.4)
  click(1)
  wait(0.1)
  test.eq(me.performer.name, "light1")

  -- A shield that gave way opens it from the front, for more
  faceOff(1.4)
  foe.performer:start("guardBroken", true)
  wait(0.1)
  click(1)
  waitFor(function() return player:pairedWith() == guard end, 0.5, "the riposte")
  pairOver(player)
  test.eq(foe.fighter.health, 130 - kinds.riposte.blow.damage)

  -- Not in the middle of its dodge, nor from too far, nor without breath
  faceOff(1.4)
  guard.rotation = vec3(0, 0, 0)
  foe.untouchable = true
  test.eq(Critical.find(me), nil)
  foe.untouchable = false
  test.eq(Critical.find(me), "backstab")
  me.fighter.stamina:lose(1000)
  test.ok(not me:strikeCritical())
  me.fighter:revive()
  player.position = player.position + vec3(0, 0, 1)
  wait()
  test.eq(Critical.find(me), nil)

  -- The last one: it falls as the blade comes out
  faceOff(1.4)
  guard.rotation = vec3(0, 0, 0)
  foe.fighter.health = 10
  wait()
  click(1)
  waitFor(function() return foe.fighter:dead() end, 3, "it to die")
  test.eq(guard.state, "down")
  test.ok(foe.model:isRagdoll())
  waitFor(function() return not me.performer:busy() end, 2, "the player to be done")
  test.eq(player:pairedWith(), nil)
  test.eq(Critical.find(me), nil, "not twice")
end)
