-- A blow through the ground: it reaches everyone around a place, not only whom a blade touches. The shield stops it and
-- a dodge goes through it, like any other blow (combat/duelist.lua says).

local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")

local Wave = {}

-- `wave` is { radius, blow }; `foes` the tag of whom it hurts. How many it reached.
function Wave.strike(from, wave, foes, attacker)
  Feedback.ring(from, wave.radius)
  Feedback.sound("slam", from)
  Feedback.shake(1.6, 0.45)
  local reached = 0
  for _, foe in ipairs(engine.findTagged(foes)) do
    local _, distance = Ground.way(from, foe.position)
    if foe.duelist and distance <= wave.radius and math.abs(foe.position.y - from.y) < 2 then
      foe.duelist:receive(wave.blow, attacker)
      reached = reached + 1
    end
  end
  return reached
end

return Wave
