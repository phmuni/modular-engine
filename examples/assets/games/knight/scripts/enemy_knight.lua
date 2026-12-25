-- An enemy knight, a base to copy: patrols between waypoints, notices the knight, chases it over the navigation map
-- and hits it with its sword. The decisions are here, in Lua; the walking is the engine's:
--
--   * the entity has a NavAgent (components/navAgent.h): `moveTo(point)` sends it, and it plans its way over the map
--     (`nav.build`, see scripts/character_level.lua) around walls and the other agents and walks it with its
--     CharacterController, so gravity, steps and slopes apply. `agentState()` says when it got there.
--   * `canSee(target)` is the eyes: range, field of view and a ray that walls block.
--   * the eyes also turn the head: while it sees the player, `lookAt` points its chest and head at him (docs/characters.md of the engine,
--     "Look-at").
--   * the sword is the player's: a swing's `damage` window (animation events in animators/knight.json) hurts what is in
--     front of it once, through the target's own `takeDamage` field (see knight.lua), which says "hit", "blocked" or
--     "dodged".
--
-- Like the player and the dummy, the entity with the CharacterController is the capsule and the model, which has the
-- animation state machine, hangs under it as its first child. Tag it "enemy" so the player's sword finds it: it has a
-- `takeHit` field too, which makes it flinch, notice where the blow came from, and, after `hitsToDie` of them, go limp (a
-- ragdoll, pushed away from the blow) and, `getUpAfter` seconds later, get up with the pose blending back.
--
-- States: patrol -> chase (it saw the player, or was hit) -> attack (in reach: turn to face, swing, wait) -> chase;
-- out of sight for `loseTime` seconds, it gives up and goes back to patrol. `down` is lying dead until it gets up.

properties = {
  patrol = "",          -- the names of the entities to walk between, in order and in a loop: "Patrol 1 A, Patrol 1 B"
  patrolSpeed = 0.68,   -- units per second: the pace Walking_A covers at the model's scale
  chaseSpeed = 2.4,     -- Running_A covers 2.84; a bit slower, so the player can outrun it
  waitAtPoint = 1.5,    -- seconds it stands at each waypoint
  sightRange = 12,
  sightAngle = 110,     -- degrees, centered on where it faces
  loseTime = 5,         -- seconds out of sight before it gives up
  attackRange = 1.4,    -- distance to the target (on the ground) at which it swings
  attackDamage = 20,
  attackCooldown = 1.2, -- seconds after a swing before the next
  turnSpeed = 360,      -- degrees per second, when it turns to face the target
  hitsToDie = 3,        -- hits from the player's sword before it falls
  getUpAfter = 8,       -- seconds it lies there
  deathPush = 90,       -- the blow that sends it down, kg * units/s: away from the player's sword
  getUpBlend = 0.6,     -- seconds the ragdoll's pose takes to blend back into the animation
  lookAngle = 60,       -- degrees the head and chest turn toward the player at most
  tint = vec3(1, 1, 1), -- multiplies the colors of the cape and the tunic: tell the enemies apart
}

local THINK = 0.2   -- seconds between the eyes' checks
local REPATH = 0.35 -- seconds between the chase's moveTo calls

local function flat(v)
  return vec3(v.x, 0, v.z)
end

-- Turns toward a direction on the ground; true once it faces it (within 12 degrees)
local function turnToward(self, direction, dt)
  local wanted = math.deg(math.atan(-direction.x, -direction.z)) -- a heading of 0 looks down -Z
  local rotation = self.rotation
  local difference = (wanted - rotation.y + 540) % 360 - 180
  local step = self.turnSpeed * dt
  rotation.y = rotation.y + math.max(-step, math.min(step, difference))
  self.rotation = rotation
  return math.abs(difference) < 12
end

-- Forgets who the current swing has hit (the blade's sweep starts over)
local function resetSword(self)
  if self.sword then
    self.sword:resetHitbox()
  end
end

local function setState(self, state)
  self.state = state
  self.stateTime = 0
end

local function die(self, attacker)
  setState(self, "down")
  self:removeTag("lockable") -- the player's lock-on lets go of a fallen enemy
  self:stopMoving()
  self.model:lookAt(nil)
  local push = vec3(0, 0.35, 0)
  if attacker then
    local away = flat(self.position - attacker.position)
    if away:length() > 0.001 then
      push = away:normalized() + push
    end
  end
  self.model:ragdoll(true, { impulse = push:normalized() * self.deathPush })
  self:run(function()
    wait(self.getUpAfter)
    self.model:ragdoll(false, { blendBack = self.getUpBlend })
    self:addTag("lockable")
    self.hits = 0
    resetSword(self)
    setState(self, "patrol")
    self.waiting = 0
  end)
end

-- Called by the script that hit it (the player's sword)
-- `bone` is where the blade struck (see the scene's Hurtboxes component): the head counts twice
local function takeHit(self, attacker, bone)
  if self.state == "down" then
    return false
  end
  self.hits = self.hits + (bone == "head" and 2 or 1)
  self.model:trigger("hit")
  self.alerted = true -- it knows where that came from, even from behind
  self.lastSeen = self.clock
  if self.hits >= self.hitsToDie then
    die(self, attacker)
  end
  return true
end

function onStart(self)
  self.model = self:children()[1]
  for _, part in ipairs(self.model:children()) do
    if part:hasHitbox() then
      self.sword = part -- the blade's capsule (scenes/character.json: "Enemy 1 Sword", on the bone handslot.r)
    end
  end
  self.takeHit = takeHit -- the way another script reaches it: enemy:takeHit()
  self:addTag("lockable") -- the player's camera can lock on it (camera.lockOn)
  self.hits = 0
  self.clock = 0
  self.cooldown = 0
  self.think = 0
  self.repath = 0
  self.sees = false
  self.alerted = false
  self.lastSeen = -1000
  self.waypoint = 0
  self.waiting = 0
  setState(self, "patrol")

  -- The waypoints are entities named in `patrol`; their positions are read once
  self.points = {}
  for name in string.gmatch(self.patrol, "[^,]+") do
    local point = engine.find((name:gsub("^%s+", ""):gsub("%s+$", "")))
    if point then
      table.insert(self.points, point.position)
    else
      print("enemy_knight: no entity named \"" .. name .. "\" for the patrol of " .. self.name)
    end
  end

  local tint = self.tint
  if tint ~= vec3(1, 1, 1) then
    self.model:setColor(tint, "Knight_Cape")
    self.model:setColor(tint, "Knight_Body")
  end
end

-- The player this enemy hunts: the first entity tagged "player"
local function findPlayer(self)
  if not self.player or not self.player.valid then
    self.player = engine.findTagged("player")[1]
  end
  return self.player
end

-- Every THINK seconds: does it see the player? Remembers when it last did.
local function look(self, player)
  if not player or player.dead then
    self.sees = false
    self.alerted = false
    return
  end
  self.sees = self:canSee(player, { range = self.sightRange, angle = self.sightAngle })
  if self.sees then
    self.lastSeen = self.clock
    self.model:lookAt(player, { maxAngle = self.lookAngle, weight = 0.9 }) -- the head follows him as he moves
  else
    self.model:lookAt(nil)
  end
end

-- While the damage window is open, sweeps the blade (a Hitbox on the bone handslot.r) and hurts the player if it passes
-- through him: once per swing, since the sweep reports each target once until the window closes
local function swordHits(self)
  if not self.sword then
    return
  end
  for _, hit in ipairs(self.sword:sweep(self.model:inAnimationWindow("damage"))) do
    local target = hit.entity
    if target:hasTag("player") and target.takeDamage then
      target:takeDamage(self.attackDamage, self)
    end
  end
end

local function patrol(self, dt, player)
  if self.sees or self.alerted then
    self.alerted = false
    setState(self, "chase")
    self.repath = 0
    return
  end
  if #self.points == 0 then
    return
  end
  self:setAgentSpeed(self.patrolSpeed)
  local state = self:agentState()
  if state == "moving" then
    return
  end
  -- Idle, arrived or unreachable: stands for a while, then goes to the next point
  self.waiting = self.waiting - dt
  if self.waiting <= 0 or self.waypoint == 0 then
    self.waypoint = self.waypoint % #self.points + 1
    self.waiting = self.waitAtPoint
    if not self:moveTo(self.points[self.waypoint]) then
      self.waiting = 0.5 -- no map yet, or no ground there: tries again soon
    end
  end
end

local function chase(self, dt, player)
  if not player or player.dead or self.clock - self.lastSeen > self.loseTime then
    setState(self, "patrol") -- gave up: it goes back to its waypoints
    self.waiting = 0
    self.waypoint = 0
    self:stopMoving()
    return
  end
  self:setAgentSpeed(self.chaseSpeed)
  local toPlayer = flat(player.position - self.position)
  if toPlayer:length() <= self.attackRange then
    -- In reach: stands, faces it, and swings when the last swing is over
    self:stopMoving()
    local facing = turnToward(self, toPlayer, dt)
    if facing and self.cooldown <= 0 then
      setState(self, "attack")
      self.model:trigger("attack")
      resetSword(self)
    end
    return
  end
  self.repath = self.repath - dt
  if self.repath <= 0 then
    self.repath = REPATH
    self:moveTo(player.position)
  end
end

local function attack(self, dt, player)
  self:stopMoving()
  swordHits(self)
  if player and not player.dead and self.stateTime < 0.3 then
    turnToward(self, flat(player.position - self.position), dt) -- a little aim while the sword goes up
  end
  -- The swing is over when the upper layer is back to nothing (it has to have started first)
  local swinging = self.model:animationLayerState("upper") ~= "none"
  if swinging then
    self.swung = true
  end
  if (self.swung and not swinging) or self.stateTime > 3 then
    self.swung = false
    self.cooldown = self.attackCooldown
    resetSword(self)
    setState(self, "chase")
    self.repath = 0
  end
end

function onUpdate(self, dt)
  self.clock = self.clock + dt
  self.stateTime = self.stateTime + dt
  self.cooldown = self.cooldown - dt
  local player = findPlayer(self)

  if self.state ~= "down" then
    self.think = self.think - dt
    if self.think <= 0 then
      self.think = THINK
      look(self, player)
    end
    if self.state == "patrol" then
      patrol(self, dt, player)
    elseif self.state == "chase" then
      chase(self, dt, player)
    elseif self.state == "attack" then
      attack(self, dt, player)
    end
  end

  -- What the machine of the model needs, as for the player
  local velocity = self:agentVelocity()
  self.model:setParam("speed", velocity:length())
  self.model:setParam("forward", velocity:dot(self.forward))
  self.model:setParam("side", velocity:dot(self.right))
  self.model:setParam("grounded", self.onGround)
end
