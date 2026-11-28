-- An explosion (prefabs/explosion*.json): the emitter makes a burst of particles, and the entity goes once they have
-- faded. Its emitter would start another burst when the first dies, so `life` is a little under the particles' own.

properties = {
  life = 0.7, -- seconds before it goes
}

function onStart(self)
  self:run(function()
    wait(self.life)
    self:destroy()
  end)
end
