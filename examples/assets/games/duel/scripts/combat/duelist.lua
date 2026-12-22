-- The body the player and the guards share: a capsule with a model under it, a sword on its hand, a Fighter for the
-- rules and a Performer for the moves. The scripts on top (player.lua, guard.lua) only decide what to do.
--
-- `untouchable` makes every blow miss, while it is set (a rest at a bonfire, a boss's roar).
--
-- An entity's `duelist` field is how another one's sword reaches it.

local Performer = require("games/duel/scripts/combat/performer")
local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")
local Moves = require("games/duel/scripts/combat/moves")

local Duelist = {}
Duelist.__index = Duelist

-- The ribbon its blade leaves while it can hurt (see `swing`)
local function trail(sword)
  local ribbon = sword:addTrail()
  ribbon.active = false
  ribbon.lifetime = 0.16
  ribbon.startColor, ribbon.startAlpha = vec3(0.75, 0.85, 1), 0.35
  ribbon.endColor, ribbon.endAlpha = vec3(0.4, 0.55, 1), 0
end

-- options: fighter (combat/fighter.lua), foes (the tag of whom its sword hurts), onReceive(outcome, attacker), staggerMove
-- (what it plays when its poise breaks, "stagger" without it)
function Duelist.new(entity, options)
  local self = setmetatable({}, Duelist)
  self.entity = entity
  self.fighter = options.fighter
  self.foes = options.foes
  self.onReceive = options.onReceive
  self.staggerMove = options.staggerMove or "stagger"
  self.model = entity:children()[1]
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
  if self.fighter:dead() or not self.performer:free() or (stamina and not stamina:canAct()) then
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

function Duelist:raiseGuard(up)
  self.model:setParam("block", up and not self.performer:busy() and not self.fighter:dead())
end

function Duelist:guarding()
  local shield = self.model:animationLayerState("upper")
  return not self.performer:busy() and (shield == "block" or shield == "blocking")
end

-- What a blow looks like on whom it lands
local function react(self, outcome, blow, attacker)
  local entity = self.entity
  local chest = entity.position + vec3(0, 0.35, 0)
  if attacker then
    chest = chest + Ground.way(entity.position, attacker.position) * 0.35
  end
  if outcome == "blocked" or outcome == "guardBroken" then
    Feedback.sparks(chest, vec3(1, 0.8, 0.4), outcome == "blocked" and 14 or 30)
    Feedback.sound(outcome == "blocked" and "block" or "guard_break", chest)
  elseif outcome ~= "dodged" and outcome ~= "dead" then
    Feedback.sparks(chest, vec3(0.8, 0.08, 0.05), 18)
    Feedback.sound("hit", chest)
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

-- A blow from `attacker`; what became of it (see combat/fighter.lua)
function Duelist:receive(blow, attacker)
  local facing = attacker and self.entity.forward:dot(Ground.way(self.entity.position, attacker.position)) or -1
  local outcome = self.fighter:receive(blow, {
    invulnerable = self.untouchable or self.performer:inWindow("invulnerable"),
    guarding = self:guarding(),
    exposed = self.performer:doing("guardBroken"),
    facing = facing,
  })
  react(self, outcome, blow, attacker)
  if self.onReceive then
    self.onReceive(outcome, attacker)
  end
  return outcome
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
  if options.aim and performer:inWindow("aim") then
    Ground.turn(self.entity, options.aim, (options.turnSpeed or 360) * dt)
  end
  return performer:inWindow("lunge") and self.entity.forward * (performer.move.lunge or 0) or vec3(0)
end

-- What the machine needs to walk the model: the velocity, and whether it keeps facing someone (then it sidesteps)
function Duelist:walk(velocity, facingFoe)
  local entity, model = self.entity, self.model
  local speed = velocity:length()
  local ahead, side = velocity:dot(entity.forward), velocity:dot(entity.right)
  local gait = 0 -- ahead
  if facingFoe and speed > 0.1 then
    if math.abs(side) > math.abs(ahead) then
      gait = 1
    elseif ahead < 0 then
      gait = 2
    end
  end
  model:setParam("gait", gait)
  model:setParam("side", math.max(-1, math.min(1, side / 2)))
  model:setParam("speed", speed)
  model:setParam("grounded", entity.onGround)
end

return Duelist
