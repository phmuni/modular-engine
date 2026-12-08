-- The chase camera: behind and above the ship, following it part of the way so the ship also moves across the screen,
-- and banking a little with the ship's roll. Script of the scene's Camera entity.

properties = {
  distance = 8.5,   -- behind the ship
  height = 3.6,     -- above the ship's start; it follows the ship's height by `followY`
  followX = 0.6,    -- how much of the ship's sideways movement the camera repeats
  followY = 0.75,
  aimX = 0.3,       -- the point it looks at, ahead of the formation, moves less
  aimY = 0.45,
  aimHeight = 2.4,
  smoothing = 5,    -- how fast it catches up
  bank = 0.2,       -- the part of the ship's roll the camera rolls with
}

function onUpdate(self, dt)
  local ship = engine.find("Ship")
  if not ship then return end
  local position = ship.position
  local eye = vec3(position.x * self.followX, self.height + position.y * self.followY, game.PLAYER_Z + self.distance)
  local target = vec3(position.x * self.aimX, self.aimHeight + position.y * self.aimY, -22)

  local follow = self.eye and 1 - math.exp(-self.smoothing * dt) or 1 -- the first frame snaps
  self.eye = self.eye and vec3.lerp(self.eye, eye, follow) or eye
  self.target = self.target and vec3.lerp(self.target, target, follow) or target

  -- Rolled around the line of sight: the top of the screen leans toward the camera's right by the bank angle
  local forward = (self.target - self.eye):normalized()
  local right = forward:cross(vec3(0, 1, 0)):normalized()
  local roll = math.rad((ship.roll or 0) * self.bank)
  camera.lookAt(self.eye, self.target, vec3(0, 1, 0) * math.cos(roll) + right * math.sin(roll))
end
