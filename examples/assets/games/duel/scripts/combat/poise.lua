-- Poise: how much a fighter takes before a blow interrupts what it is doing. Blows wear it down; when it runs out the
-- fighter staggers and it is whole again; left alone for `recover` seconds, it is whole again too.

local Poise = {}
Poise.__index = Poise

function Poise.new(options)
  options = options or {}
  local self = setmetatable({}, Poise)
  self.max = options.max or 30
  self.recover = options.recover or 4
  self:refill()
  return self
end

function Poise:refill()
  self.value = self.max
  self.calm = 0 -- seconds since the last blow
end

-- True when the blow breaks it
function Poise:hit(amount)
  self.calm = 0
  self.value = self.value - amount
  if self.value > 0 then
    return false
  end
  self:refill()
  return true
end

function Poise:update(dt)
  self.calm = self.calm + dt
  if self.calm >= self.recover then
    self.value = self.max
  end
end

return Poise
