-- An entity script for tests/lua/nav_link.lua and climb.lua: remembers its onNavLink calls
function onStart(self)
  self.calls = ""
end

function onNavLink(self, link, phase)
  self.calls = self.calls .. phase .. ":" .. link.name .. ":" .. tostring(self:navLink() ~= nil) .. " "
end
