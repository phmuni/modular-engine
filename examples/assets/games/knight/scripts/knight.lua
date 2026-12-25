-- A third-person knight (assets/models/knight, animators/knight.json): runs camera-relative with WASD (Shift walks),
-- Space jumps, the left mouse button attacks (press again during the swing for the second one), the right one blocks
-- (hold), Q dodges, H plays the hit reaction, K goes limp and gets up again. The mouse turns the camera; the middle
-- button (or Tab) locks the camera on an enemy (a mouse flick switches), and again lets go.
--
-- The entity with the CharacterController is the capsule; the model hangs under it as a child, lowered to the capsule's
-- feet, because the capsule's Transform is its middle. The animation state machine is on that child, so this script
-- gives it what a CharacterController on the same entity would: `speed` and `grounded`.
--
-- The dodge is the clip's own movement: the `dodge` state of animators/knight.json has root motion, so Dodge_Forward
-- moves the capsule (the script only turns the knight to the way it wants to go, then lets the animation carry it).
--
-- The knight can be hurt: the enemies (scripts/enemy_knight.lua) call its `takeDamage` field when their swing's `damage`
-- window touches it. Raising the shield (the right mouse button) with the enemy in front takes no damage, and the dodge's
-- `invulnerable` window (animators/knight.json) takes none from anywhere. A knight with no health goes limp (a ragdoll,
-- pushed away from whoever struck it), and gets up at the start after a few seconds, the pose blending back.
--
-- The feet stand on the steps and the ramp by themselves: animators/knight.json has "footIK" (docs/characters.md of the engine, "Foot IK"). The bar at the bottom of the screen is ui/knight/hud.rml.
--
-- The sword only hurts while the swing's `damage` window is open (animation events in animators/knight.json): then
-- whatever "enemy" the blade passes through, once per swing, is hit through its own `takeHit`, as the training dummy
-- (scripts/knight_dummy.lua) has it. The model has no script, so this one asks the model whether the window is open.
-- The blade is a Hitbox on the "Knight Sword" entity, a child of the model that follows the model's `handslot.r` bone
-- (the hand): `sword:sweep(true)` sweeps the capsule from where the blade was last frame to where it is now, so a fast
-- swing cannot skip over anyone, and reports each target once per swing. The sword you see is still the one in the
-- model's file; the hitbox only lies along it (select the sword entity in the editor, Debug views > Show hitboxes).

properties = {
  walkSpeed = 0.68,   -- units per second: the pace Walking_A covers at the model's scale, so the feet do not slide
  runSpeed = 2.84,    -- same for Running_A
  backSpeed = 1.6,    -- the fastest it goes backward, facing the enemy it is locked on: Walking_Backwards at 2.5 times
  acceleration = 8,   -- units per second, per second
  turnSpeed = 540,    -- degrees per second
  jumpSpeed = 5.5,    -- upward
  blockSlowdown = 0.5, -- movement while blocking, as a share
  maxHealth = 100,
  blockAngle = 70,    -- degrees either side of where it faces that the shield covers
  blockedShare = 0,   -- the share of a blocked hit's damage that gets through
  respawnTime = 4,    -- seconds it lies there after dying
  deathPush = 90,     -- the blow that sends it down, kg * units/s: away from the one that struck it
  getUpBlend = 0.6,   -- seconds the ragdoll's pose takes to blend back into the animation
  healthBar = true,   -- the bar at the bottom of the screen (a level with no enemies does not need it)
}

local START = vec3(0, 0.95, 0)

local function updateHud(self)
  if not self.healthBar then
    return
  end
  ui.text("health-text", math.ceil(self.health))
  ui.style("health-fill", "width", string.format("%d%%", math.floor(100 * self.health / self.maxHealth + 0.5)))
  ui.show("dead", self.health <= 0)
end

-- Goes limp (a ragdoll: the engine lets the capsule go and the bones fall by physics) with a push away from `attacker`
local function goLimp(self, attacker)
  local push = vec3(0, 0.35, 0)
  if attacker then
    local away = self.position - attacker.position
    away.y = 0
    if away:length() > 0.001 then
      push = away:normalized() + push
    end
  end
  self.model:ragdoll(true, { impulse = push:normalized() * self.deathPush })
end

local function die(self, attacker)
  self.dead = true
  self.heading = vec3(0)
  self.pace = 0
  goLimp(self, attacker)
  self:run(function()
    wait(self.respawnTime)
    -- Up again: the pose blends back, and the capsule goes to the start (the blend goes with it)
    self.model:ragdoll(false, { blendBack = self.getUpBlend })
    self.position = START
    self.rotation = vec3(0)
    self.health = self.maxHealth
    self.dead = false
    updateHud(self)
  end)
end

-- Called by the script that hit it (`knight:takeDamage(20, attacker)`). Says what became of the blow: "hit", "blocked",
-- "dodged" or "dead" (already down).
local function takeDamage(self, amount, attacker)
  if self.dead then
    return "dead"
  end
  local model = self.model
  if model:inAnimationWindow("invulnerable") then
    return "dodged"
  end
  local shield = model:animationLayerState("upper")
  if (shield == "block" or shield == "blocking") and attacker then
    local toward = attacker.position - self.position
    toward.y = 0
    if toward:length() > 0.001 and self.forward:dot(toward:normalized()) >= math.cos(math.rad(self.blockAngle)) then
      amount = amount * self.blockedShare
      if amount <= 0 then
        return "blocked"
      end
    end
  end
  self.health = math.max(0, self.health - amount)
  model:trigger("hit")
  if self.health <= 0 then
    die(self, attacker)
  end
  updateHud(self)
  return "hit"
end

local function syncHud(self)
  local want = self.healthBar and #engine.findTagged("enemy") > 0
  if want and not self.hudLoaded then
    ui.load("games/knight/ui/hud.rml")
    self.hudLoaded = true
    updateHud(self)
  elseif not want and self.hudLoaded then
    ui.unload("games/knight/ui/hud.rml")
    self.hudLoaded = false
  end
end

local function ensureLockMarker(self)
  if not self.lockMarker or not self.lockMarker.valid then
    self.lockMarker = engine.create("Lock Marker", { model = "sphere", scale = vec3(0.12), color = vec3(1, 0.85, 0.4),
                                                    emission = vec3(1, 0.8, 0.3), glow = 3 })
    self.lockMarker:setVisible(false)
  end
end

function onStart(self)
  self.model = self:children()[1]
  for _, part in ipairs(self.model:children()) do
    if part:hasHitbox() then
      self.sword = part -- the blade's capsule (scenes/character.json: "Knight Sword", on the bone handslot.r)
    end
  end
  self.health = self.maxHealth
  self.takeDamage = takeDamage -- the way another script reaches it: knight:takeDamage(amount, attacker)
  self.hudLoaded = false
  syncHud(self)
  self.pace = 0        -- how fast it is walking now
  self.heading = vec3(0)
  self.dead = false
  -- The scene browser flies the camera with the same keys: off, so the camera is the knight's
  engine.setToggle("freeCamera", false)
  -- The camera trails it and turns around it with the mouse; movement is relative to where it looks
  camera.follow(self, { offset = vec3(0, 1.8, 4.5), smoothing = 0.1, followRotation = false, orbit = true })
  -- Over the lock-on target: a small glowing ball, hidden while nothing is locked
  ensureLockMarker(self)
end

-- The camera's lock-on target changed (camera.lockOn, a switch, or the lock letting go by itself)
function onLockChanged(self, target)
  ensureLockMarker(self)
  self.lockMarker:setVisible(target ~= nil)
end

local function key(name)
  return input.key(name) and 1 or 0
end

-- The way the camera looks, flat on the ground, and to its right
local function cameraAxes()
  local look = camera.forward()
  local forward = vec3(look.x, 0, look.z)
  if forward:length() < 0.001 then
    forward = vec3(0, 0, -1)
  end
  forward = forward:normalized()
  return forward, vec3(-forward.z, 0, forward.x)
end

-- The way from the knight to another entity, flat on the ground
local function flatToward(self, other)
  local way = other.position - self.position
  way.y = 0
  return way:length() > 0.001 and way:normalized() or self.forward
end

local function turnToward(self, direction, dt)
  local wanted = math.deg(math.atan(-direction.x, -direction.z)) -- a heading of 0 looks down -Z
  local rotation = self.rotation
  local difference = (wanted - rotation.y + 540) % 360 - 180
  local step = self.turnSpeed * dt
  rotation.y = rotation.y + math.max(-step, math.min(step, difference))
  self.rotation = rotation
end

-- Turns at once to look along `direction`, for what moves the knight along the way it faces (the dodge)
local function faceAt(self, direction)
  local rotation = self.rotation
  rotation.y = math.deg(math.atan(-direction.x, -direction.z))
  self.rotation = rotation
end

-- While the damage window is open, hits what the blade passes through: the "enemy" entities with a `takeHit`. The sweep
-- reports each one once per swing (a window that closes lets the next swing, or the next window of a combo, hit again),
-- and never the knight itself.
local function swordHits(self)
  if not self.sword then
    return
  end
  for _, hit in ipairs(self.sword:sweep(self.model:inAnimationWindow("damage"))) do
    local target = hit.entity
    if target:hasTag("enemy") and target.takeHit then
      target:takeHit(self, hit.bone) -- the bone struck: the enemies have a Hurtboxes component in the scene
    end
  end
end

function onUpdate(self, dt)
  syncHud(self)
  ensureLockMarker(self)
  local model = self.model
  swordHits(self)
  local grounded = self.onGround
  local state = model.animationState

  if input.keyPressed("K") then
    self.dead = not self.dead
    if self.dead then
      goLimp(self, nil)
    else
      model:ragdoll(false, { blendBack = self.getUpBlend })
    end
  end
  if input.keyPressed("H") then
    model:trigger("hit")
  end

  local alive = not self.dead
  -- Lock-on: the middle button (or Tab) locks on the enemy nearest the middle of the screen, and lets go again; while
  -- locked, flicking the mouse sideways switches targets (the camera does that)
  if alive and (input.click(2) or input.keyPressed("Tab")) then
    if camera.isLocked() then
      camera.unlock()
    else
      camera.lockOn()
    end
  end
  local locked = camera.lockTarget()
  if locked then
    self.lockMarker.position = locked.position + vec3(0, 1.25, 0)
  end
  local forward, right = cameraAxes()
  local direction = forward * (key("W") - key("S")) + right * (key("D") - key("A"))
  if direction:length() > 0 then
    direction = direction:normalized()
  end

  -- Actions that only start on the ground
  local free = alive and grounded and state ~= "dodge"
  local blocking = free and input.mouseDown(3)
  model:setParam("block", blocking)
  if free and not blocking and input.click(1) then -- a trigger raised behind the shield would wait and swing later
    model:trigger("attack")
  end
  if free and input.keyPressed("Q") then
    model:trigger("dodge")
    faceAt(self, direction:length() > 0 and direction or self.forward)
    self.pace = 0 -- the run stops where the dodge starts
    self.heading = vec3(0)
  end
  if free and input.keyPressed("Space") then
    self:jump(self.jumpSpeed)
  end

  -- How fast it wants to go, and the pace it has got to
  local wanted = 0
  if alive and direction:length() > 0 then
    wanted = input.key("Left Shift") and self.walkSpeed or self.runSpeed
    if model:param("block") > 0 then
      wanted = wanted * self.blockSlowdown
    end
    if locked and direction:dot(self.forward) < -0.5 then
      wanted = math.min(wanted, self.backSpeed)
    end
  end
  local change = self.acceleration * dt
  self.pace = self.pace + math.max(-change, math.min(change, wanted - self.pace))

  if state == "dodge" then
    -- Dodge_Forward's root motion moves the capsule and owns its move while the state lasts
    self.pace = 0
    self.heading = vec3(0)
  elseif alive and direction:length() > 0 then
    self.heading = direction
    self:move(direction * self.pace)
    turnToward(self, locked and flatToward(self, locked) or direction, dt) -- locked: it keeps facing the target
  else
    -- Letting go: it slows down along the way it was going
    self:move(self.heading * self.pace)
  end

  -- Its pace ahead and to the side of where it faces: locked on an enemy, it goes any way without turning
  local pace = self.heading * self.pace
  model:setParam("speed", self.pace)
  model:setParam("forward", pace:dot(self.forward))
  model:setParam("side", pace:dot(self.right))
  model:setParam("grounded", grounded)

  -- Fell off the level: back to the start
  if self.position.y < -10 then
    self.position = START
  end
end
