-- The duel's guard and the enemies the map still has from the knight example: the guard rests when out of breath, gives
-- up, dies for good and comes back with the player

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, click, faceOff = Arena.waitFor, Arena.click, Arena.faceOff

test.run(function()
  local player, guard = Arena.load()
  local me, foe = player.duelist, guard.duelist
  local stamina = me.fighter.stamina

  -- Out of breath it backs away with the shield down, recovers at the full rate and comes back
  faceOff(2.5)
  guard.shieldUp = true
  wait(0.3)
  test.ok(foe:guarding())
  foe.fighter.stamina:lose(80)
  waitFor(function() return guard.state == "rest" end, 1, "the guard to rest")
  wait(0.7) -- past the pause
  local before = foe.fighter.stamina.value
  wait(0.5)
  test.near(foe.fighter.stamina.value - before, 0.5 * guard.staminaRegen, 1.5, "the full rate")
  waitFor(function() return guard.state == "duel" end, 4, "the guard to come back")

  -- An enemy of the knight example (the rest of the map's): its blows go through the same rules, and the sword finds it
  faceOff(1.3)
  test.eq(player:takeDamage(20, guard), "hit")
  test.eq(me.fighter.health, 80)
  input.simulateMouseButton(3, true)
  wait(0.4)
  test.eq(player:takeDamage(20, guard), "blocked")
  test.near(stamina.value, 76, 1)
  input.simulateMouseButton(3, false)
  wait(0.3)
  local struck = 0
  guard.duelist = nil
  guard.takeHit = function(_, attacker)
    struck = struck + (attacker == player and 1 or 100)
    return true
  end
  click(1)
  waitFor(function() return struck > 0 end, 1.5, "the old enemy to be hit")
  waitFor(function() return not me.performer:busy() end, 2, "the swing to end")
  test.eq(struck, 1, "once")
  guard.duelist, guard.takeHit = foe, nil

  -- It loses sight of the player for long enough, and goes back to its patrol
  faceOff(3)
  guard.sightRange, guard.loseTime = 0.1, 0.5
  waitFor(function() return guard.state == "patrol" end, 2, "the guard to give up")
  guard.sightRange, guard.loseTime = 14, 6

  -- It dies, stays dead, and is back when the player dies and returns
  faceOff(1.3)
  foe:receive({ damage = 1000 }, player)
  test.eq(guard.state, "down")
  test.ok(not guard:hasTag("lockable"))
  wait(1)
  test.ok(foe.model:isRagdoll())
  player.respawnTime = 0.5
  me:receive({ damage = 1000 }, guard)
  test.ok(player.dead)
  waitFor(function() return not player.dead end, 3, "the player to come back")
  test.near(player.position, player.start, 0.2, "where it started")
  test.eq(me.fighter.health, 100)
  test.eq(foe.fighter.health, foe.fighter.maxHealth)
  test.ok(guard:hasTag("lockable"))
  wait(0.5)
  test.ok(not foe.model:isRagdoll())
end)
