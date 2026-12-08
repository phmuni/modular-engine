-- Space Aliens (examples/assets/games/aliens): the scene loads, the game script starts a round from the main menu's Play
-- button, a shot that reaches an alien destroys it and scores its points, a hit costs a life, the third ends the game
-- and Play again starts over. The test is the game script here, so it loads the real one (game.lua) once the scene is
-- in; the test hands its onUpdate and onMenuAction to the engine and calls its onStart.

-- Where the game script is depends on where the test was started from (the repository, or bin/)
local gameScript
for _, path in ipairs({ "examples/assets/games/aliens/scripts/game.lua", "../examples/assets/games/aliens/scripts/game.lua" }) do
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

-- The ship's shots in flight (the aliens' are tagged "shot" too, and are not friendly)
local function shipShots()
  local count = 0
  for _, shot in ipairs(engine.findTagged("shot")) do
    if shot.friendly then count = count + 1 end
  end
  return count
end

local function frames(count)
  for _ = 1, count do
    wait()
  end
end

-- The player's way of shooting: the ship goes under `target` and Space is held (simulated, so the ship's own script reads
-- it as a key press) until the target is gone or `limit` frames pass. The shots meet in front of the ship, where it is.
local function shootDown(target, limit)
  local ship = engine.find("Ship")
  input.simulateKey("Space", true)
  for _ = 1, limit do
    if not target.valid then break end
    ship.position = vec3(target.position.x, target.position.y, game.PLAYER_Z)
    wait()
  end
  input.simulateKey("Space", false)
  wait()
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
    if not target and alien.slot.z == 0 then target = alien end -- the front row, which the first shots reach
  end

  -- Space (simulated) makes the ship fire, and a shot that reaches an alien destroys it and adds its points
  local points = target.points
  test.ok(points >= 10, "an alien is worth something")
  test.eq(shipShots(), 0, "nothing fired yet")
  shootDown(target, 90)
  test.eq(target.valid, false, "the alien is gone")
  test.ok(game.score >= points, "the score has the alien's points")
  test.ok(game.alive <= 17)
  frames(130) -- the shots that missed fly on and end by themselves
  test.eq(shipShots(), 0, "the shots are gone after their flight")
  test.ok(game.score % 10 == 0)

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

  -- Without Space the ship does not fire
  frames(2)
  test.eq(shipShots(), 0)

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
  -- The play session starts over in that other scene (the editor's Stop runs the game script again): nothing of the
  -- game comes up
  startGame()
  frames(2)
  test.eq(ui.isVisible("#score"), false, "no HUD in another game's scene")
  test.eq(ui.isVisible("[data-event-click*=play]"), false, "no main menu")
  test.eq(sound.isMusicPlaying(), false, "no music")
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
