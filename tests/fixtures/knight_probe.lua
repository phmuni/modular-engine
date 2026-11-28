-- Watches the knight of scenes/character.json for the C++ tests: wraps its `takeDamage` to count what became of each
-- blow, and shows the counts in this entity's Transform (C++ cannot read a script's fields):
--   position = (health, blows that hurt, blows blocked)    scale = (blows dodged, 1, 1)
local counts = { hurt = 0, blocked = 0, dodged = 0 }

function onUpdate(self)
  local knight = engine.find("Knight")
  if knight and knight.takeDamage and not self.wrapped then
    self.wrapped = true
    local original = knight.takeDamage
    knight.takeDamage = function(target, amount, attacker)
      local result = original(target, amount, attacker)
      if result == "hit" then counts.hurt = counts.hurt + 1 end
      if result == "blocked" then counts.blocked = counts.blocked + 1 end
      if result == "dodged" then counts.dodged = counts.dodged + 1 end
      return result
    end
  end
  if knight then
    self.position = vec3(knight.health or -1, counts.hurt, counts.blocked)
    self.scale = vec3(counts.dodged, 1, 1)
  end
end
