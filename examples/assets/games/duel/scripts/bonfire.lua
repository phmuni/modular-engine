-- A bonfire: lit once (kept in the save slot), rested at from then on. The player (player.lua) finds it by the tag "usable" and
-- calls `use`; this script has the flame, and the resting is world/checkpoint.lua's.
--
-- The entity has a Light and is tagged "bonfire"; its children (the ash and the sword) are only looks.

local Checkpoint = require("games/duel/scripts/world/checkpoint")

local function burn(self)
  self.lit = true
  self.light.dimmer = 1
  self.particles.active = true
  self.ash:setEmission(vec3(1, 0.3, 0.05), 0.35)
end

function onStart(self)
  Checkpoint.open()
  self.ash = self:children()[1]
  self:addParticles()
  local fire = self.particles
  fire.active = false
  fire.emitRate, fire.lifetime, fire.speed, fire.speedVariance = 70, 0.9, 1.1, 0.4
  fire.size, fire.sizeDecay = 0.34, 0.3
  fire.gravity, fire.direction, fire.spread = vec3(0, 0.6, 0), vec3(0, 1, 0), 0.35
  fire.startColor, fire.endColor = vec3(1, 0.5, 0.12), vec3(0.6, 0.08, 0.02)
  fire.startAlpha, fire.endAlpha, fire.additive = 0.7, 0, true
  fire.offset = vec3(0, 0.1, 0)
  self.light.dimmer = 0
  self.lit = false
  if self:savedState("lit") then
    burn(self)
  end
  -- What the player finds within reach (player.lua). What using it does: "lit" the first time, then "rest" (the caller fades the screen and rests the world)
  self:addTag("usable")
  self.prompt = function(entity)
    return entity.lit and "E   Rest" or "E   Light the bonfire"
  end
  self.use = function(entity, player)
    Checkpoint.set(player)
    if entity.lit then
      return "rest"
    end
    burn(entity)
    entity:setSavedState("lit", true)
    return "lit"
  end
end
