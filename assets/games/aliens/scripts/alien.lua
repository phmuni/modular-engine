-- An alien (prefabs/alien.json). It flies in from the far end along a curve (a tween), holds its place in the
-- formation, which the game script moves around (game.formationCenter), and dives at the ship when the game picks it:
-- it steers at the ship until close, keeps going, and comes back from the far end once it is past the camera. The
-- game script gives each one what it needs before this starts: slot, tint, explosion, points, delay, origin, curve.

properties = {
  entryTime = 2.4,  -- seconds to fly into the formation
  diveSteer = 1.5,  -- how sharply a diving alien turns toward the ship
  hitboxFit = 0.92, -- its box, tilted, has empty corners: trimmed a little so shots that look like misses miss
}

local TILT = 30 -- the dome tipped toward the player (the prefab's rotation.x)

-- (Called from onUpdate, not from a coroutine: the tween's callbacks would be lost when the coroutine ends.)
-- A curve from `from` to its place, bending sideways on the way and slowing down to arrive. The place moves with the
-- formation's sway, so it is asked every frame.
local function flyIn(self, from, curve)
  self.state = "entering"
  self.entry = tween.value(0, 1, self.entryTime, "easeOutQuad", function(t)
    if not self.valid then return end
    local place = game.formationCenter() + self.slot
    self.position = vec3.lerp(from, place, t) + curve * (4 * t * (1 - t))
  end, function()
    if self.valid then self.state = "formation" end
  end)
end

function onStart(self)
  self:setColor(self.tint)
  self.last = self.position
  self.state = "waiting" -- the aliens of a wave file in one after the other: `delay` seconds first
end

function onUpdate(self, dt)
  if self.state == "waiting" then
    self.delay = self.delay - dt
    if self.delay <= 0 then flyIn(self, self.origin, self.curve) end
  elseif self.state == "formation" then
    self.position = game.formationCenter() + self.slot
  elseif self.state == "diving" then
    local position, ship = self.position, game.ship.position
    if position.z < ship.z - 8 then
      local wanted = (ship - position):normalized() * self.course:length()
      self.course = vec3.lerp(self.course, wanted, math.min(self.diveSteer * dt, 1))
    end
    position = position + self.course * dt
    self.position = position
    if position.z > game.PLAYER_Z + 12 then -- past the camera: back from the far end
      local from = vec3(position.x, position.y, -110)
      self.position = from
      flyIn(self, from, vec3(0))
    end
  end

  -- Leans into its sideways motion, and faces where it flies while diving
  local motion = (self.position - self.last) / dt
  self.last = self.position
  local roll = math.max(-35, math.min(35, -motion.x * 2))
  local pitch = self.state == "diving" and -20 or math.sin(game.time * 2 + self.slot.x) * 6
  local rotation = self.rotation
  rotation.z = rotation.z + (roll - rotation.z) * math.min(6 * dt, 1)
  rotation.x = rotation.x + (TILT + pitch - rotation.x) * math.min(4 * dt, 1)
  self.rotation = rotation

  self:fitCollision(self.hitboxFit) -- the hitbox follows the tilt, so it keeps hugging the saucer
end

-- A diving alien that reaches the ship takes itself out with it (not while the ship blinks after a hit)
function onOverlap(self, other)
  if other.name == "Ship" and not self.dead and other.hitCooldown <= 0 and not game.over then
    game.destroyAlien(self, false)
    game.hitPlayer()
  end
end
