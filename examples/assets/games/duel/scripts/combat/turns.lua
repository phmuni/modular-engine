-- Who may attack someone now, so that a group is a fight and not a pile: whoever is fought by several has a `Turns`
-- with a few slots, and each attacker takes one before it comes in and keeps taking it while it swings. The others
-- wait around. A slot not taken again for `lapse` seconds is free, so nothing has to be given back: one that dies, is
-- staggered or is streamed out in the middle of its turn holds nobody up. A free slot goes to whoever has been asking
-- the longest, not to the first to ask in the frame.
--
--   local turns = Turns.new({ slots = 1, lapse = 0.5 })
--   if turns:take(self, time.elapsed()) then comeIn() else circle() end

local Turns = {}
Turns.__index = Turns

function Turns.new(options)
  options = options or {}
  return setmetatable({ slots = options.slots or 1, lapse = options.lapse or 0.5,
                        holders = {},              -- who -> when it last took its slot
                        waiting = {} }, Turns)     -- who -> { since, asked }: who was refused and goes on asking
end

-- Takes a slot, or keeps the one it has; false when others have them all, or have waited longer for the free ones
function Turns:take(who, now)
  local held, before = 0, 0
  for holder, taken in pairs(self.holders) do
    if now - taken > self.lapse then
      self.holders[holder] = nil
    elseif holder ~= who then
      held = held + 1
    end
  end
  if not self.holders[who] then
    local mine = self.waiting[who]
    if not mine or now - mine.asked > self.lapse then
      mine = { since = now }
      self.waiting[who] = mine
    end
    mine.asked = now
    for other, wait in pairs(self.waiting) do
      if now - wait.asked > self.lapse then
        self.waiting[other] = nil
      elseif wait.since < mine.since then
        before = before + 1
      end
    end
    if held + before >= self.slots then
      return false
    end
    self.waiting[who] = nil
  end
  self.holders[who] = now
  return true
end

return Turns
