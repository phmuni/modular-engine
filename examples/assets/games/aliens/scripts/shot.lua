-- A shot (prefabs/playerShot.json and enemyShot.json): flies along `heading`, a velocity the game script gives it.
-- The player's shots are fast and thin, so they test the path they fly each frame (a ray against the aliens' collision
-- boxes) instead of having a box of their own, and none passes through an alien between two frames. The aliens' slow
-- shots have a box, and hurt the ship when it overlaps it.

properties = {
  friendly = true, -- the player's: hits aliens; else hits the ship
  life = 1.8,      -- seconds in flight
  spin = 0,        -- degrees per second around its axis
}

function onUpdate(self, dt)
  local position = self.position
  if self.friendly then
    local direction = self.heading:normalized()
    local tip = position + direction * 1
    local hit = physics.raycastBoxes(tip, direction, self.heading:length() * dt, { layers = { "enemy" } })
    if hit and hit.entity and not hit.entity.dead then
      game.destroyAlien(hit.entity, true)
      self:destroy()
      return
    end
  elseif self.spin ~= 0 then
    local rotation = self.rotation
    rotation.z = rotation.z + self.spin * dt
    self.rotation = rotation
  end
  self.position = position + self.heading * dt

  self.life = self.life - dt
  if self.life <= 0 then self:destroy() end
end

function onOverlap(self, other)
  if other.name == "Ship" and not self.spent then
    self.spent = true -- it overlaps for the rest of the frame
    self:destroy()
    game.hitPlayer()
  end
end
