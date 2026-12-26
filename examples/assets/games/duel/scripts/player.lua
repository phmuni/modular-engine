-- The player of the duel. This script reads the controls (input.json) and asks; what may happen is the modules' to say:
-- combat/duelist.lua (the body), fighter.lua (what a blow does), stamina.lua, poise.lua, moves.lua (the numbers).
--
-- WASD walks, Shift runs, the left button attacks (again for the second swing), Shift with it is the heavy attack, the
-- right button holds the shield, Space dodges, the middle button or Tab locks on, E lights a bonfire, rests at it, walks
-- through a boss's fog and gets on a ladder: W and S go up and down it, faster with Shift, and Space lets go. A gamepad
-- works too.

local Stamina = require("games/duel/scripts/combat/stamina")
local Poise = require("games/duel/scripts/combat/poise")
local Fighter = require("games/duel/scripts/combat/fighter")
local Duelist = require("games/duel/scripts/combat/duelist")
local InputBuffer = require("games/duel/scripts/combat/input_buffer")
local Turns = require("games/duel/scripts/combat/turns")
local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")
local Checkpoint = require("games/duel/scripts/world/checkpoint")

properties = {
  health = 100,
  stamina = 100,
  staminaRegen = 45,    -- per second
  staminaDelay = 0.5,   -- seconds after spending before it comes back
  guardRegen = 0.3,     -- the share of it with the shield up
  sprintCost = 14,      -- per second
  poise = 30,
  walkSpeed = 2.4,
  guardSpeed = 1.3,
  sprintSpeed = 4.0,
  climbSpeed = 1.3,
  climbSprint = 2.2,
  acceleration = 14,    -- units per second, per second
  turnSpeed = 600,      -- degrees per second
  aimSpeed = 300,       -- the same at the start of a swing
  bufferTime = 0.3,     -- seconds a command waits for the move before it to let go
  respawnTime = 4,
  attackers = 1,        -- how many guards may attack it at once (the others circle)
}

local HUD = "games/duel/ui/hud.rml"
local REACH = 1.9        -- of what it can use, unless that says another
local FADE = 0.4         -- seconds the screen takes to go dark at a rest, and to come back
local MESSAGE_TIME = 2.5

local function percent(fraction)
  return string.format("%.1f%%", 100 * math.max(0, math.min(1, fraction)))
end

-- The camera behind it; from a boss it stays farther back, and the lock reaches across its hall
local function follow(self, far)
  self.farView = far
  camera.follow(self, { offset = far and vec3(0.9, 3.2, 6.8) or vec3(0.7, 2.3, 4.4), smoothing = 0.1, followRotation = false,
                        avoidWalls = true, orbit = true, lockRange = far and 30 or 15, lockBreakRange = far and 40 or 20 })
end

local function updateHud(self)
  local fighter = self.body.fighter
  self.hud.health = percent(fighter:healthFraction())
  self.hud.stamina = percent(fighter.stamina:fraction())
  self.hud.tired = not fighter.stamina:canAct()
  self.hud.dead = fighter:dead()
  -- The boss it is fighting, or the foe it is locked on, or else the last one its sword found
  local boss = self.bossFight
  boss = boss and boss.valid and boss.fighting and boss
  self.hud.boss = boss and true or false
  if self.hud.boss ~= self.farView then
    follow(self, self.hud.boss)
    if boss then
      camera.lockOn(boss)
    end
  end
  local foe = boss or camera.lockTarget() or self.body.lastFoe
  if foe and foe.valid and foe.duelist and not foe.duelist.fighter:dead() then
    self.hud.foe = true
    self.hud.foeName = foe.duelist.title or foe.name
    self.hud.foeHealth = percent(foe.duelist.fighter:healthFraction())
  else
    self.hud.foe = false
  end
end

-- A small light over the foe it is locked on: in a group, the one the bar is of
local function updateMarker(self)
  if not self.marker or not self.marker.valid then
    self.marker = engine.create("Lock Marker", { model = "sphere", scale = vec3(0.1), color = vec3(1, 0.85, 0.4),
                                                emission = vec3(1, 0.8, 0.3), glow = 3 })
  end
  local foe = camera.lockTarget()
  self.marker:setVisible(foe ~= nil)
  if foe then
    local model = foe:children()[1]
    self.marker.position = foe.position + vec3(0, 1.55 * (model and model.scale.y or 0.8), 0) -- over a boss's head too
  end
end

local function comeBack(self)
  self.body:revive()
  Checkpoint.restWorld()
  local place, rotation = Checkpoint.get()
  self:teleport(place or self.start, { rotation = rotation or self.startRotation })
  self.pace = vec3(0)
  self.buffer:clear()
end

-- What is within reach that can be used (a bonfire, a fog gate, a ladder), and what the screen says of it; or nil
local function usableNear(self)
  for _, thing in ipairs(engine.findTagged("usable")) do
    if self:distanceTo(thing) < (thing.reach or REACH) then
      local prompt = thing:prompt(self)
      if prompt then
        return thing, prompt
      end
    end
  end
end

local function announce(self, message)
  self.hud.message = message
  self.messageLeft = MESSAGE_TIME
end

-- Walks to a place whatever is in between, and nothing hurts it on the way; then `arrived`
local function walkThrough(self, to, arrived)
  self.crossing = { to = to, arrived = arrived }
  self.body.untouchable = true
  self.buffer:clear()
end

local function cross(self, dt)
  local way, distance = Ground.way(self.position, self.crossing.to, self.forward)
  local step = self.walkSpeed * dt
  Ground.turn(self, way, self.turnSpeed * dt)
  self.body:raiseGuard(false)
  self.body:update(dt, {})
  self.body:walk(way * self.walkSpeed)
  self:move(vec3(0))
  if distance > step then
    self.position = self.position + way * step
    return
  end
  local arrived = self.crossing.arrived
  self.position, self.crossing, self.pace = self.crossing.to, nil, vec3(0)
  self.body.untouchable = false
  arrived()
end

-- Behind a dark screen, everything is as after a night's sleep
local function rest(self)
  self.resting = true
  self.body.untouchable = true
  camera.unlock()
  self:run(function()
    wait(FADE)
    self.body:revive()
    self.pace = vec3(0)
    self.buffer:clear()
    Checkpoint.restWorld()
    wait(0.3)
    self.resting = false
    self.body.untouchable = false
  end)
end

local function useThings(self)
  local near, prompt
  if self.onGround and not self.body.performer:busy() then
    near, prompt = usableNear(self)
  end
  self.hud.prompt = prompt or ""
  if near and input.pressed("use") then
    local outcome = near:use(self)
    if outcome == "rest" then
      rest(self)
    elseif outcome == "lit" then
      announce(self, "BONFIRE LIT")
    end
  end
end

local function climb(self, dt)
  self.pace = vec3(0)
  self.buffer:clear()
  self.hud.prompt = "SPACE   Let go"
  if input.pressed("dodge") then
    self:finishNavLink()
  end
  self:setClimbSpeed(input.axis("moveY") * (input.down("sprint") and self.climbSprint or self.climbSpeed))
  self.body:raiseGuard(false)
  self.body:update(dt, {})
  self.body:walk(vec3(0))
  self:move(vec3(0))
end

-- What goes on whatever the player does: the dark screen and the message
local function updateScreen(self, dt)
  self.dark = math.max(0, math.min(1, self.dark + (self.resting and dt or -dt) / FADE))
  self.hud.dark = string.format("%.2f", self.dark)
  if self.messageLeft > 0 then
    self.messageLeft = self.messageLeft - dt
    if self.messageLeft <= 0 then
      self.hud.message = ""
    end
  end
end

-- A scene is entered where the player last rested in it, if it did
local function enterScene(self)
  local scene = engine.activeScene()
  if scene == "" or scene == self.scene or engine.isLoadingScene() then
    return
  end
  self.scene = scene
  local place, rotation = Checkpoint.get()
  if place then
    self:teleport(place, { rotation = rotation })
  end
end

function onStart(self)
  Checkpoint.open()
  self.resting, self.dark, self.messageLeft, self.scene = false, 0, 0, nil
  self.start, self.startRotation = self.position, self.rotation
  self.pace = vec3(0)
  self.buffer = InputBuffer.new(self.bufferTime)
  self.body = Duelist.new(self, {
    foes = "enemy",
    fighter = Fighter.new({
      health = self.health,
      stamina = Stamina.new({ max = self.stamina, regen = self.staminaRegen, delay = self.staminaDelay }),
      poise = Poise.new({ max = self.poise }),
      guard = { angle = 70, share = 0 },
    }),
    onReceive = function(outcome)
      if outcome == "killed" then
        self.dead = true
        camera.unlock()
        self:run(function()
          wait(self.respawnTime)
          comeBack(self)
          self.dead = false
        end)
      end
    end,
  })
  self.body.turns = Turns.new({ slots = self.attackers })
  self.dead = false
  self.announce, self.walkThrough = announce, walkThrough

  input.bindings("games/duel/input.json")
  Feedback.reset()
  self.hud = ui.model("duel", { health = "100%", stamina = "100%", tired = false, dead = false, foe = false, foeName = "", boss = false,
                                foeHealth = "100%",
                                prompt = "", message = "", dark = "0" })
  ui.load(HUD)
  engine.setToggle("freeCamera", false)
  follow(self, false)
end

-- The way the controls point, seen from the camera: a direction on the ground no longer than 1
local function wantedDirection()
  local forward = camera.forward()
  forward = vec3(forward.x, 0, forward.z)
  forward = forward:length() > 0.001 and forward:normalized() or vec3(0, 0, -1)
  local right = vec3(-forward.z, 0, forward.x)
  local direction = forward * input.axis("moveY") + right * input.axis("moveX")
  return direction:length() > 1 and direction:normalized() or direction
end

local function readActions(self)
  if input.pressed("attack") then
    self.buffer:press(input.down("sprint") and "heavy" or "light")
  elseif input.pressed("heavy") then
    self.buffer:press("heavy")
  end
  if input.pressed("dodge") then
    self.buffer:press("dodge")
  end
  if input.pressed("lock") then
    if camera.isLocked() then
      camera.unlock()
    else
      camera.lockOn()
    end
  end
end

-- What the buffer holds, once the body lets it
local function act(self, direction)
  local action = self.buffer:peek()
  if not action or not self.onGround or not self.body.performer:free() then
    return
  end
  if action == "light" then
    if self.body:strikeCritical() then -- behind someone, or before a broken guard
      self.buffer:clear()
      return
    end
    action = self.body.performer:doing("light1") and "light2" or "light1"
  end
  if self.body:perform(action) then
    self.buffer:clear()
    if action == "dodge" then
      Ground.turn(self, direction:length() > 0.1 and direction or self.forward) -- its root motion goes where it faces
    end
  end
end

function onUpdate(self, dt)
  Feedback.update(dt)
  enterScene(self)
  updateScreen(self, dt)
  local body = self.body
  local stamina = body.fighter.stamina
  if body.fighter:dead() or self.resting then
    self.hud.prompt = ""
    body:raiseGuard(false)
    body:walk(vec3(0))
    body:update(dt, {})
    self:move(vec3(0))
    updateHud(self)
    updateMarker(self)
    return
  end

  if self.crossing then
    self.hud.prompt = ""
    cross(self, dt)
    updateHud(self)
    updateMarker(self)
    return
  end

  if self:climbing() then
    climb(self, dt)
    updateHud(self)
    updateMarker(self)
    return
  end

  self.buffer:update(dt)
  readActions(self)
  local direction = wantedDirection()
  local foe = camera.lockTarget()
  local toFoe = foe and Ground.way(self.position, foe.position)
  act(self, direction)
  useThings(self)

  local busy = body.performer:busy()
  local guard = not busy and self.onGround and input.down("block")
  body:raiseGuard(guard)
  local moving = direction:length() > 0.1
  local sprint = not busy and not guard and moving and input.down("sprint") and stamina:drain(self.sprintCost * dt)

  local carried = body:update(dt, {
    aim = toFoe or (moving and direction) or nil,
    turnSpeed = self.aimSpeed,
    staminaRate = guard and self.guardRegen or 1,
  })
  if carried then
    self.pace = carried
  else
    local wanted = direction * (sprint and self.sprintSpeed or guard and self.guardSpeed or self.walkSpeed)
    local change = wanted - self.pace
    local step = self.acceleration * dt
    self.pace = change:length() > step and self.pace + change:normalized() * step or wanted
    if toFoe and not sprint then
      Ground.turn(self, toFoe, self.turnSpeed * dt)
    elseif moving then
      Ground.turn(self, direction, self.turnSpeed * dt)
    end
  end
  self:move(self.pace)
  body:walk(self.pace)

  if self.position.y < -30 then -- fell off the world
    comeBack(self)
  end
  updateHud(self)
  updateMarker(self)
end
