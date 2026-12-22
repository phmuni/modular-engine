-- A guard that duels. It has the player's body and rules (combat/duelist.lua), stamina included: it cannot swing for
-- ever, and its shield breaks. This script is only its judgement.
--
-- patrol  walks between its points until it sees the player, or is hit
-- chase   goes to it over the navigation map
-- duel    circles at a distance for a moment, shield up or down, facing the player...
-- close   ...then steps in with a swing in mind, and strikes when it is in reach
-- rest    out of breath: backs away until it has some again
-- down    dead, until the player comes back

local Stamina = require("games/duel/scripts/combat/stamina")
local Poise = require("games/duel/scripts/combat/poise")
local Fighter = require("games/duel/scripts/combat/fighter")
local Duelist = require("games/duel/scripts/combat/duelist")
local Moves = require("games/duel/scripts/combat/moves")
local Ground = require("games/duel/scripts/combat/ground")

properties = {
  title = "Burg Guard",
  patrol = "",           -- the names of the entities to walk between: "Point A, Point B"
  health = 130,
  stamina = 90,
  staminaRegen = 28,
  poise = 40,
  patrolSpeed = 0.9,
  chaseSpeed = 3.0,
  closeSpeed = 2.6,
  circleSpeed = 1.3,
  sightRange = 14,
  sightAngle = 120,
  loseTime = 6,          -- seconds out of sight before it gives up
  duelDistance = 3.0,    -- where it circles
  patience = 1.6,        -- seconds it circles at most before it comes in
  guardChance = 0.6,     -- of circling with the shield up
  reactChance = 0.45,    -- of raising it against a swing it sees coming
  comboChance = 0.5,     -- of a second swing after the first
  turnSpeed = 420,
  aimSpeed = 200,        -- the same while a swing starts: slow enough to be sidestepped
  tint = vec3(1, 1, 1),
}

local THINK = 0.15
local REPATH = 0.3
local OPENERS = { "chop", "slash", "smash" }
local FOLLOW_UP = { chop = "slash", slash = "chop" }

local function setState(self, state)
  self.state = state
  self.stateTime = 0
end

local function beginDuel(self)
  setState(self, "duel")
  self:stopMoving()
  self.circleFor = self.patience * (0.35 + 0.65 * math.random())
  self.circleSide = math.random() < 0.5 and -1 or 1
  self.shieldUp = math.random() < self.guardChance
end

local function comeBack(self)
  self.body:revive()
  self:teleport(self.start, { rotation = self.startRotation })
  if not self:hasTag("lockable") then
    self:addTag("lockable")
  end
  self.pace = vec3(0)
  self.lastSeen = -1000
  setState(self, "patrol")
end

function onStart(self)
  self.start, self.startRotation = self.position, self.rotation
  self.pace = vec3(0)
  self.clock, self.lastSeen = 0, -1000
  self.think, self.repath, self.waiting, self.waypoint = 0, 0, 0, 0
  self.circleFor, self.circleSide, self.shieldUp, self.combo = 0, 1, false, false
  self.body = Duelist.new(self, {
    foes = "player",
    fighter = Fighter.new({
      health = self.health,
      stamina = Stamina.new({ max = self.stamina, regen = self.staminaRegen }),
      poise = Poise.new({ max = self.poise }),
      guard = { angle = 70, share = 0 },
    }),
    onReceive = function(outcome)
      self.lastSeen = self.clock -- it knows where that came from
      if outcome == "killed" then
        setState(self, "down")
        self:stopMoving()
        self.model:lookAt(nil)
        self:removeTag("lockable")
      elseif self.state == "patrol" and outcome ~= "dead" then
        beginDuel(self)
      end
    end,
  })
  self.model = self.body.model
  self.body.title = self.title
  self.body.onPlayerReturned = function() comeBack(self) end
  self:addTag("lockable")
  setState(self, "patrol")
  self.points = {}
  for name in string.gmatch(self.patrol, "[^,]+") do
    local point = engine.find((name:gsub("^%s+", ""):gsub("%s+$", "")))
    if point then
      table.insert(self.points, point.position)
    end
  end
  if self.tint ~= vec3(1, 1, 1) then
    self.model:setColor(self.tint, "Knight_Cape")
    self.model:setColor(self.tint, "Knight_Body")
  end
end

local function look(self, player)
  if player and not player.dead and self:canSee(player, { range = self.sightRange, angle = self.sightAngle }) then
    self.lastSeen = self.clock
    self.model:lookAt(player, { maxAngle = 60, weight = 0.9 })
  else
    self.model:lookAt(nil)
  end
end

local states = {}

function states.patrol(self, dt)
  if self.clock - self.lastSeen < 0.5 then
    setState(self, "chase")
    self.repath = 0
    return
  end
  if #self.points == 0 or self:agentState() == "moving" then
    return
  end
  self.waiting = self.waiting - dt
  if self.waiting <= 0 then
    self:setAgentSpeed(self.patrolSpeed)
    self.waypoint = self.waypoint % #self.points + 1
    self.waiting = self:moveTo(self.points[self.waypoint]) and 1.5 or 0.5 -- no map yet: again soon
  end
end

function states.chase(self, dt, player, way, distance)
  if distance <= self.duelDistance and self.clock - self.lastSeen < 0.5 then
    beginDuel(self)
    return
  end
  self.repath = self.repath - dt
  if self.repath <= 0 then
    self.repath = REPATH
    self:setAgentSpeed(self.chaseSpeed)
    self:moveTo(player.position)
  end
end

function states.duel(self, dt, player, way, distance)
  if distance > self.duelDistance * 1.6 then
    setState(self, "chase")
    self.repath = 0
    return
  end
  local theirs = player.duelist
  -- A broken guard is an invitation
  local open = theirs and theirs.performer:doing("guardBroken")
  if self.body.fighter.stamina:fraction() < 0.25 then
    setState(self, "rest")
  elseif open or self.stateTime >= self.circleFor then
    self.plan = open and "smash" or OPENERS[math.random(#OPENERS)]
    setState(self, "close")
  end
  -- A swing it sees coming: once per swing, it raises the shield or it does not
  local swing = theirs and theirs.performer.move
  if swing ~= self.watched then
    self.watched = swing
    if swing and swing.blow and distance < 2.6 and math.random() < self.reactChance then
      self.shieldUp = true
    end
  end
  -- Around the player, keeping the distance
  local around = vec3(-way.z, 0, way.x) * self.circleSide
  return (around + way * math.max(-1, math.min(1, distance - self.duelDistance))) * self.circleSpeed, self.shieldUp
end

function states.close(self, dt, player, way, distance)
  if distance <= Moves[self.plan].reach then
    if self.body:perform(self.plan) then
      self.combo = math.random() < self.comboChance
    end
    beginDuel(self) -- what it does once the swing is over
    return
  end
  if self.stateTime > 2 then
    beginDuel(self) -- the player keeps away
    return
  end
  return way * self.closeSpeed, false
end

function states.rest(self, dt, player, way, distance)
  if self.body.fighter.stamina:fraction() > 0.7 then
    beginDuel(self)
    return
  end
  return distance < self.duelDistance * 1.3 and way * -self.circleSpeed or vec3(0), false
end

function onUpdate(self, dt)
  self.clock = self.clock + dt
  self.stateTime = self.stateTime + dt
  local body = self.body
  if self.state == "down" then
    body:update(dt, {})
    self:move(vec3(0))
    return
  end
  if not self.player or not self.player.valid then
    self.player = engine.findTagged("player")[1]
  end
  local player = self.player
  self.think = self.think - dt
  if self.think <= 0 then
    self.think = THINK
    look(self, player)
  end
  if self.state ~= "patrol" and (not player or player.dead or self.clock - self.lastSeen > self.loseTime) then
    self:stopMoving()
    self:move(vec3(0))
    self.waiting = 1
    self.lastSeen = -1000
    setState(self, "patrol")
  end

  local way, distance = self.forward, math.huge
  if player then
    way, distance = Ground.way(self.position, player.position, self.forward)
  end
  local fighting = self.state == "duel" or self.state == "close" or self.state == "rest"

  local carried = body:update(dt, { aim = way, turnSpeed = self.aimSpeed, staminaRate = self.model:param("block") > 0 and 0.5 or 1 })
  if carried then
    body:raiseGuard(false)
    self:stopMoving()
    self.stateTime = 0
    self.pace = carried
    self:move(carried)
    -- The second swing of a combo, as soon as the first lets go
    local follow = FOLLOW_UP[body.performer.name]
    if self.combo and follow and body.performer:inWindow("cancel") and distance < Moves[follow].reach + 0.6 then
      self.combo = false
      body:perform(follow)
    end
    body:walk(vec3(0), true)
    return
  end

  local velocity, shield = states[self.state](self, dt, player, way, distance)
  body:raiseGuard(shield or false)
  if velocity then
    self.pace = velocity
    self:move(velocity)
    Ground.turn(self, way, self.turnSpeed * dt)
    body:walk(velocity, true)
  else
    body:walk(fighting and vec3(0) or self:agentVelocity(), false)
  end
end
