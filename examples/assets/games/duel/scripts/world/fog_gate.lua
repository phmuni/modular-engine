-- The fog in a boss's doorway: solid, until the player chooses to walk through it. Going to the boss's side wakes it, and
-- then nobody walks through until one of the two is dead. It lifts for good when the boss is.
--
-- The entity stands in the middle of the doorway, on the floor, its forward across it. Its script makes the fog.

local Checkpoint = require("games/duel/scripts/world/checkpoint")

properties = {
  boss = "Boss",                 -- the name of the one behind it
  size = vec3(3.6, 3.6, 0.3),
  through = 1.9,                 -- how far past it one comes out
}

local function ground(self)
  local half = vec3(self.size.x, 0, self.size.x) * 0.5 + vec3(1, 0, 1)
  nav.rebuild(self.position - half - vec3(0, 1, 0), self.position + half + vec3(0, self.size.y, 0))
end

local function raiseWall(self)
  self.wall = engine.create(self.name .. " wall", { model = "box", body = "static", scale = self.size, rotation = self.rotation,
                                                   position = self.position + vec3(0, self.size.y / 2, 0) })
  self.wall:setVisible(false)
  self.wall:setParent(self) -- it goes with the gate when the area is streamed out
end

local function side(self, place)
  return (place - self.position):dot(self.forward) >= 0 and 1 or -1
end

local function boss(self)
  if not self.foe or not self.foe.valid then
    self.foe = engine.find(self.boss)
  end
  return self.foe and self.foe.awaken and self.foe or nil
end

function onStart(self)
  Checkpoint.open()
  self.open = self:savedState("open") or false
  if self.open then
    return
  end
  self:addParticles()
  local fog = self.particles
  fog.shape, fog.halfExtents = "box", vec3(self.size.x / 2, self.size.y / 2, 0.05)
  fog.offset = vec3(0, self.size.y / 2, 0)
  fog.direction, fog.spread = vec3(0, 1, 0), 0.4
  fog.emitRate, fog.lifetime, fog.maxParticles = 150, 2.6, 450
  fog.speed, fog.speedVariance, fog.gravity = 0.15, 0.1, vec3(0)
  fog.size, fog.sizeDecay = 2.4, 1.3
  fog.startColor, fog.endColor = vec3(0.78, 0.8, 0.86), vec3(0.6, 0.63, 0.72)
  fog.startAlpha, fog.endAlpha, fog.additive = 0.3, 0, false
  raiseWall(self)

  -- What the player finds within reach (player.lua)
  self.reach = 2.4
  self.prompt = function(entity, player)
    local foe = boss(entity)
    local aside = math.abs((player.position - entity.position):dot(entity.right))
    return aside < entity.size.x / 2 and entity.wall.valid and foe and not foe.fighting and "E   Walk through the fog" or nil
  end
  self.use = function(entity, player)
    local from = side(entity, player.position)
    local out = entity.position - entity.forward * from * entity.through -- by the middle, not through the doorpost
    out.y = player.position.y
    entity.wall:destroy()
    player:walkThrough(out, function()
      raiseWall(entity)
      local foe = boss(entity)
      if foe and side(entity, foe.position) == -from then
        foe:awaken(player)
      end
    end)
  end
  self:addTag("usable")
end

function onUpdate(self)
  if self.open then
    return
  end
  local foe = boss(self)
  if foe and foe.state == "down" then
    self.open = true
    self:setSavedState("open", true)
    self:removeTag("usable")
    self.particles.active = false
    self.wall:destroy()
    self:run(function()
      wait() -- its body leaves the physics first
      ground(self)
    end)
  end
end
