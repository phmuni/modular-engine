-- The player's Lua side. C++ moves it (src/main.cpp): the same entity has a component of the game's own ("Player": its
-- speed and its glow, in the Properties panel) and this script. game.lua spawns it from prefabs/player.json.

function onStart(self)
  flare(0.8) -- a C++ function: src/main.cpp hands it to the scripts. The player lights up as a round starts
end
