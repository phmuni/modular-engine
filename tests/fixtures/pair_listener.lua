-- An entity script for tests/lua/pair.lua: remembers its onPairEnded calls
function onStart(self)
  self.calls = ""
end

function onPairEnded(self, other, broken)
  self.calls = self.calls .. (other and other.name or "nobody") .. ":" .. tostring(broken) .. " "
end
