-- What a blow feels like: a short stop of the world, a shake of the view and of the gamepad, sparks and a sound. Nothing
-- here changes who wins. One script (the player's) calls `update` every frame.

local Feedback = {}

local SOUNDS = "games/duel/sounds/"
local STOPPED = 0.05    -- the speed of time during the stop
local SHAKE = 9         -- degrees the view shakes by, for a second of stop
local BLOCKED = 0.5     -- the share of it when a shield takes the blow
local FELT = 1.6        -- and when it is the player who is hit

-- What is going on now. In the module's table, so that it survives an edit of this file while the game runs:
-- `stop` (seconds left), `scale` (the speed of time the stop found, nil without one), `sparks` and `ring` (emitters)
local function now()
  Feedback.state = Feedback.state or { stop = 0 }
  return Feedback.state
end

function Feedback.reset()
  local state = now()
  -- One cut short (the player went away in the middle of it)
  if state.scale then
    time.setScale(state.scale)
  end
  state.stop, state.scale = 0, nil
  camera.stopShake()
end

function Feedback.stop(seconds)
  local state = now()
  state.scale = state.scale or time.scale()
  state.stop = math.max(state.stop, seconds)
  time.setScale(state.scale * STOPPED)
end

-- The view and the gamepad: `degrees` as in camera.shake (1 is a heavy blow)
function Feedback.shake(degrees, seconds)
  camera.shake(degrees, seconds)
  local strength = math.min(1, degrees * 0.6)
  input.rumble(strength, strength * 0.6, seconds * 0.6)
end

-- A blow that landed: `weight` is its move's `stop`, `outcome` what became of it, `onPlayer` whether the player took it
function Feedback.land(weight, outcome, onPlayer)
  Feedback.stop(weight)
  local degrees = weight * SHAKE * (outcome == "blocked" and BLOCKED or 1) * (onPlayer and FELT or 1)
  Feedback.shake(degrees, 0.15 + weight)
end

function Feedback.sound(name, position, volume)
  sound.playAt(SOUNDS .. name .. ".wav", position, volume or 1, 0.92 + math.random() * 0.16)
end

function Feedback.sparks(position, color, count)
  local sparks = now().sparks
  if not sparks or not sparks.valid then
    sparks = engine.create("Duel Sparks", { position = position })
    now().sparks = sparks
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
  local ring = now().ring
  if not ring or not ring.valid then
    ring = engine.create("Duel Ring", { position = position })
    now().ring = ring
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
  local state = now()
  if state.stop > 0 then
    state.stop = state.stop - dt / math.max(time.scale(), 0.001)
    if state.stop <= 0 then
      time.setScale(state.scale)
      state.scale = nil
    end
  end
end

return Feedback
