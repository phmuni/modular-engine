-- The duel's rules (examples/assets/games/duel/scripts/combat), which need no scene: stamina, poise, the input buffer
-- and what a blow does

local COMBAT = "games/duel/scripts/combat/"
local Stamina = require(COMBAT .. "stamina")
local Poise = require(COMBAT .. "poise")
local InputBuffer = require(COMBAT .. "input_buffer")
local Fighter = require(COMBAT .. "fighter")
local Turns = require(COMBAT .. "turns")
local Patterns = require(COMBAT .. "patterns")

local function stamina()
  local s = Stamina.new({ max = 100, regen = 50, delay = 0.5, emptyDelay = 1 })
  test.eq(s:fraction(), 1, "starts full")
  test.ok(s:spend(30))
  test.eq(s.value, 70)
  s:update(0.5)
  test.near(s.value, 70, 0.001, "nothing comes back during the pause")
  s:update(0.2)
  test.near(s.value, 80, 0.001)
  s:update(0.2, 0.5)
  test.near(s.value, 85, 0.001, "at half the rate")
  s:update(10)
  test.eq(s.value, 100, "never above the most")

  -- The part of a frame after the pause counts, so the frame rate does not matter
  s:spend(50)
  s:update(0.6)
  test.near(s.value, 55, 0.001)

  -- Any stamina is enough for an action that costs more; then there is none
  s:update(10)
  s:lose(95)
  test.ok(s:spend(40), "5 left pays for 40")
  test.eq(s.value, 0)
  test.ok(not s:canAct())
  test.ok(not s:spend(1))
  s:update(0.9)
  test.eq(s.value, 0, "a longer pause after running out")
  s:update(0.2)
  test.ok(s:canAct())

  -- lose says when it emptied it, once
  test.ok(not s:lose(0))
  test.ok(s:lose(1000))
  test.ok(not s:lose(5))

  -- Two do not share anything
  local other = Stamina.new()
  test.eq(other.value, 100)
end

local function poise()
  local p = Poise.new({ max = 30, recover = 2 })
  test.ok(not p:hit(20))
  p:update(1.9)
  test.ok(p:hit(20), "worn down by two")
  test.eq(p.value, 30, "whole again after breaking")
  p:hit(20)
  p:update(2)
  test.ok(not p:hit(20), "left alone, it recovers")
end

local function buffer()
  local b = InputBuffer.new(0.3)
  b:press("light")
  b:press("dodge")
  b:update(0.2)
  test.eq(b:peek(), "dodge", "the last one counts")
  b:update(0.2)
  test.eq(b:peek(), nil, "forgotten")
end

local function blows()
  local blow = { damage = 20, poise = 20, stamina = 60 }
  local front, back = { guarding = true, facing = 1 }, { guarding = true, facing = -1 }
  local f = Fighter.new({ health = 100, stamina = Stamina.new(), poise = Poise.new({ max = 30 }), guard = { angle = 70 } })
  test.eq(f:receive(blow, { invulnerable = true, facing = 1 }), "dodged")
  test.eq(f.health, 100)
  test.eq(f:receive(blow, front), "blocked")
  test.eq(f.health, 100)
  test.eq(f.stamina.value, 40, "a block costs stamina")
  test.eq(f:receive(blow, front), "guardBroken")
  test.eq(f:receive(blow, front), "guardBroken", "with none left the shield gives way at once")
  test.eq(f:receive(blow, back), "hit", "the shield does not cover the back")
  test.eq(f.health, 80)
  test.eq(f:receive(blow, { facing = 1 }), "staggered")
  test.eq(f:receive(blow, { facing = 1, exposed = true }), "hit")
  test.eq(f.health, 30, "half as much again when exposed")
  test.eq(f:receive({ damage = 500 }, { facing = 1 }), "killed")
  test.eq(f:receive(blow, front), "dead")
  f:revive()
  test.eq(f.health, 100)
  test.eq(f.stamina.value, 100)

  -- Every part but the health is optional
  local plain = Fighter.new({ health = 50 })
  test.eq(plain:receive(blow, front), "hit", "no shield")
  plain:update(1)
  local tireless = Fighter.new({ health = 50, guard = {} })
  for _ = 1, 10 do
    test.eq(tireless:receive(blow, front), "blocked", "no stamina: the guard never breaks")
  end
end

local function turns()
  local t = Turns.new({ slots = 1, lapse = 0.5 })
  test.ok(t:take("a", 0))
  test.ok(not t:take("b", 0.1), "one at a time")
  test.ok(t:take("a", 0.4), "it keeps its own")
  test.ok(not t:take("b", 0.8), "kept from the last time it was taken")
  test.ok(t:take("b", 1), "one that is gone lapses")
  test.ok(not t:take("a", 1.1))
  -- The one that asked first is next, whoever asks first once it is free; if it stops asking, the other
  local queue = Turns.new({ slots = 1, lapse = 0.5 })
  queue:take("a", 0)
  queue:take("b", 0.2)
  queue:take("c", 0.3)
  test.ok(not queue:take("c", 0.6), "b has waited longer")
  test.ok(queue:take("b", 0.6))
  queue:take("a", 0.7)
  queue:take("c", 1.0)
  test.ok(not queue:take("a", 1.15), "c has waited longer")
  test.ok(queue:take("a", 1.6), "c stopped asking")
  local two = Turns.new({ slots = 2 })
  test.ok(two:take("a", 0) and two:take("b", 0) and not two:take("c", 0))
end

local function patterns()
  local near = { near = 0, far = 3, weight = 3 }
  local far = { near = 4, far = 8, cooldown = 5 }
  local late = { near = 0, far = 3, phase = 2, weight = 1 }
  local roll = 0
  local p = Patterns.new({ near, far, late }, function() return roll end)
  test.eq(p:pick(3.5, 1, 0), nil, "none fits")
  roll = 0.99
  test.eq(p:pick(2, 1, 0), near, "the other is of the second phase")
  test.eq(p:pick(6, 1, 0), far)
  test.eq(p:pick(6, 1, 4.9), nil, "on cooldown")
  test.eq(p:pick(6, 1, 5), far)
  -- Weights: 3 to 1, and a quarter for the one used last
  roll = 0.7
  test.eq(p:pick(2, 2, 6), near)
  roll = 0.5
  test.eq(p:pick(2, 2, 6), late, "0.75 to 1 after itself")
  p:reset()
  test.eq(p:pick(6, 1, 6), far, "a reset forgets the cooldown")
end

test.run(function()
  patterns()
  turns()
  stamina()
  poise()
  buffer()
  blows()
end)
