-- A meteor: marks where it will land, falls, and blows up on the first thing it touches. game.lua spawns it from
-- prefabs/meteor.json, which gives it this script, its trail of fire and its light.

-- Tunable values: they show in the Properties panel and are set on `self` before onStart (self.speed, ...)
properties = {
  speed = 9,    -- how fast it starts to fall
  radius = 1.7, -- how far from the impact it still hits
}

-- A flat glowing disc on the floor
local function disc(self, size, color, height)
  return engine.create("Mark", {
    model = "cylinder",
    position = vec3(self.position.x, height, self.position.z),
    scale = vec3(size, 0.01, size),
    color = vec3(0),
    emission = color,
    glow = 1,
    tags = { "meteor" },
  })
end

function onStart(self)
  self.velocity = vec3(0, -self.speed, 0)
  -- The danger area, and a brighter disc that fills it by the time the meteor lands
  self.area = disc(self, self.radius * 2, vec3(0.25, 0.03, 0.02), 0.03)
  self.fill = disc(self, 0.1, vec3(1, 0.15, 0.05), 0.04)
  tween.to(self.fill, "scale", vec3(self.radius * 2, 0.01, self.radius * 2), 1)
end

-- Its physics body touched another one
function onContact(self, other)
  if self.landed then return end
  self.landed = true
  self.area:destroy()
  self.fill:destroy()
  game.impact(self.position, self.radius)
  self:destroy()
end
