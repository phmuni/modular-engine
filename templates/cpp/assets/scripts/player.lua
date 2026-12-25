-- The player's Lua side: the camera, falling off the level and what a coin does to it. C++ moves it (src/main.cpp): the
-- same entity has a component of the game's own ("Player": its speeds, in the Properties panel) and this script.

local START = vec3(0, 0.6, 3)

function onStart(self)
  -- The camera trails it from behind and above, looking a little ahead. The engine moves it after the physics and the
  -- scripts, so it does not jitter; a bit of smoothing keeps it calm when the player turns.
  camera.follow(self, { offset = vec3(0, 4, 7), lookAhead = 2, smoothing = 0.1 })
end

function onUpdate(self, dt)
  -- Fell off the level: back to the start
  if self.position.y < -10 then
    self.position = START
  end
end

-- Its Collision box overlaps another entity's (coin.lua counts the coin)
function onOverlap(self, other)
  if other.name:find("^Coin") then
    glow(0.5) -- a C++ function: src/main.cpp hands it to the scripts
  end
end
