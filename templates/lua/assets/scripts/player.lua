-- The player: moves with the "moveX" / "moveY" axes (assets/input.json maps them to keys and a gamepad). game.lua spawns
-- it from prefabs/player.json as a round starts.

-- Tunable values: they show in the Properties panel (select the player in the editor, F2) and are set on `self` before
-- onStart. Changing them there while the game runs takes effect at once.
properties = {
  speed = 7, -- units per second
}

function onUpdate(self, dt)
  -- Through the character controller, which keeps it on the ground and out of walls
  local direction = vec3(input.axis("moveX"), 0, -input.axis("moveY"))
  self:move(direction * self.speed)
end
