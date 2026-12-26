-- A guard that duels. It has the player's body and rules (combat/duelist.lua), stamina included: it cannot swing for
-- ever, and its shield breaks. This script is only its judgement.
--
-- patrol  walks between its points until it sees the player, or is hit
-- chase   goes to it over the navigation map, up a ladder too
-- duel    circles at a distance for a moment, shield up or down, facing the player...
-- close   ...then, when it is its turn (combat/turns.lua: in a group they do not all come at once), steps in with a swing
--         in mind, and strikes when it is in reach
-- rest    out of breath: backs away until it has some again
-- down    dead, until the player rests or comes back from the dead (world/checkpoint.lua). The save slot knows, so it still
--         lies where it fell when its area is streamed in again, or the game is started again

local Stamina = require("games/duel/scripts/combat/stamina")
local Poise = require("games/duel/scripts/combat/poise")
local Fighter = require("games/duel/scripts/combat/fighter")
local Duelist = require("games/duel/scripts/combat/duelist")
local Moves = require("games/duel/scripts/combat/moves")
local Ground = require("games/duel/scripts/combat/ground")
local Checkpoint = require("games/duel/scripts/world/checkpoint")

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
  openers = "chop, slash, smash", -- the moves it starts with, one at random; a name twice is twice as likely
  room = 1.7,            -- how far it keeps from the others while it circles
  turnSpeed = 420,
  aimSpeed = 200,        -- the same while a swing starts: slow enough to be sidestepped
  tint = vec3(1, 1, 1),
}

local THINK = 0.15
local REPATH = 0.3
local WAIT_BACK = 0.8 -- how much farther out it circles while it is not its turn
local SAME_FLOOR = 1.5 -- how far above or below it the player may be for it to fight
local FOLLOW_UP = { chop = "slash", slash = "chop" }

local function setState(self, state)
  self.state = state
  self.stateTime = 0
end

local function beginDuel(self)
  setState(self, "duel")
  self:stopMoving()
  self.waitingTurn = false
  self.circleFor = self.patience * (0.35 + 0.65 * math.random())
  -- Longer than its turn lasts untaken: asking again before that would keep it, and the others would never get theirs
  local turns = self.player and self.player.valid and self.player.duelist and self.player.duelist.turns
  if turns then
    self.circleFor = math.max(self.circleFor, turns.lapse + 0.1)
  end
  self.circleSide = math.random() < 0.5 and -1 or 1
  self.shieldUp = math.random() < self.guardChance
end

-- Dead since before it was loaded: a body on the ground, once the ground and the pose are there
local function lieDead(self, place)
  self.position, self.rotation = vec3(place.x, place.y, place.z), vec3(0, place.yaw, 0)
  self.body.fighter.health = 0
  self:removeTag("lockable")
  self.model:setVisible(false)
  self.fallIn = 0.1
  setState(self, "down")
end

local function comeBack(self)
  self:setSavedState("dead", nil)
  self.fallIn = nil
  self.model:setVisible(true)
  self.body:revive()
  self:stopMoving() -- a chase it was in, or it would walk back to where that was going
  self:teleport(self.start, { rotation = self.startRotation })
  if not self:hasTag("lockable") then
    self:addTag("lockable")
  end
  self.pace = vec3(0)
  self.lastSeen = -1000
  setState(self, "patrol")
end

function onStart(self)
  Checkpoint.open()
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
        local place = self.position
        self:setSavedState("dead", { x = place.x, y = place.y, z = place.z, yaw = self.rotation.y })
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
  self.apart, self.waitingTurn = vec3(0), false
  self.moves = {}
  for name in string.gmatch(self.openers, "[%w_]+") do
    assert(Moves[name] and Moves[name].reach, "guard: no such opener: " .. name)
    table.insert(self.moves, name)
  end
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
  local dead = self:savedState("dead")
  if dead then
    lieDead(self, dead)
  end
end

-- Whether it may attack now; asked again all along the attack, which keeps the turn
local function takeTurn(self, player)
  local turns = player.duelist and player.duelist.turns
  return not turns or turns:take(self.body, time.elapsed())
end

-- Away from the other guards near it, and the other way round when it would circle off the walkable ground
local function lookAround(self)
  self.apart = vec3(0)
  for _, other in ipairs(engine.findTagged("enemy")) do
    if other ~= self and other.state ~= "down" then
      local way, distance = Ground.way(other.position, self.position, self.right)
      if distance < self.room then
        self.apart = self.apart + way * (1 - distance / self.room)
      end
    end
  end
  if self.state == "duel" and self.pace:length() > 0.1 then
    local feet = self.position - vec3(0, 0.9, 0)
    if nav.walkable(feet) and not nav.walkable(feet + self.pace:normalized() * 0.6) then
      self.circleSide = -self.circleSide
    end
  end
end

-- A velocity that does not leave the walkable ground: without its part away from the player, or none at all
local function onGround(self, velocity, way)
  local feet = self.position - vec3(0, 0.9, 0)
  local function safe(v)
    return v:length() < 0.05 or nav.walkable(feet + v:normalized() * 0.5)
  end
  if safe(velocity) or not nav.walkable(feet) then -- (already off it, or no map: nothing to go by)
    return velocity
  end
  local sideways = velocity - way * math.min(0, velocity:dot(way))
  return safe(sideways) and sideways or vec3(0)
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

local function sameFloor(self, player)
  return math.abs(player.position.y - self.position.y) < SAME_FLOOR
end

function states.chase(self, dt, player, way, distance)
  if distance <= self.duelDistance and sameFloor(self, player) and self.clock - self.lastSeen < 0.5 then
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
  if distance > self.duelDistance * 1.6 or not sameFloor(self, player) then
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
    self.waitingTurn = not takeTurn(self, player)
    if not self.waitingTurn then
      self.plan = open and "smash" or self.moves[math.random(#self.moves)]
      setState(self, "close")
    end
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
  local keep = self.duelDistance + (self.waitingTurn and WAIT_BACK or 0)
  local velocity = around + way * math.max(-1, math.min(1, distance - keep)) + self.apart * 1.5
  return velocity * self.circleSpeed, self.shieldUp
end

function states.close(self, dt, player, way, distance)
  if not takeTurn(self, player) then -- it was staggered on its way in, and another has the turn now
    beginDuel(self)
    self.waitingTurn = true
    return
  end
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
    if self.fallIn then
      self.fallIn = self.fallIn - dt
      if self.fallIn <= 0 then
        self.fallIn = nil
        self.model:setVisible(true)
        self.model:ragdoll(true)
      end
    end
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
    lookAround(self)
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
  if self:navLink() then -- the engine takes it up the ladder
    body:raiseGuard(false)
    body:update(dt, {})
    body:walk(vec3(0))
    return
  end
  local fighting = self.state == "duel" or self.state == "close" or self.state == "rest"

  local carried = body:update(dt, { aim = way, turnSpeed = self.aimSpeed, staminaRate = self.model:param("block") > 0 and 0.5 or 1 })
  if carried then
    body:raiseGuard(false)
    self:stopMoving()
    self.stateTime = 0
    self.pace = carried
    if player and body.performer.move.blow then
      takeTurn(self, player)
    end
    self:move(carried)
    -- The second swing of a combo, as soon as the first lets go
    local follow = FOLLOW_UP[body.performer.name]
    if self.combo and follow and body.performer:inWindow("cancel") and distance < Moves[follow].reach + 0.6 then
      self.combo = false
      body:perform(follow)
    end
    body:walk(vec3(0))
    return
  end

  local velocity, shield = states[self.state](self, dt, player, way, distance)
  body:raiseGuard(shield or false)
  if velocity then
    if self.state ~= "close" then
      velocity = onGround(self, velocity, way)
    end
    self.pace = velocity
    self:move(velocity)
    Ground.turn(self, way, self.turnSpeed * dt)
    body:walk(velocity)
  else
    body:walk(fighting and vec3(0) or self:agentVelocity())
  end
end
