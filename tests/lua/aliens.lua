-- Space Aliens (assets/games/aliens): the scene loads, the game script starts a round from the main menu's Play
-- button, a shot that reaches an alien destroys it and scores its points, a hit costs a life, the third ends the game
-- and Play again starts over. The test is the game script here, so it loads the real one (game.lua) once the scene is
-- in; the test hands its onUpdate and onMenuAction to the engine and calls its onStart.

-- Where the game script is depends on where the test was started from (the repository, or bin/)
local gameScript
for _, path in ipairs({ "assets/games/aliens/scripts/game.lua", "../assets/games/aliens/scripts/game.lua" }) do
  gameScript = gameScript or loadfile(path)
end
assert(gameScript, "games/aliens/scripts/game.lua not found")
gameScript() -- defines `game`, which the entities' scripts use as soon as the scene is in, and the callbacks
local startGame, updateGame, actionOfMenu, sceneOfGame = onStart, onUpdate, onMenuAction, onSceneLoaded
onStart, onUpdate, onMenuAction, onSceneLoaded = nil, nil, nil, nil -- globals: the engine looks in the script's own environment

-- Its callbacks, as the test's own. The engine would call onStart before the scene is there, so the test does, below.
function onUpdate(dt) updateGame(dt) end
function onMenuAction(menu, name) actionOfMenu(menu, name) end
function onSceneLoaded(path) sceneOfGame(path) end

local function frames(count)
  for _ = 1, count do
    wait()
  end
end

test.run(function()
  math.randomseed(1)
  engine.loadScene("games/aliens/scene.json")
  while engine.isLoadingScene() do
    wait()
  end
  wait()
  test.ok(engine.find("Ship") ~= nil and engine.find("Reticle") ~= nil, "the scene has the ship and the reticle")
  test.eq(#engine.find("Reticle"):children(), 4, "the reticle is four marks under one entity")

  startGame()
  frames(2)
  test.eq(ui.pauseMenu():isOpen(), false)
  test.eq(ui.isVisible("[data-event-click*=play]"), true, "the main menu is up")
  test.eq(game.playing, false, "nothing plays under the main menu")
  test.eq(#engine.findTagged("alien"), 0)

  -- Play: the first wave (18 aliens) flies in
  test.ok(ui.click("[data-event-click*=play]"))
  frames(2)
  test.eq(game.playing, true)
  test.eq(game.lives, 3)
  frames(120)
  test.eq(game.alive, 18, "the first wave is 18 aliens")
  test.eq(#engine.findTagged("alien"), 18)
  frames(300)
  local target
  for _, alien in ipairs(engine.findTagged("alien")) do
    test.eq(alien.state, "formation", "they all took their places")
    target = target or alien
  end

  -- A shot that reaches it destroys the alien and adds its points; the others stay
  local points = target.points
  test.ok(points >= 10, "an alien is worth something")
  local shot = game.spawnShot("playerShot", target.position + vec3(0, 0, 8), vec3(0, 0, -70))
  frames(12)
  test.eq(game.score, points, "the score is the alien's points")
  test.eq(game.alive, 17)
  test.eq(target.valid, false, "the alien is gone")
  test.eq(shot.valid, false, "and so is the shot")

  -- A shot that misses scores nothing (it flies on and ends by itself)
  shot = game.spawnShot("playerShot", vec3(30, 4, -20), vec3(0, 0, -70))
  frames(130)
  test.eq(game.score, points)
  test.eq(shot.valid, false, "it is gone after its flight")

  -- Hits: a life each, none while the ship blinks, the third ends the round (the aliens' own shots may hit it too, so
  -- the test counts from where it is)
  local ship = engine.find("Ship")
  ship.hitCooldown = 0
  local lives = game.lives
  game.hitPlayer()
  game.hitPlayer()
  test.eq(game.lives, lives - 1, "the ship is invincible for a moment after a hit")
  while game.lives > 0 do
    ship.hitCooldown = 0
    game.hitPlayer()
  end
  test.eq(game.over, true)
  test.eq(game.won, false)

  -- The game over card comes up, and Play again starts over
  for _ = 1, 200 do
    if ui.isVisible("[data-event-click*=retry]") then break end
    wait()
  end
  test.ok(ui.isVisible("[data-event-click*=retry]"), "the game over card is up")
  test.ok(ui.click("[data-event-click*=retry]"))
  frames(3)
  test.eq(game.over, false)
  test.eq(game.score, 0)
  test.eq(game.lives, 3)
  test.eq(#engine.findTagged("alien"), 0, "the aliens of the last round are gone")

  -- Another scene replaces the game's (the editor's File > Open): its menus, HUD and music go
  engine.loadScene("scenes/physics.json")
  while engine.isLoadingScene() do wait() end
  frames(2)
  test.eq(ui.isVisible("#score"), false, "the HUD is gone with the game's scene")
  test.eq(ui.isVisible("[data-event-click*=play]"), false, "and so are its menus")
  test.eq(sound.isMusicPlaying(), false, "and its music")
  test.eq(game.playing, false)
  -- Its own scene again: it starts over from the main menu
  engine.loadScene("games/aliens/scene.json")
  while engine.isLoadingScene() do wait() end
  frames(2)
  test.eq(ui.isVisible("#score"), true, "the HUD is back")
  test.eq(ui.isVisible("[data-event-click*=play]"), true, "and the main menu")
  test.ok(ui.click("[data-event-click*=play]"))
  frames(90) -- the first wave flies in a second after Play
  test.eq(game.playing, true, "and it plays again")
  test.ok(#engine.findTagged("alien") > 0)
end)
