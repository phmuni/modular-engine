-- The ship: accelerates along the held axes, glides to a stop on the others, banks into turns and noses up or down
-- with the climb, and fires two cannons in turn that meet at the reticle. The keys and the gamepad are the actions and
-- axes of input.json. The game script (game.lua) counts the hits; this only blinks while the ship is invincible.

properties = {
  acceleration = 70,
  friction = 7,
  maxSpeed = 13,
  minX = -11, maxX = 11, -- the formations are laid out to stay within reach of these
  minY = 0.5, maxY = 10,
  startHeight = 4,
  shootCooldown = 0.2,
  bulletSpeed = 70,
  hitInvincibility = 1.8, -- seconds after a hit
  hullColor = vec3(0.8, 0.8, 0.8),
}

local function reset(self)
  self.position = vec3(0, self.startHeight, game.PLAYER_Z)
  self.rotation = vec3(0)
  self.vx, self.vy = 0, 0
  self.roll, self.pitch = 0, 0
  self.hitCooldown = 0
  self.shootTimer = 0
  self.leftCannon = false
  self.blinking = false
  self:setEmission(vec3(0), 0)
end

function onStart(self)
  self:setColor(self.hullColor)
  self:fitCollision(0.6) -- smaller than the ship: grazing shots miss
  game.resetShip = function() reset(self) end -- for the game script, when a round starts over
  reset(self)
end

function onUpdate(self, dt)
  if not game.playing then return end
  if game.over then
    if game.won then -- the ship celebrates
      self:setEmission(vec3(0.15, 1, 0.2), 1.2 + (math.sin(time.elapsed() * 12) * 0.5 + 0.5) * 5)
    end
    return
  end

  local axisX, axisY = input.axis("moveX"), input.axis("moveY")
  if axisX ~= 0 then
    self.vx = self.vx + axisX * self.acceleration * dt
  else
    self.vx = self.vx - self.vx * math.min(self.friction * dt, 1)
  end
  if axisY ~= 0 then
    self.vy = self.vy + axisY * self.acceleration * dt
  else
    self.vy = self.vy - self.vy * math.min(self.friction * dt, 1)
  end
  local speed = math.sqrt(self.vx * self.vx + self.vy * self.vy)
  if speed > self.maxSpeed then
    self.vx, self.vy = self.vx / speed * self.maxSpeed, self.vy / speed * self.maxSpeed
  end

  local position = self.position
  local x, y = position.x + self.vx * dt, position.y + self.vy * dt
  if x < self.minX or x > self.maxX then
    x = math.max(self.minX, math.min(self.maxX, x))
    self.vx = 0
  end
  if y < self.minY or y > self.maxY then
    y = math.max(self.minY, math.min(self.maxY, y))
    self.vy = 0
  end
  self.position = vec3(x, y, game.PLAYER_Z)

  local blend = math.min(8 * dt, 1)
  self.roll = self.roll + (-self.vx / self.maxSpeed * 35 - self.roll) * blend
  self.pitch = self.pitch + (self.vy / self.maxSpeed * 15 - self.pitch) * blend
  self.rotation = vec3(self.pitch, 0, self.roll)

  self.shootTimer = self.shootTimer - dt
  if input.down("fire") and self.shootTimer <= 0 then
    local side = self.leftCannon and -0.55 or 0.55
    self.leftCannon = not self.leftCannon
    -- Both cannons angle in to meet at the reticle
    local muzzle = self.position + vec3(side, 0, -1.5)
    game.spawnShot("playerShot", muzzle, (game.aimPoint() - muzzle):normalized() * self.bulletSpeed)
    sound.play("sounds/laser.wav", 0.3, 0.92 + math.random() * 0.16)
    self.shootTimer = self.shootCooldown
  end

  -- The reticle shows where the shots go
  local reticle = engine.find("Reticle")
  if reticle then reticle.position = game.aimPoint() end

  -- Blinks after a hit
  if self.hitCooldown > 0 then
    self.hitCooldown = self.hitCooldown - dt
    if self.hitCooldown > 0 then
      self:setEmission(vec3(0.2), 0.8 + (math.sin(self.hitCooldown * 24) * 0.5 + 0.5) * 5)
      self.blinking = true
    end
  end
  if self.hitCooldown <= 0 and self.blinking then
    self.blinking = false
    self:setEmission(vec3(0), 0)
  end
end
