-- Moves the banner carrier back and forth and turns it gently so the hanging banners swing.

local elapsed = 0
local origin = nil

function onStart(self)
  origin = self.position
end

function onUpdate(self, dt)
  elapsed = elapsed + dt
  local x = origin.x + math.sin(elapsed * 1.6) * 2.2
  local z = origin.z + math.sin(elapsed * 0.8) * 0.6
  self.position = vec3(x, origin.y, z)
  self.rotation = vec3(0, math.sin(elapsed * 0.9) * 35.0, 0)
end
