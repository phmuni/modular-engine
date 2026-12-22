-- What a blow feels like: a short stop of the world, a kick of the camera's field of view, sparks and a sound. Nothing
-- here changes who wins. One script (the player's) calls `update` every frame.

local Feedback = {}

local SOUNDS = "games/duel/sounds/"
local STOPPED = 0.05  -- the speed of time during the stop
local KICK = 2.5      -- degrees the view narrows by
local KICK_TIME = 0.18

local stop, kick, sparks, ring = 0, 0, nil, nil
local scale, fov -- what the stop and the kick change, as they found it; nil while there is none

function Feedback.reset()
  -- One cut short (the player went away in the middle of it)
  if scale then
    time.setScale(scale)
  end
  stop, kick, scale, fov = 0, 0, nil, nil
end

function Feedback.stop(seconds)
  scale = scale or time.scale()
  fov = fov or camera.fov()
  stop = math.max(stop, seconds)
  kick = KICK_TIME
  time.setScale(scale * STOPPED)
end

function Feedback.sound(name, position, volume)
  sound.playAt(SOUNDS .. name .. ".wav", position, volume or 1, 0.92 + math.random() * 0.16)
end

function Feedback.sparks(position, color, count)
  if not sparks or not sparks.valid then
    sparks = engine.create("Duel Sparks", { position = position })
    sparks:addParticles()
    local emitter = sparks.particles
    emitter.active = false
    emitter.lifetime, emitter.speed, emitter.speedVariance = 0.35, 3.5, 2
    emitter.size, emitter.sizeDecay = 0.05, 0.1
    emitter.gravity = vec3(0, -9, 0)
    emitter.shape, emitter.radius, emitter.additive = "sphere", 0.05, true
  end
  sparks.position = position
  sparks.particles.startColor = color
  sparks.particles.endColor = color * 0.4
  sparks:burst(count)
end

-- Dust thrown out along the ground, up to about `radius`
function Feedback.ring(position, radius)
  if not ring or not ring.valid then
    ring = engine.create("Duel Ring", { position = position })
    ring:addParticles()
    local emitter = ring.particles
    emitter.active = false
    emitter.shape, emitter.innerRadius, emitter.outerRadius, emitter.thickness = "ring", 0.2, 0.5, 0.05
    emitter.lifetime, emitter.speedVariance, emitter.gravity = 0.55, 0.5, vec3(0, 0.4, 0)
    emitter.size, emitter.sizeDecay = 0.35, 2.2
    emitter.startColor, emitter.endColor = vec3(1, 0.62, 0.3), vec3(0.45, 0.35, 0.3)
    emitter.startAlpha, emitter.endAlpha, emitter.additive = 0.6, 0, false
    emitter.maxParticles = 300
  end
  ring.position = position + vec3(0, 0.15, 0)
  ring.particles.speed = radius / 0.55
  ring:burst(140)
end

-- `dt` is the game's, slowed by the stop itself: the time that really passed is counted
function Feedback.update(dt)
  local real = dt / math.max(time.scale(), 0.001)
  if stop > 0 then
    stop = stop - real
    if stop <= 0 then
      time.setScale(scale)
      scale = nil
    end
  end
  if kick > 0 then
    kick = math.max(0, kick - real)
    camera.setFov(fov - KICK * kick / KICK_TIME)
    if kick == 0 then
      fov = nil
    end
  end
end

return Feedback
