-- Runs back and forth in the nav_links scene: over the gap, up the ladder, and down the drop on the way back. The three
-- NavLinks of the scene join what the ground does not; the engine carries it across and tells the script.

local GOALS = { vec3(6.5, 3, 0), vec3(-8, 0, 0) }

function onStart(self)
  nav.build({ min = vec3(-12, -2, -6), max = vec3(12, 8, 6) })
  self.goal = 1
  self:moveTo(GOALS[1])
end

function onUpdate(self, dt)
  if self:agentState() == "arrived" then
    self.goal = self.goal % #GOALS + 1
    self:moveTo(GOALS[self.goal])
  end
end

-- Where a game plays the jump's or the climb's animation
function onNavLink(self, link, phase)
  print(phase .. " " .. (link and link.name or "?"))
end
