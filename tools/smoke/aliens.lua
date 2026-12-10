-- Drives Space Aliens (examples/assets/games/aliens, started with `engine aliens`) the way a player would: main menu ->
-- Options -> Back -> Play -> shots that hit the aliens score -> pause menu (Options, Resume) -> hits take the lives ->
-- game over (Play again) -> pause menu -> Main menu -> Play. The ship fires on a (simulated) Space key press, with the
-- ship moved under an alien to aim. tools/smoke_templates.py runs it.
local smoke = dofile(os.getenv("SMOKE_DIR") .. "/common.lua") -- the folder of these scripts, set by smoke_templates.py

local function visitOptions()
  smoke.press("options.rml", "the Options button")
  smoke.waitFor("[data-event-click*=back]", "the Options screen")
  smoke.press("toggle('fxaa')", "the FXAA toggle")
  smoke.press("toggle('fxaa')", "the FXAA toggle")
  smoke.press("back()", "Back")
  smoke.gone("[data-event-click*=back]", "the Options screen")
end

-- Shoots an alien of the front row that holds its place in the formation: the ship goes under it and Space (simulated) is
-- held until the alien is gone. Returns what it was worth (nil: none to shoot at, or it did not fall).
local function shootAnAlien()
  for _, alien in ipairs(engine.findTagged("alien")) do
    if alien.state == "formation" and not alien.dead and alien.slot.z == 0 then
      local points, ship = alien.points, engine.find("Ship")
      input.simulateKey("Space", true)
      for _ = 1, 90 do
        if not alien.valid then break end
        ship.position = vec3(alien.position.x, alien.position.y, game.PLAYER_Z)
        wait()
      end
      input.simulateKey("Space", false)
      wait()
      return not alien.valid and points or nil
    end
  end
  return nil
end

function onStart()
  smoke.run(function()
    -- Main menu, and its Options screen
    smoke.waitFor("[data-event-click*=play]", "the main menu")
    visitOptions()
    smoke.waitFor("[data-event-click*=play]", "the main menu again")

    -- Play: the menu goes away and the first wave flies in (1 s, then each alien enters in turn, 2.4 s to arrive)
    smoke.press("play", "Play")
    smoke.gone("[data-event-click*=play]", "the main menu")
    smoke.check(game.playing and game.lives == 3 and game.score == 0, "a round did not start")
    local ship = engine.find("Ship")
    smoke.check(ship and ship.valid, "there is no ship")
    for _ = 1, 400 do
      if game.alive == 18 and #engine.findTagged("alien") == 18 then break end
      wait()
    end
    smoke.check(game.alive == 18, "the first wave has " .. game.alive .. " aliens, not 18")
    smoke.frames(300) -- until they have all flown in
    smoke.check(engine.find("Alien").state == "formation", "the aliens did not settle into the formation")

    -- Shots that reach an alien destroy it and add its points to the score
    local score = 0
    for _ = 1, 3 do
      local points = shootAnAlien()
      smoke.check(points, "no alien in formation to shoot at, or it did not fall to the shots")
      smoke.frames(20) -- the shots still in flight
      score = score + points
    end
    smoke.check(game.score >= score, "score is " .. game.score .. ", expected at least " .. score)
    smoke.check(game.alive <= 15, "alive is " .. game.alive .. ", expected 15 or fewer")

    -- The pause menu: open, visit Options, Resume
    ui.pauseMenu():open()
    smoke.frames(2)
    smoke.check(ui.pauseMenu():isOpen(), "the pause menu did not open")
    smoke.waitFor("[data-event-click*=resume]", "the pause menu's Resume")
    visitOptions()
    smoke.press("resume", "Resume")
    smoke.frames(2)
    smoke.check(not ui.pauseMenu():isOpen(), "the pause menu did not close")

    -- A hit costs a life, and not another one while the ship blinks
    game.hitPlayer()
    game.hitPlayer()
    smoke.check(game.lives == 2, "lives is " .. game.lives .. ", expected 2")
    smoke.frames(2)
    smoke.check(#engine.findTagged("explosion") > 0, "no explosion for the hit")

    -- Out of lives: the game over card comes up after the last explosion
    for _ = 1, 2 do
      ship.hitCooldown = 0
      game.hitPlayer()
    end
    smoke.check(game.over, "the game is not over with no lives")
    smoke.waitFor("[data-event-click*=retry]", "the game over screen", 300)
    smoke.press("retry", "Play again")
    smoke.gone("[data-event-click*=retry]", "the game over screen")
    smoke.check(game.playing and not game.over and game.lives == 3 and game.score == 0, "Play again did not start over")
    smoke.frames(5)
    smoke.check(#engine.findTagged("alien") == 0, "the last round's aliens are still there")

    -- ... and to the main menu from the pause menu
    ui.pauseMenu():open()
    smoke.waitFor("[data-event-click*=menu]", "the pause menu's Main menu")
    smoke.press("'menu'", "Main menu")
    smoke.waitFor("[data-event-click*=play]", "the main menu after the pause menu")
    smoke.press("play", "Play")
    smoke.gone("[data-event-click*=play]", "the main menu")
  end, 4000)
end
