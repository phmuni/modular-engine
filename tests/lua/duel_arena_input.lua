-- The duel played with the controls in its practice arena: a swing costs stamina and commits, a command pressed during
-- it waits, the shield and the dodge stop the guard's blows, and a guard breaks

local Feedback = require("games/duel/scripts/combat/feedback")
-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, click, tap, faceOff, state = Arena.waitFor, Arena.click, Arena.tap, Arena.faceOff, Arena.state

test.run(function()
  local player, guard = Arena.load()
  local me, foe = player.duelist, guard.duelist
  local stamina = me.fighter.stamina

  -- A swing costs stamina, lands once, and commits: walking keys do nothing until it is over
  faceOff(1.3)
  click(1)
  waitFor(function() return state(player) == "light1" end, 0.5, "the swing")
  test.near(stamina.value, 82, 0.01, "what a light attack costs")
  waitFor(function() return me.performer:inWindow("lunge") end, 1, "the lunge") -- until then the keys aim it
  input.simulateKey("D", true)
  wait(0.1)
  test.near(player.position.x, 0, 0.05, "it does not walk while it swings")
  -- Pressed during the swing, the second one follows when it can
  waitFor(function() return foe.fighter.health < foe.fighter.maxHealth end, 1, "the blow to land")
  input.simulateKey("D", false)
  test.near(foe.fighter.health, foe.fighter.maxHealth - 18, 0.01, "once")
  waitFor(function() return me.sword.trail.count > 1 end, 1, "a ribbon behind the blade")
  wait(0.05)
  click(1)
  waitFor(function() return state(player) == "light2" end, 1, "the second swing")
  waitFor(function() return not me.performer:busy() end, 2, "the swing to end")
  test.eq(time.scale(), 1, "time runs again after the stop")
  test.ok(not me.sword.trail.active, "the blade leaves nothing between swings")
  -- Another slow motion is given back as it was
  time.setScale(0.5)
  Feedback.stop(0.05)
  test.ok(time.scale() < 0.1)
  wait(0.4)
  test.near(time.scale(), 0.5)
  Feedback.stop(0.05)
  Feedback.reset()
  test.near(time.scale(), 0.5, 0.001, "a stop cut short")
  time.setScale(1)

  -- With no stamina nothing starts
  faceOff(4)
  stamina:lose(1000)
  click(1)
  wait(0.4) -- longer than the command is remembered
  test.ok(not me.performer:busy(), "out of breath")

  -- The shield stops the guard's chop, for stamina
  faceOff(1.4)
  input.simulateMouseButton(3, true)
  wait(0.4)
  test.ok(me:guarding())
  foe:perform("chop")
  waitFor(function() return stamina.value < 80 end, 2, "the blow on the shield")
  test.eq(me.fighter.health, 100)
  waitFor(function() return not foe.performer:busy() end, 2, "the chop to end")
  -- and breaks when there is not enough of it
  stamina:refill()
  stamina:lose(80)
  foe:perform("chop")
  waitFor(function() return state(player) == "guardBroken" end, 2, "the guard to break")
  test.eq(me.fighter.health, 100)
  input.simulateMouseButton(3, false)

  -- A dodge through the blow
  faceOff(1.4)
  local health = me.fighter.health
  foe:perform("chop")
  waitFor(function() return foe.performer.entered and foe.performer.time > 0.5 end, 1, "the chop to come down")
  tap("Space")
  waitFor(function() return state(player) == "dodge" end, 0.5, "the dodge")
  waitFor(function() return not foe.performer:busy() end, 2, "the chop to end")
  test.eq(me.fighter.health, health, "dodged")

  -- A heavy blow staggers the guard after a light one
  faceOff(1.3)
  foe:receive({ damage = 1, poise = 10 }, player)
  tap("F")
  waitFor(function() return state(guard) == "stagger" end, 2, "the guard to stagger")

  -- Left to itself, the guard comes and hurts a player that does nothing
  faceOff(3)
  guard.patience, guard.circleFor = 0.5, 0.1
  waitFor(function() return me.fighter.health < 100 end, 8, "the guard to strike")
end)
