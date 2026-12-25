-- The entity of tests/lua/behavior.lua: what its tree calls writes in game.log
behavior = {}

local function say(text) table.insert(game.log, text) end

function onStart(self) self:setMemory("weapon", "axe") end

function behavior.isHurt(self, with) return with == "badly" and self.hurt end

function behavior.strike(self, with)
  say("strike " .. with)
  wait(0.5)
  say("hit")
end

function behavior.stalk(self)
  say("stalk")
  while true do wait() end
end

function behavior.rest(self)
  say("rest")
  while true do wait(10) end
end

function behavior.flee(self)
  if self.trapped then
    say("trapped")
    return false
  end
  say("flee")
  if self.explodes then self:destroy() end
  if self.stumbles then error("it stumbled") end
end

function onActionStopped(self, name) say("stop " .. name) end
