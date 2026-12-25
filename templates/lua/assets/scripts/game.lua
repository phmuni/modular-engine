-- The whole game: a main menu, a round of dodging meteors for as long as you can, and a game over screen. The screens
-- are documents in assets/ui; their buttons call onMenuAction below. Runs before the entities' scripts; its `game`
-- table is shared with all of them, and outlasts a save of this file (it runs again then, with its locals gone): what
-- the game keeps goes there.

local VIEW = vec3(0, 20, 12) -- where the camera is, from what it looks at

local function seconds(value) return string.format("%.1f", value) end

-- A flash and sparks that go away by themselves: a copy of prefabs/impact.json
local function burst(position, count)
  local entity = engine.spawn("prefabs/impact.json", position + vec3(0, 0.5, 0))
  entity:burst(count)
  tween.to(entity, "intensity", 0, 0.5)
  entity:run(function()
    wait(1)
    entity:destroy()
  end)
  return entity
end

local function layTiles()
  for x = -9, 9, 2 do
    for z = -9, 9, 2 do
      engine.create("Tile", { model = "box", position = vec3(x, 0, z), scale = vec3(1.92, 0.04, 1.92),
                              color = vec3(0.16, 0.18, 0.27) })
    end
  end
end

-- Every meteor is a copy of prefabs/meteor.json, so changing that file changes them all. Its script does the rest.
local function dropMeteor()
  local x, z = math.random() * 18 - 9, math.random() * 18 - 9
  if math.random() < 0.35 then -- some are aimed, so standing still is no way out
    x, z = game.player.position.x, game.player.position.z
  end
  engine.spawn("prefabs/meteor.json", vec3(x, 14, z))
end

-- What the last round left: its meteors, their marks on the floor and their sparks (all have the tag)
local function clearMeteors()
  for _, entity in ipairs(engine.findTagged("meteor")) do
    entity:destroy()
  end
end

local function startRound()
  clearMeteors()
  game.player = engine.spawn("prefabs/player.json", vec3(0, 0.6, 0))
  -- The engine moves the camera after the physics and the scripts, so it does not jitter
  camera.follow(game.player, { offset = VIEW, smoothing = 0.15, followRotation = false })
  game.time = 0
  game.nextMeteor = 0.5 -- seconds until one falls
  game.hit = false
  game.playing = true
end

-- A menu pauses the game under it and takes the keys and the mouse; Escape does nothing in the main menu
local function showMainMenu()
  clearMeteors()
  camera.stopFollow()
  camera.lookAt(VIEW, vec3(0, 0, 0))
  ui.text("time", seconds(0))
  game.mainMenu = ui.menu("ui/mainMenu.rml", { escape = "none" })
  ui.text("menu-best", seconds(game.best))
end

local function endRound()
  game.playing = false
  local record = game.time > game.best
  if record then
    game.best = game.time
    save.set("best", game.best) -- saved data: still there the next time the game runs
    save.write()                -- now, rather than when the game closes
    ui.text("best", seconds(game.best))
  end

  burst(game.player.position, 150).particles.startColor = vec3(0.3, 0.9, 1)
  game.player:destroy()
  sound.play("sounds/player_hit.wav")
  camera.shake(3, 0.6)
  time.setScale(0.2) -- a moment of slow motion, then the screen
  time.after(0.2, function()
    time.setScale(1)
    game.gameOver = ui.menu("ui/gameOver.rml", { escape = "none" })
    ui.text("result", record and "New record!" or "Game over")
    ui.text("final-time", seconds(game.time))
    ui.text("final-best", seconds(game.best))
  end)
end

-- meteor.lua calls this where one lands
function game.impact(position, radius)
  burst(position, 60)
  camera.shake(0.5, 0.2)
  sound.playAt("sounds/explosion.wav", position, 0.5, 0.8 + math.random() * 0.4)
  if game.playing and vec3.distance(game.player.position, position) < radius then
    game.hit = true -- onUpdate ends the round: a timer made here would go away with the meteor
  end
end

function onStart()
  ui.pauseMenu(true) -- Escape while playing: the menu in assets/ui/pauseMenu.rml (Resume, Options, Quit)
  ui.loadingScreen() -- assets/ui/loading.rml shows while a scene takes a moment to load (engine.loadScene)
  ui.load("ui/hud.rml")
  layTiles()
  game.playing = false
  game.best = save.get("best", 0)
  ui.text("best", seconds(game.best))
  showMainMenu()
end

-- What the buttons of the menus ask for: action('play') in mainMenu.rml, and so on
function onMenuAction(menu, name)
  if name == "play" then
    game.mainMenu:close()
    startRound()
  elseif name == "retry" then
    game.gameOver:close()
    startRound()
  elseif name == "menu" then
    game.gameOver:close()
    showMainMenu()
  end
end

-- The clock runs on game time, so it stands still under a menu
function onUpdate(dt)
  if not game.playing then return end
  if game.hit then
    endRound()
    return
  end
  game.time = game.time + dt
  ui.text("time", seconds(game.time))

  game.nextMeteor = game.nextMeteor - dt
  if game.nextMeteor <= 0 then
    dropMeteor()
    game.nextMeteor = math.max(0.2, 0.8 - game.time * 0.012) -- more and more of them
  end
end
