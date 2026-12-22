-- The navigation map of the whole level, made once the first areas are in; the tiles of an area are made again
-- as it streams in
function onStart(self)
  self:run(function()
    while not engine.find("links step 4") or not engine.find("Burg guard 0") do
      wait()
    end
    wait()
    nav.build({ min = vec3(-62, -10, -62), max = vec3(192, 14, 182), agentRadius = 0.35, agentHeight = 1.8 })
  end)
end
