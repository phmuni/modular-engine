-- The player of the duel. This script reads the controls (input.json) and asks; what may happen is the modules' to say:
-- combat/duelist.lua (the body), fighter.lua (what a blow does), stamina.lua, poise.lua, moves.lua (the numbers).
--
-- WASD walks, Shift runs, the left button attacks (again for the second swing), Shift with it is the heavy attack, the
-- right button holds the shield, Space dodges, the middle button or Tab locks on. A gamepad works too.

local Stamina = require("games/duel/scripts/combat/stamina")
local Poise = require("games/duel/scripts/combat/poise")
local Fighter = require("games/duel/scripts/combat/fighter")
local Duelist = require("games/duel/scripts/combat/duelist")
local InputBuffer = require("games/duel/scripts/combat/input_buffer")
local Turns = require("games/duel/scripts/combat/turns")
local Feedback = require("games/duel/scripts/combat/feedback")
local Ground = require("games/duel/scripts/combat/ground")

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
  acceleration = 14,    -- units per second, per second
  turnSpeed = 600,      -- degrees per second
  aimSpeed = 300,       -- the same at the start of a swing
  bufferTime = 0.3,     -- seconds a command waits for the move before it to let go
  respawnTime = 4,
  attackers = 1,        -- how many guards may attack it at once (the others circle)
}

local HUD = "games/duel/ui/hud.rml"

local function percent(fraction)
  return string.format("%.1f%%", 100 * math.max(0, math.min(1, fraction)))
end

local function updateHud(self)
  local fighter = self.body.fighter
  self.hud.health = percent(fighter:healthFraction())
  self.hud.stamina = percent(fighter.stamina:fraction())
  self.hud.tired = not fighter.stamina:canAct()
  self.hud.dead = fighter:dead()
  -- The foe it is locked on, or else the last one its sword found
  local foe = camera.lockTarget() or self.body.lastFoe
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
  self:teleport(self.start, { rotation = self.startRotation })
  self.pace = vec3(0)
  self.buffer:clear()
  for _, enemy in ipairs(engine.findTagged("enemy")) do
    if enemy.duelist and enemy.duelist.onPlayerReturned then
      enemy.duelist.onPlayerReturned()
    end
  end
end

function onStart(self)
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
        self.dead = true -- the field the knight example's enemies read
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
  -- The knight example's enemies strike through this field
  self.takeDamage = function(entity, amount, attacker)
    return entity.body:receive({ damage = amount, poise = amount * 0.8, stamina = amount * 1.2 }, attacker)
  end

  input.bindings("games/duel/input.json")
  Feedback.reset()
  self.hud = ui.model("duel", { health = "100%", stamina = "100%", tired = false, dead = false, foe = false, foeName = "",
                                foeHealth = "100%" })
  ui.load(HUD)
  engine.setToggle("freeCamera", false)
  camera.follow(self, { offset = vec3(0.7, 2.3, 4.4), smoothing = 0.1, followRotation = false, orbit = true })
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
  local body = self.body
  local stamina = body.fighter.stamina
  if body.fighter:dead() then
    body:update(dt, {})
    self:move(vec3(0))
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
  body:walk(self.pace, toFoe ~= nil and not sprint)

  if self.position.y < -30 then -- fell off the world
    comeBack(self)
  end
  updateHud(self)
  updateMarker(self)
end
