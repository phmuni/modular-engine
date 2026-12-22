-- What a boss does next, chosen from a list of data. A pattern is a chain of moves (combat/moves.lua) with when it fits:
--
--   { moves = { "bossSweep", "bossChop" },  one after the other, each in the `cancel` window of the one before
--     near = 0, far = 3,                    the distances it is started from
--     phase = 1,                            the first phase that has it
--     weight = 2,                           how likely, against the others that fit
--     cooldown = 8 }                        seconds before it may come again
--
-- The one just used is less likely, so a fight does not become a loop. No engine calls: `random` and the clock are given.

local Patterns = {}
Patterns.__index = Patterns

local AGAIN = 0.25 -- of its weight, for the pattern used last

function Patterns.new(list, random)
  return setmetatable({ list = list, random = random or math.random, last = nil, readyAt = {} }, Patterns)
end

function Patterns:reset()
  self.last, self.readyAt = nil, {}
end

-- A pattern for this distance, phase and time, or nil when none fits
function Patterns:pick(distance, phase, now)
  local fitting, total = {}, 0
  for _, pattern in ipairs(self.list) do
    if distance >= pattern.near and distance <= pattern.far and phase >= (pattern.phase or 1)
       and now >= (self.readyAt[pattern] or 0) then
      local weight = (pattern.weight or 1) * (pattern == self.last and AGAIN or 1)
      total = total + weight
      table.insert(fitting, { pattern = pattern, upTo = total })
    end
  end
  local roll = total > 0 and self.random() * total
  for i, choice in ipairs(fitting) do
    if roll < choice.upTo or i == #fitting then
      self.last = choice.pattern
      self.readyAt[choice.pattern] = now + (choice.pattern.cooldown or 0)
      return choice.pattern
    end
  end
end

return Patterns
