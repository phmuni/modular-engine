-- The boss: the body and rules of the others (combat/duelist.lua), and a judgement of its own. It has no shield and never
-- tires; what beats it is reading its moves, and its poise, whose end leaves it open for a moment.
--
-- asleep  until someone comes through its fog (world/fog_gate.lua calls `awaken`), or strikes it
-- fight   walks up to the player, waits a moment, and plays a pattern (combat/patterns.lua) that fits the distance
-- rage    half its health gone: a roar, nothing hurts it meanwhile, and then the second phase: shorter waits and more patterns
-- down    dead for good: no rest brings it back (its scene has no "respawn" for it), and its body fades away
--
-- When the player comes back from the dead it is asleep and whole again.

local Poise = require("games/duel/scripts/combat/poise")
local Fighter = require("games/duel/scripts/combat/fighter")
local Duelist = require("games/duel/scripts/combat/duelist")
local Moves = require("games/duel/scripts/combat/moves")
local Patterns = require("games/duel/scripts/combat/patterns")
local Wave = require("games/duel/scripts/combat/wave")
local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")
local Checkpoint = require("games/duel/scripts/world/checkpoint")

properties = {
  title = "Warden of the Choir",
  health = 300,
  poise = 110,
  rageAt = 0.5,          -- the share of its health where the second phase starts
  pause = 1.3,           -- seconds between patterns, at most
  ragePause = 0.6,
  walkSpeed = 1.5,       -- around the player
  chaseSpeed = 3.0,
  keep = 2.8,            -- the distance it walks around at
  turnSpeed = 300,
  aimSpeed = 130,        -- while a swing starts: slow enough to be sidestepped
  tint = vec3(0.25, 0.2, 0.3),
  rageGlow = vec3(1, 0.18, 0.05),
}

local PATTERNS = {
  { moves = { "bossSweep" }, near = 0, far = 3.2, weight = 2 },
  { moves = { "bossChop" }, near = 0, far = 3.2, weight = 2 },
  { moves = { "bossSweep", "bossChop" }, near = 0, far = 3.0, weight = 2 },
  { moves = { "bossImpale" }, near = 1.5, far = 4.5, weight = 2, cooldown = 10 },
  { moves = { "bossLunge" }, near = 4, far = 8.5, weight = 3, cooldown = 4 },
  { moves = { "bossSlam" }, near = 0, far = 4, phase = 2, weight = 3, cooldown = 7 },
  { moves = { "bossSweep", "bossChop", "bossSweep", "bossSlam" }, near = 0, far = 3.0, phase = 2, weight = 2, cooldown = 9 },
}

local FEET = vec3(0, 1.8, 0)
local REPATH = 0.3
local FADE_AFTER = 4 -- seconds its body lies there

local function setState(self, state)
  self.state = state
  self.fighting = state == "fight" or state == "rage"
end

local function glow(self, on)
  self.model:setEmission(on and self.rageGlow or vec3(0), on and 0.5 or 0, "Knight_Cape")
end

local function nextPause(self)
  self.pauseLeft = (self.phase == 1 and self.pause or self.ragePause) * (0.5 + 0.5 * math.random())
  self.side = math.random() < 0.5 and -1 or 1
end

local function sleep(self)
  setState(self, "asleep")
  self.phase, self.chain, self.waved = 1, nil, false
  self.body.untouchable = false
  self.patterns:reset()
  self:removeTag("lockable")
  self.model:lookAt(nil)
  glow(self, false)
end

local function awaken(self, player)
  if self.state ~= "asleep" then
    return
  end
  self.player = player
  player.bossFight = self
  self:addTag("lockable")
  nextPause(self)
  setState(self, "fight")
end

local function die(self)
  setState(self, "down")
  self.chain = nil
  self:stopMoving()
  self.model:lookAt(nil)
  self:removeTag("lockable")
  self:setSavedState("defeated", true)
  if self.player and self.player.valid and self.player.announce then
    self.player:announce("GREAT ENEMY FELLED")
  end
  self:run(function()
    wait(FADE_AFTER)
    Feedback.ring(self.position - FEET, 2)
    self:destroy() -- and gone from the save slot too
  end)
end

function onStart(self)
  Checkpoint.open()
  if self:savedState("defeated") then -- the game was closed while its body was still there
    self:destroy()
    return
  end
  self.start, self.startRotation = self.position, self.rotation
  self.clock, self.repath, self.sees, self.think = 0, 0, false, 0
  self.patterns = Patterns.new(PATTERNS)
  self.body = Duelist.new(self, {
    foes = "player",
    fighter = Fighter.new({ health = self.health, poise = Poise.new({ max = self.poise }) }),
    backstab = false,
    staggerMove = "guardBroken", -- its poise broken, it is as open as a broken guard
    onReceive = function(outcome, attacker)
      if outcome == "killed" then
        die(self)
      elseif self.state == "asleep" and attacker and attacker.duelist then
        awaken(self, attacker)
      end
    end,
  })
  self.model = self.body.model
  self.body.title = self.title
  self.body.onPlayerReturned = function()
    if self.state == "down" then
      return
    end
    self.body:revive()
    self:stopMoving()
    self:teleport(self.start, { rotation = self.startRotation })
    sleep(self)
  end
  self.awaken = awaken
  self.model:setColor(self.tint, "Knight_Cape")
  self.model:setColor(self.tint, "Knight_Body")
  sleep(self)
end

local function startChain(self, pattern)
  if self.body:perform(pattern.moves[1]) then
    self.chain, self.link = pattern, 1
    self.waved = false
  end
end

-- During a move: the wave of a slam, and the next move of the pattern
local function duringMove(self, distance)
  local performer = self.body.performer
  local move = performer.move
  if move.wave and not self.waved and performer:inWindow("impact") then
    self.waved = true
    Wave.strike(self.position - FEET + self.forward * 1.6, move.wave, "player", self)
  end
  local follow = self.chain and self.chain.moves[self.link + 1]
  if follow and performer:inWindow("cancel") then
    if distance > Moves[follow].reach then
      self.chain = nil -- the player got away
    elseif self.body:perform(follow) then
      self.link = self.link + 1
      self.waved = false
    end
  end
end

local function rage(self)
  setState(self, "rage")
  self.chain = nil
  self:stopMoving()
  self.body.untouchable = true
  self.body.performer:start("bossRoar", true)
  Feedback.sound("roar", self.position)
  Feedback.shake(0.8, 1.2)
end

-- Walks up to the player, or around it once near
local function walk(self, dt, player, way, distance)
  if distance > self.keep + 1 or not self.sees then
    self.repath = self.repath - dt
    if self.repath <= 0 then
      self.repath = REPATH
      self:setAgentSpeed(self.chaseSpeed)
      self:moveTo(player.position)
    end
    self.body:walk(self:agentVelocity())
    return
  end
  self:stopMoving()
  self.repath = 0
  local around = vec3(-way.z, 0, way.x) * self.side
  local velocity = (around + way * math.max(-1, math.min(1, distance - self.keep))) * self.walkSpeed
  self:move(velocity)
  Ground.turn(self, way, self.turnSpeed * dt)
  self.body:walk(velocity)
end

function onUpdate(self, dt)
  if not self.body then
    return -- already defeated
  end
  self.clock = self.clock + dt
  local body, player = self.body, self.player
  if not self.fighting or not player or not player.valid or player.dead then
    if self.fighting then
      self:stopMoving()
    end
    local carried = body:update(dt, {}) -- a swing it was in ends
    self:move(carried or vec3(0))
    if not carried and self.state ~= "down" then
      body:walk(vec3(0))
    end
    return
  end

  self.think = self.think - dt
  if self.think <= 0 then
    self.think = 0.15
    self.sees = self:canSee(player, { range = 60, angle = 360 })
    self.model:lookAt(player, { maxAngle = 60, weight = 0.9 })
  end
  local way, distance = Ground.way(self.position, player.position, self.forward)
  local carried = body:update(dt, { aim = way, turnSpeed = self.aimSpeed })
  if carried then
    self:stopMoving()
    self:move(carried)
    body:walk(vec3(0))
    if self.state == "fight" then
      duringMove(self, distance)
    end
    self.moved = true
    return
  end
  if self.state == "rage" then -- the roar is over
    self.phase = 2
    body.untouchable = false
    glow(self, true)
    Feedback.ring(self.position - FEET, 3)
    nextPause(self)
    setState(self, "fight")
  elseif self.moved then
    self.chain = nil
    nextPause(self)
  end
  self.moved = false
  if self.phase == 1 and body.fighter:healthFraction() <= self.rageAt then
    rage(self)
    return
  end
  self.pauseLeft = self.pauseLeft - dt
  local pattern = self.pauseLeft <= 0 and self.sees and self.patterns:pick(distance, self.phase, self.clock)
  if pattern then
    self:stopMoving()
    startChain(self, pattern)
  else
    walk(self, dt, player, way, distance)
  end
end
