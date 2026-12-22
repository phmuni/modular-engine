-- Plays the moves of combat/moves.lua on a model's animation state machine, one at a time, and knows when each is over.
-- A move commits: until it ends, or its `cancel` window opens, nothing but a blow (`force`) replaces it.
--
-- The machine (animators/duelist.json) enters a move's state when its `action` parameter is that move's id. A number and
-- not triggers: when two are asked for in the same frame the last one wins, and none is left behind to go off later.
-- The windows are animation events of the states: `aim` (it may still turn), `lunge` (it steps forward), `damage` (the
-- blade hurts), `cancel` (another move may follow), `invulnerable`.

local Performer = {}
Performer.__index = Performer

local START_TIMEOUT = 0.5 -- seconds for the machine to enter the state (it does the next frame, unless it cannot)

function Performer.new(model, moves)
  return setmetatable({ model = model, moves = moves, entered = false, time = 0 }, Performer)
end

function Performer:busy()
  return self.move ~= nil
end

function Performer:doing(name)
  return self.name == name
end

-- Whether a window of the current move is open; never one of the move before, still on screen for a frame
function Performer:inWindow(window)
  return self.entered and self.model:inAnimationWindow(window)
end

function Performer:free()
  return self.move == nil or (self.move.cancels and self:inWindow("cancel"))
end

function Performer:start(name, force)
  -- The machine does not restart the state it is in, so a move cannot follow itself
  if not force and (not self:free() or self.name == name) then
    return false
  end
  self.name = name
  self.move = assert(self.moves[name], "no such move: " .. name)
  self.entered = false
  self.time = 0
  self.model:setParam("action", self.move.id)
  return true
end

function Performer:stop()
  self.name, self.move, self.entered = nil, nil, false
  self.model:setParam("action", 0)
end

-- True in the frame the move ends
function Performer:update(dt)
  if not self.move then
    return false
  end
  self.time = self.time + dt
  if self.model.animationState == self.move.state then
    self.entered = true
    self.model:setParam("action", 0)
  elseif self.entered or self.time > START_TIMEOUT then
    self:stop()
    return true
  end
  return false
end

return Performer
