-- What a blow does to someone: the one place where health, stamina, poise and the shield meet. The parts are given to
-- it, and all but the health are optional: without `stamina` a guard never breaks, without `poise` nothing staggers it.
--
--   local fighter = Fighter.new({ health = 100, stamina = Stamina.new(), poise = Poise.new(), guard = { angle = 70 } })
--   local outcome = fighter:receive({ damage = 20, poise = 15, stamina = 25 }, { guarding = true, facing = 0.9 })
--
-- A blow is { damage, poise, stamina }: what it takes from the health, from the poise, and from the stamina of a shield
-- that stops it. The situation is what only the caller knows: `invulnerable` (a dodge's window), `guarding`, `exposed`
-- (a broken guard: the blow counts for more) and `facing`, the cosine of the angle between where it faces and the
-- attacker. The outcome is one of "dead" (it already was), "dodged", "blocked", "guardBroken", "hit", "staggered",
-- "killed"; what it looks and sounds like is the caller's.

local Fighter = {}
Fighter.__index = Fighter

function Fighter.new(options)
  local self = setmetatable({}, Fighter)
  self.maxHealth = options.health or 100
  self.stamina = options.stamina
  self.poise = options.poise
  self.guard = options.guard            -- { angle = degrees to either side, share = of the damage that gets through }
  self.exposedDamage = options.exposedDamage or 1.5
  self.health = self.maxHealth
  return self
end

function Fighter:dead()
  return self.health <= 0
end

function Fighter:healthFraction()
  return self.health / self.maxHealth
end

function Fighter:revive()
  self.health = self.maxHealth
  if self.stamina then
    self.stamina:refill()
  end
  if self.poise then
    self.poise:refill()
  end
end

function Fighter:update(dt, staminaRate)
  if self.stamina then
    self.stamina:update(dt, staminaRate)
  end
  if self.poise then
    self.poise:update(dt)
  end
end

-- True when that killed it
local function hurt(self, amount)
  self.health = math.max(0, self.health - amount)
  return self.health <= 0
end

function Fighter:receive(blow, situation)
  if self:dead() then
    return "dead"
  end
  if situation.invulnerable then
    return "dodged"
  end
  local guard = self.guard
  if guard and situation.guarding and situation.facing >= math.cos(math.rad(guard.angle or 70)) then
    if hurt(self, blow.damage * (guard.share or 0)) then
      return "killed"
    end
    -- The shield of someone already out of breath gives way at once
    local tired = self.stamina and not self.stamina:canAct()
    if self.stamina and (self.stamina:lose(blow.stamina or 0) or tired) then
      return "guardBroken"
    end
    return "blocked"
  end
  if hurt(self, blow.damage * (situation.exposed and self.exposedDamage or 1)) then
    return "killed"
  end
  if self.poise and self.poise:hit(blow.poise or 0) then
    return "staggered"
  end
  return "hit"
end

return Fighter
