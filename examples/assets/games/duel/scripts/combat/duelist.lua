-- The body the player and the guards share: a capsule with a model under it, a sword on its hand, a Fighter for the
-- rules and a Performer for the moves. The scripts on top (player.lua, guard.lua) only decide what to do.
--
-- Some blows two share (combat/critical.lua): `strikeCritical` begins one if somebody near is open to it.
--
-- `untouchable` makes every blow miss, while it is set (a rest at a bonfire, a boss's roar).
--
-- An entity's `duelist` field is how another one's sword reaches it.

local Performer = require("games/duel/scripts/combat/performer")
local Critical = require("games/duel/scripts/combat/critical")
local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")
local Moves = require("games/duel/scripts/combat/moves")

local Duelist = {}
Duelist.__index = Duelist

-- What one lap of the Climb clip takes a knight up: two rungs of world/ladder.lua (tools/addClimbClip.py)
local CLIMB_LAP = 0.4

-- The ribbon its blade leaves while it can hurt (see `swing`)
local function trail(sword)
  local ribbon = sword:addTrail()
  ribbon.active = false
  ribbon.lifetime = 0.16
  ribbon.startColor, ribbon.startAlpha = vec3(0.75, 0.85, 1), 0.35
  ribbon.endColor, ribbon.endAlpha = vec3(0.4, 0.55, 1), 0
end

-- options: fighter (combat/fighter.lua), foes (the tag of whom its sword hurts), onReceive(outcome, attacker), staggerMove
-- (what it plays when its poise breaks, "stagger" without it), backstab (false: its back is no weaker than the rest of it)
function Duelist.new(entity, options)
  local self = setmetatable({}, Duelist)
  self.entity = entity
  self.fighter = options.fighter
  self.foes = options.foes
  self.onReceive = options.onReceive
  self.staggerMove = options.staggerMove or "stagger"
  self.backstab = options.backstab ~= false
  self.model = entity:children()[1]
  self.size = self.model.scale.y / 0.8 -- 1 is the knight's
  for _, part in ipairs(self.model:children()) do
    if part:hasHitbox() then
      self.sword = part
      trail(part)
    end
  end
  self.performer = Performer.new(self.model, Moves)
  entity.duelist = self
  return self
end

-- Starts a move if it may and can pay for it
function Duelist:perform(name)
  local stamina = self.fighter.stamina
  if self.fighter:dead() or not self.performer:free() or (stamina and not stamina:canAct()) or self.entity:navLink() then
    return false
  end
  if not self.performer:start(name) then
    return false
  end
  if stamina then
    stamina:spend(Moves[name].cost or 0)
  end
  if Moves[name].blow then
    Feedback.sound("swing", self.entity.position, 0.5)
  end
  return true
end

-- A blow that takes two, when somebody is open to one now
function Duelist:strikeCritical()
  local stamina = self.fighter.stamina
  if self.fighter:dead() or not self.performer:free() or (stamina and not stamina:canAct()) then
    return false
  end
  local kind, foe = Critical.find(self)
  if not kind or not Critical.start(self, kind, foe) then
    return false
  end
  if stamina then
    stamina:spend(self.performer.move.cost or 0)
  end
  Feedback.sound("swing", self.entity.position, 0.5)
  return true
end

function Duelist:raiseGuard(up)
  self.model:setParam("block", up and not self.performer:busy() and not self.fighter:dead())
end

function Duelist:guarding()
  local shield = self.model:animationLayerState("upper")
  return not self.performer:busy() and (shield == "block" or shield == "blocking")
end

-- Nothing hurts it now: a dodge, someone getting up, or a blow it shares with another
function Duelist:invulnerable()
  return self.untouchable or self.performer:inWindow("invulnerable") or self.entity:pairedWith() ~= nil
end

-- Where a blow from `attacker` lands on it
local function chestOf(self, attacker)
  local chest = self.entity.position + vec3(0, 0.35, 0)
  return attacker and chest + Ground.way(self.entity.position, attacker.position) * 0.35 or chest
end

function Duelist:bleed(attacker, count)
  local chest = chestOf(self, attacker)
  Feedback.sparks(chest, vec3(0.8, 0.08, 0.05), count)
  Feedback.sound("hit", chest)
end

-- What a blow looks like on whom it lands
local function react(self, outcome, blow, attacker)
  local entity = self.entity
  local chest = chestOf(self, attacker)
  if outcome == "blocked" or outcome == "guardBroken" then
    Feedback.sparks(chest, vec3(1, 0.8, 0.4), outcome == "blocked" and 14 or 30)
    Feedback.sound(outcome == "blocked" and "block" or "guard_break", chest)
  elseif outcome ~= "dodged" and outcome ~= "dead" then
    self:bleed(attacker, 18)
  end
  if outcome == "guardBroken" or outcome == "staggered" or outcome == "killed" then
    entity:finishNavLink() -- off the ladder
  end
  if outcome == "guardBroken" then
    self.performer:start("guardBroken", true)
  elseif outcome == "staggered" then
    self.performer:start(self.staggerMove, true)
  elseif outcome == "killed" then
    self.performer:stop()
    self.model:setParam("block", false)
    local push = attacker and Ground.way(attacker.position, entity.position) or vec3(0)
    self.model:ragdoll(true, { impulse = (push + vec3(0, 0.35, 0)):normalized() * 90 })
  elseif (outcome == "hit" or outcome == "blocked") and self.model:animationLayerState("hit") == "none" then
    self.model:trigger("hit")
  end
end

local function take(self, blow, attacker, situation)
  local outcome = self.fighter:receive(blow, situation)
  react(self, outcome, blow, attacker)
  if self.onReceive then
    self.onReceive(outcome, attacker)
  end
  return outcome
end

-- A blow from `attacker`; what became of it (see combat/fighter.lua)
function Duelist:receive(blow, attacker)
  return take(self, blow, attacker, {
    invulnerable = self:invulnerable(),
    guarding = self:guarding(),
    exposed = self.performer:doing("guardBroken"),
    facing = attacker and self.entity.forward:dot(Ground.way(self.entity.position, attacker.position)) or -1,
  })
end

-- A blow that nothing stops: the end of a critical one
function Duelist:suffer(blow, attacker)
  return take(self, blow, attacker, {})
end

-- Up again, whole
function Duelist:revive()
  if self.model:isRagdoll() then
    self.model:ragdoll(false, { blendBack = 0.6 })
  end
  self.performer:stop()
  self.fighter:revive()
end

local function swing(self)
  local move = self.performer.move
  local open = move ~= nil and move.blow ~= nil and self.performer:inWindow("damage")
  self.sword.trail.active = open
  for _, hit in ipairs(self.sword:sweep(open)) do
    local target = hit.entity
    if target and target.duelist and target:hasTag(self.foes) then
      local outcome = target.duelist:receive(move.blow, self.entity)
      if outcome ~= "dodged" and outcome ~= "dead" then
        Feedback.land(move.stop or 0.05, outcome, target:hasTag("player"))
        self.lastFoe = target
      end
    end
  end
end

-- Every frame. `options`: aim (the direction its moves turn to), turnSpeed, staminaRate (while it is not in a move).
-- Returns the velocity of the move it is in, or nil when its owner may walk.
function Duelist:update(dt, options)
  local performer = self.performer
  performer:update(dt)
  Critical.update(self)
  -- Nothing comes back in the middle of a move
  self.fighter:update(dt, performer:busy() and 0 or options.staminaRate or 1)
  if self.sword then
    if self.fighter:dead() then
      self.sword.trail.active = false
    else
      swing(self)
    end
  end
  if not performer:busy() then
    return nil
  end
  if performer.move.seize and not self.critical and performer:inWindow("seize") then
    Critical.seize(self, performer.move.seize)
  end
  if options.aim and performer:inWindow("aim") then
    Ground.turn(self.entity, options.aim, (options.turnSpeed or 360) * dt)
  end
  return performer:inWindow("lunge") and self.entity.forward * (performer.move.lunge or 0) or vec3(0)
end

-- On a ladder both hands are for the rungs
local function holdRungs(self, holds)
  if holds ~= (self.climbs or false) then
    self.climbs = holds
    self.model:setVisible(not holds, "1H_Sword")
    self.model:setVisible(not holds, "Round_Shield")
    self.model:setParam("climbing", holds)
  end
end

-- What the machine needs to walk the model: how fast, and how much of it is ahead and to the side of where it faces. On
-- a ladder it climbs, and walks over the edge at the top.
function Duelist:walk(velocity)
  local entity, model = self.entity, self.model
  local ladder = entity:climbing()
  local overEdge = ladder and ladder.over and ladder.height >= ladder.length
  holdRungs(self, ladder ~= nil and not overEdge)
  if ladder then
    model:setParam("climb", ladder.height / (CLIMB_LAP * self.size))
    velocity = overEdge and entity.forward * ladder.speed or vec3(0)
  end
  model:setParam("speed", velocity:length())
  model:setParam("forward", velocity:dot(entity.forward))
  model:setParam("side", velocity:dot(entity.right))
  model:setParam("grounded", entity.onGround or overEdge or false)
end

return Duelist
