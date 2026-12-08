-- An explosion (prefabs/explosion.json): game.explode colors its particle emitter and bursts it all at once, and this
-- entity goes once they have faded. The emitter is inactive, so it would not start another burst; `life` is a little
-- over the particles' own, scaled with the explosion's size (`power`, set by game.explode).

properties = {
  life = 0.7, -- seconds before it goes
}

function onStart(self)
  self:run(function()
    wait(self.life * (self.power or 1))
    self:destroy()
  end)
end
