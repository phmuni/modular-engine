-- An enemy knight, a base to copy: patrols between waypoints, notices the knight, chases it over the navigation map
-- and hits it with its sword. What it does and when is its behavior tree, ai/enemy.behavior.json (the Behavior component;
-- double-click the file in the editor to see it, and which node is active while the game plays):
--
--   * it hunts the player while it sees them, and for a while after (`loseTime`), or after being hit: walks to them
--     (`chaseSpeed`), and in reach (`attackRange`) turns to them and swings, waiting `attackCooldown` between two swings
--   * else it walks its round: the entities named in `patrol`, "Patrol 1A, Patrol 1B", standing a while at each
--
-- Those are values of the tree, and each enemy of a scene has its own `patrol` (Properties, Behavior Tree). The walking is
-- the engine's (the NavAgent component), and so are the eyes (the tree's Sees node). What only this game knows is here:
--
--   * `behavior.swing` is the blow, which the tree calls and waits for: a swing's `damage` window (animation events in
--     animators/knight.json) hurts what the blade passes through once, through the target's own `takeDamage` field (see
--     knight.lua), which says "hit", "blocked" or "dodged"
--   * `behavior.watch` turns the head: `lookAt` points its chest and head at the player (docs/characters.md of the engine,
--     "Look-at")
--   * `takeHit` is a field that the player's sword calls: it makes it flinch, notice the player, and, after `hitsToDie` of
--     them, go limp (a ragdoll, pushed away from the blow) with its tree off, and, `getUpAfter` seconds later, get up with
--     the pose blending back
--
-- Like the player and the dummy, the entity with the CharacterController is the capsule and the model, which has the
-- animation state machine, hangs under it as its first child. Tag it "enemy" so the player's sword finds it.

properties = {
  attackDamage = 20,
  aimSpeed = 360,       -- degrees per second it still turns to the player while the sword goes up
  hitsToDie = 3,        -- hits from the player's sword before it falls
  getUpAfter = 8,       -- seconds it lies there
  deathPush = 90,       -- the blow that sends it down, kg * units/s: away from the player's sword
  getUpBlend = 0.6,     -- seconds the ragdoll's pose takes to blend back into the animation
  lookAngle = 60,       -- degrees the head and chest turn toward the player at most
  tint = vec3(1, 1, 1), -- multiplies the colors of the cape and the tunic: tell the enemies apart
}

local AIM = 0.3 -- seconds of a swing in which it still turns

local function flat(v)
  return vec3(v.x, 0, v.z)
end

-- The player this enemy hunts: the first entity tagged "player"
local function findPlayer(self)
  if not self.player or not self.player.valid then
    self.player = engine.findTagged("player")[1]
  end
  return self.player
end

-- Forgets who the current swing has hit (the blade's sweep starts over)
local function resetSword(self)
  if self.sword then
    self.sword:resetHitbox()
  end
end

-- Turns toward the player, as far as it can in this frame
local function aim(self, player)
  local direction = player.position - self.position
  local wanted = math.deg(math.atan(-direction.x, -direction.z)) -- a heading of 0 looks down -Z
  local rotation = self.rotation
  local difference = (wanted - rotation.y + 540) % 360 - 180
  local step = self.aimSpeed * time.delta()
  rotation.y = rotation.y + math.max(-step, math.min(step, difference))
  self.rotation = rotation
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

-- What the tree asks for, by name
behavior = {}

function behavior.playerLives(self)
  local player = findPlayer(self)
  return player and not player.dead
end

-- Hit less than so many seconds ago: it knows where that came from, even from behind
function behavior.wasHit(self, seconds)
  return self.hitAt and time.elapsed() - self.hitAt < tonumber(seconds)
end

function behavior.watch(self)
  self.model:lookAt(findPlayer(self), { maxAngle = self.lookAngle, weight = 0.9 }) -- the head follows him as he moves
  while true do
    wait(1)
  end
end

function behavior.swing(self)
  self.model:trigger("attack")
  resetSword(self)
  local began, swung = time.elapsed(), false
  while time.elapsed() - began < 3 do
    wait()
    swordHits(self)
    local player = findPlayer(self)
    if player and time.elapsed() - began < AIM then
      aim(self, player)
    end
    -- The swing is over when the upper layer is back to nothing (it has to have started first)
    local swinging = self.model:animationLayerState("upper") ~= "none"
    if swung and not swinging then
      break
    end
    swung = swung or swinging
  end
  resetSword(self)
end

-- The tree went on to something else in the middle of one
function onActionStopped(self, name)
  if name == "watch" then
    self.model:lookAt(nil)
  end
end

local function die(self, attacker)
  self.down = true
  self:enableBehavior(false) -- it stops where it is, whatever it was doing
  self:removeTag("lockable") -- the player's lock-on lets go of a fallen enemy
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
    self.hitAt = nil
    self.down = false
    self:enableBehavior(true)
  end)
end

-- Called by the script that hit it (the player's sword)
-- `bone` is where the blade struck (see the scene's Hurtboxes component): the head counts twice
local function takeHit(self, attacker, bone)
  if self.down then
    return false
  end
  self.hits = self.hits + (bone == "head" and 2 or 1)
  self.hitAt = time.elapsed()
  self.model:trigger("hit")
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

  local tint = self.tint
  if tint ~= vec3(1, 1, 1) then
    self.model:setColor(tint, "Knight_Cape")
    self.model:setColor(tint, "Knight_Body")
  end
end

-- What the machine of the model needs, as for the player
function onUpdate(self)
  local velocity = self:agentVelocity()
  self.model:setParam("speed", velocity:length())
  self.model:setParam("forward", velocity:dot(self.forward))
  self.model:setParam("side", velocity:dot(self.right))
  self.model:setParam("grounded", self.onGround)
end
