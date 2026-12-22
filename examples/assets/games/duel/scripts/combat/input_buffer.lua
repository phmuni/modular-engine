-- Remembers the last action asked for, for a moment: a dodge pressed near the end of a swing happens when the swing lets
-- go, instead of being lost. Only the latest counts, so a panicked series of keys ends in the last one.

local InputBuffer = {}
InputBuffer.__index = InputBuffer

function InputBuffer.new(window)
  return setmetatable({ window = window or 0.3, left = 0 }, InputBuffer)
end

function InputBuffer:press(action)
  self.action = action
  self.left = self.window
end

-- What is waiting, or nil; it stays until `clear`
function InputBuffer:peek()
  return self.action
end

function InputBuffer:clear()
  self.action = nil
  self.left = 0
end

function InputBuffer:update(dt)
  self.left = self.left - dt
  if self.left <= 0 then
    self:clear()
  end
end

return InputBuffer
