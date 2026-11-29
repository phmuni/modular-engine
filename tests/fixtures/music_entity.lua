-- An entity script that pushes a track on the music stack (tests/cpp/musicStackTests.cpp): it is the entity's, so it is
-- popped when the entity goes.
function onStart(self)
  game.pushed = sound.pushMusic("sounds/music.wav", { priority = 3, fade = 0.2 })
end
