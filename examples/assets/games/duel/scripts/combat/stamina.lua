-- Stamina: a pool that actions spend and that comes back by itself after a pause.
--
-- It knows nothing of who has it, of keys, animations or the screen: whoever owns one asks before acting, tells it time
-- passes, and reads it to draw a bar. So the player, a guard and a boss use the same module with other numbers, and one
-- that never tires simply has none (combat/fighter.lua takes it as an optional part).
--
--   local stamina = Stamina.new({ max = 100, regen = 45 })
--   if stamina:spend(25) then swing() end     -- a single price: a swing, a dodge
--   if stamina:drain(12 * dt) then run() end  -- a price over time: running
--   stamina:update(dt, blocking and 0.3 or 1) -- every frame; the second is how fast it comes back now
--
-- The rule for acting is the genre's: anything above zero is enough for any action, which may cost more than what is
-- left. Emptying it is punished by a longer pause before it comes back.

local Stamina = {}
Stamina.__index = Stamina

function Stamina.new(options)
  options = options or {}
  local self = setmetatable({}, Stamina)
  self.max = options.max or 100
  self.regen = options.regen or 45           -- per second
  self.delay = options.delay or 0.5          -- seconds after spending before it comes back
  self.emptyDelay = options.emptyDelay or 1.3 -- the same, after it ran out
  assert(self.max > 0, "stamina: max must be above 0")
  self:refill()
  return self
end

function Stamina:refill()
  self.value = self.max
  self.pause = 0
end

function Stamina:canAct()
  return self.value > 0
end

-- Takes `amount`, down to zero at most; true when that emptied it. For what is not a choice: a blow on the shield.
function Stamina:lose(amount)
  if amount <= 0 then
    return false
  end
  local had = self.value > 0
  self.value = math.max(0, self.value - amount)
  local empty = self.value <= 0
  self.pause = math.max(self.pause, empty and self.emptyDelay or self.delay)
  return had and empty
end

-- Pays for an action; false, and nothing is taken, when there is none left
function Stamina:spend(cost)
  if not self:canAct() then
    return false
  end
  self:lose(cost)
  return true
end

-- Pays for a frame of something that goes on; the same rule under a name that says so
Stamina.drain = Stamina.spend

function Stamina:update(dt, rate)
  local waited = math.min(self.pause, dt)
  self.pause = self.pause - waited
  self.value = math.min(self.max, self.value + self.regen * (rate or 1) * (dt - waited))
end

function Stamina:fraction()
  return self.value / self.max
end

return Stamina
