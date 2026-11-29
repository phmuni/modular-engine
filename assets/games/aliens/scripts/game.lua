-- Space Aliens, the game script: the waves, the formations, the dives and the enemy fire, the score and the lives, and
-- the menus (main menu, pause menu, game over). Waves of aliens fly in from the far end into formations, sway there,
-- shoot at the ship and now and then dive at it. The scene (scene.json) has the camera, the sky, the lights and the
-- ship; the aliens, the shots and the explosions are prefabs this script spawns (prefabs/). The entities' own
-- scripts (ship.lua, alien.lua, shot.lua, explosion.lua, camera.lua) move them and call back into the shared `game`
-- table defined here. Starts after the scene is loaded and runs before the entities' scripts.

local WAVES = 4
local PLAYER_Z = 6          -- the ship's depth
local FORMATION_Z = -22     -- the formation's center
local FORMATION_Y = 5
local SPAWN_Z = -110        -- where aliens enter from
local SWAY = vec3(2.5, 1, 2) -- the formation sways around its center by up to this much

local PREFABS = {
  alien = "games/aliens/prefabs/alien.json",
  playerShot = "games/aliens/prefabs/playerShot.json",
  enemyShot = "games/aliens/prefabs/enemyShot.json",
  shipExplosion = "games/aliens/prefabs/explosionShip.json",
}
-- The explosion of an alien has its row's color; the front row is worth the least
local ROWS = {
  { color = vec3(0.2, 0.85, 0.25), explosion = "games/aliens/prefabs/explosionGreen.json" },
  { color = vec3(0.95, 0.75, 0.1), explosion = "games/aliens/prefabs/explosionYellow.json" },
  { color = vec3(1.0, 0.15, 0.12), explosion = "games/aliens/prefabs/explosionRed.json" },
}

game.PLAYER_Z = PLAYER_Z
game.WAVES = WAVES

-- Formations --------------------------------------------------------------------------------------------------------

-- Each wave's formation, centered on (0, 0): a list of { offset = vec3 from the center (z > 0 is nearer the player),
-- row = 1 to 3 }. The heights are added to the formation center's.
local function formation(wave)
  local slots = {}
  local function add(x, y, z, row)
    slots[#slots + 1] = { offset = vec3(x, y, z), row = row }
  end
  if wave == 0 then -- a wall of three rows at different heights, the back rows further away
    for row = 0, 2 do
      for col = 0, 5 do
        add((col - 2.5) * 3.2, (row - 1) * 2.6, -row * 3, row + 1)
      end
    end
  elseif wave == 1 then -- a V pointing at the player, rising at the wings
    for i = -5, 5 do
      local side = math.abs(i)
      add(i * 1.6, -2.5 + side * 1.0, -side * 1.6, side // 2 + 1)
    end
  elseif wave == 2 then -- a ring around a pair at its center
    for i = 0, 11 do
      local angle = math.pi * 2 * i / 12
      add(math.cos(angle) * 7.5, math.sin(angle) * 3.4, math.sin(angle * 2) * 2, 2)
    end
    add(-1.3, 0, -2, 3)
    add(1.3, 0, -2, 3)
  else -- two crossing diagonals, deep
    for i = 0, 6 do
      local t = i - 3
      add(t * 2.6, t * 1.1, -math.abs(t) * 2 - 1, i % 3 + 1)
      if i ~= 3 then
        add(t * 2.6, -t * 1.1, -math.abs(t) * 2 - 1, (i + 1) % 3 + 1)
      end
    end
  end
  return slots
end

local waveSizes, totalAliens = {}, 0
for wave = 0, WAVES - 1 do
  waveSizes[wave] = #formation(wave)
  totalAliens = totalAliens + waveSizes[wave]
end

-- Later waves dive and shoot more often
local function diveInterval(wave) return math.max(3.6 - wave * 0.6, 1.2) end
local function shootInterval(wave) return math.max(1.5 - wave * 0.25, 0.55) end

-- Where the formation is now: aliens in it hold their slot around this point
function game.formationCenter()
  local t = game.time
  return vec3(0, FORMATION_Y, FORMATION_Z) + SWAY * vec3(math.sin(t * 0.45), math.sin(t * 0.8), math.sin(t * 0.3))
end

-- Where both cannons' shots meet: straight ahead of the ship, at about the depth of the formation's front row
function game.aimPoint()
  local ship = game.ship.position
  return vec3(ship.x, ship.y, game.formationCenter().z + 4)
end

-- State --------------------------------------------------------------------------------------------------------------

local mainMenu, gameOver
local waves        -- the coroutine that spawns the waves
local diveTimer, shootTimer = 0, 0
local waiting = true   -- between waves: the next one has not spawned yet
local hintTimer = 0      -- seconds the controls stay on screen, counting down from the first round's start
local endTimer = 0       -- seconds until the game over card, after the last hit or the last alien

local function random(from, to) return from + (to - from) * math.random() end

-- The HUD (ui/hud.rml) is changed by element id, only when something changes
local function refreshHud()
  local remaining = game.alive
  for wave = game.wave + (waiting and 0 or 1), WAVES - 1 do
    remaining = remaining + waveSizes[wave]
  end
  ui.text("score", game.score)
  ui.text("wave", math.min(game.wave + 1, WAVES))
  ui.text("remaining", remaining)
  ui.style("fill", "width", string.format("%.1f%%", 100 * remaining / totalAliens))
  for life = 1, 3 do
    ui.class("life" .. life, "lost", game.lives < life)
  end
end

local function addScore(points)
  game.score = game.score + points
  ui.class("score", "bump", true)
  time.after(0.08, function() ui.class("score", "bump", false) end)
end

-- Entities --------------------------------------------------------------------------------------------------------------

-- A shot flying with `velocity`, pointed along its flight; shot.lua moves it
function game.spawnShot(prefab, position, velocity)
  local direction = velocity:normalized()
  local rotation = vec3(math.deg(math.asin(direction.y)), math.deg(math.atan(-direction.x, -direction.z)), 0)
  local shot = engine.spawn(PREFABS[prefab], position, rotation)
  shot.heading = velocity
  return shot
end

local function spawnWave(wave)
  for index, slot in ipairs(formation(wave)) do
    local row = ROWS[slot.row]
    local from = vec3(slot.offset.x * 2.5 + random(-6, 6), 4.5 + random(-6, 6), SPAWN_Z)
    local alien = engine.spawn(PREFABS.alien, from)
    -- What this alien is, for alien.lua (set before its onStart)
    alien.slot = slot.offset
    alien.tint = row.color
    alien.explosion = row.explosion
    alien.points = slot.row * 10 * (wave + 1)
    alien.delay = (index - 1) * 0.12
    alien.origin = from
    alien.curve = vec3(random(-18, 18), random(-8, 8), 0)
  end
  game.alive = game.alive + waveSizes[wave]
  diveTimer = diveInterval(wave) + 2 -- time to settle in first
  shootTimer = 2
end

-- Takes an alien out (a shot hit it, or it rammed the ship); the shot's hit scores
function game.destroyAlien(alien, scored)
  if alien.dead then return end
  alien.dead = true
  engine.spawn(alien.explosion, alien.position)
  sound.playAt("sounds/explosion.wav", alien.position, 0.8)
  if scored then addScore(alien.points) end
  game.alive = game.alive - 1
  if alien.entry then tween.cancel(alien.entry) end
  alien:destroy()
  refreshHud()
end

-- Rounds ---------------------------------------------------------------------------------------------------------------

local function finish(won)
  game.over, game.won = true, won
  game.ship:setEmission(won and vec3(0.15, 1, 0.2) or vec3(1, 0.1, 0.1), won and 1.2 or 3)
  for _, dot in ipairs(engine.find("Reticle"):children()) do dot:setVisible(false) end
  if game.score > game.best then
    game.best = game.score
    save.set("aliensBest", game.best)
  end
  endTimer = won and 0.6 or 1.2 -- the aliens keep flying while the last explosion plays, then the card comes up
end

local function showGameOver()
  gameOver = ui.menu("games/aliens/ui/gameOver.rml", { escape = "none" }) -- the game stops under it
  ui.text("result", game.won and "Earth is safe" or "Game over")
  ui.text("final-score", game.score)
  ui.text("final-best", game.best)
  ui.class("end-card", "won", game.won)
end

-- The waves, one after the other: spawn, wait until none is left, a breath before the next
local function runWaves()
  wait(1)
  while game.wave < WAVES do
    waiting = false
    spawnWave(game.wave)
    refreshHud()
    while game.alive > 0 do wait() end
    game.wave = game.wave + 1
    waiting = true
    refreshHud()
    if game.wave >= WAVES then
      finish(true)
      return
    end
    wait(2)
  end
end

-- Takes everything the last round made away and puts the ship and the numbers back
local function resetWorld()
  if waves then engine.stop(waves) end
  waves = nil
  for _, tag in ipairs({ "alien", "shot", "explosion" }) do
    for _, entity in ipairs(engine.findTagged(tag)) do entity:destroy() end
  end
  game.score, game.lives, game.wave, game.alive = 0, 3, 0, 0
  game.time, game.over, game.won, game.playing = 0, false, false, false
  waiting = true
  endTimer = 0
  game.resetShip()
  for _, dot in ipairs(engine.find("Reticle"):children()) do dot:setVisible(true) end
  refreshHud()
end

local function startRound()
  resetWorld()
  game.playing = true
  waves = engine.run(runWaves)
  if hintTimer == 0 then hintTimer = 6 end -- the controls, for the first seconds of the first round
end

local function showMainMenu()
  mainMenu = ui.menu("games/aliens/ui/mainMenu.rml", { escape = "none" })
  ui.text("menu-best", game.best)
end

function game.hitPlayer()
  local ship = game.ship
  if game.over or ship.hitCooldown > 0 then return end
  ship.hitCooldown = ship.hitInvincibility
  engine.spawn(PREFABS.shipExplosion, ship.position)
  sound.playAt("sounds/player_hit.wav", ship.position, 1)
  game.lives = game.lives - 1
  refreshHud()
  if game.lives <= 0 then finish(false) end
end

-- Callbacks ------------------------------------------------------------------------------------------------------------

local SCENE = "games/aliens/scene.json"
local started = false -- onStart has run (a scene loaded before that is the game's own first one)
local away = false    -- another scene replaced the game's

-- Puts the game away: its round, menus, HUD and music
local function leave()
  if waves then engine.stop(waves) end
  waves = nil
  game.playing = false
  for _, menu in ipairs({ mainMenu, gameOver, ui.pauseMenu() }) do
    if menu and menu:isOpen() then menu:close() end
  end
  ui.pauseMenu(false)
  ui.unload("games/aliens/ui/hud.rml")
  sound.stopMusic()
end

function onStart()
  started = true
  input.bindings("games/aliens/input.json") -- fire, moveX, moveY (keys and a gamepad)
  ui.load("games/aliens/ui/hud.rml")
  ui.pauseMenu{ document = "games/aliens/ui/pauseMenu.rml" } -- Escape while playing: Resume, Options, Main menu, Quit
  game.ship = engine.find("Ship")
  game.best = save.get("aliensBest", 0)

  -- The aliens spawn during play: read their model and the sounds now instead of on the first spawn
  engine.preload("models/alien/alien.glb")
  for _, name in ipairs({ "laser", "enemy_shot", "explosion", "player_hit" }) do
    sound.preload("sounds/" .. name .. ".wav")
  end
  sound.music("sounds/music.wav", 0.4)

  game.alive = 0
  game.resetShip = game.resetShip or function() end -- ship.lua replaces it when it starts
  game.playing = false
  game.score, game.lives, game.wave, game.time = 0, 3, 0, 0
  game.over, game.won = false, false
  refreshHud()
  showMainMenu()
end

-- A scene replaced the open ones (the editor's File > Open, say): another game's scene puts this one away; its own
-- scene, opened again, starts it over from the main menu
function onSceneLoaded(path)
  if not started then return end
  local own = path:sub(-#SCENE) == SCENE
  if not own and away then return end
  leave()
  away = not own
  if own then onStart() end
end

-- What the buttons of the menus ask for: action('play') in mainMenu.rml, and so on
function onMenuAction(menu, name)
  if menu == "mainMenu" and name == "play" then
    mainMenu:close()
    startRound()
  elseif menu == "gameOver" and name == "retry" then
    gameOver:close()
    startRound()
  elseif menu == "gameOver" and name == "menu" then
    gameOver:close()
    resetWorld()
    showMainMenu()
  elseif menu == "pause" and name == "menu" then
    ui.pauseMenu():close()
    resetWorld()
    showMainMenu()
  end
end

-- One of the aliens in formation breaks off to ram the ship, and one shoots at where it is
function onUpdate(dt)
  if not game.playing then return end
  game.time = game.time + dt
  -- Timers here rather than time.after: a callback made inside a coroutine (runWaves, or a script that clicks Play)
  -- is lost when that coroutine ends, and calling it crashes the engine
  if hintTimer > 0 then
    hintTimer = hintTimer - dt
    if hintTimer <= 0 then
      hintTimer = -1 -- never again
      ui.class("hint", "hidden", true)
    end
  end
  if endTimer > 0 then
    endTimer = endTimer - dt
    if endTimer <= 0 then showGameOver() end
  end
  if game.over or waiting then return end

  local inFormation = {}
  for _, alien in ipairs(engine.findTagged("alien")) do
    if alien.state == "formation" and not alien.dead then inFormation[#inFormation + 1] = alien end
  end
  if #inFormation == 0 then return end

  local ship = game.ship.position
  diveTimer = diveTimer - dt
  if diveTimer <= 0 then
    local diver = inFormation[math.random(#inFormation)]
    diver.state = "diving"
    diver.course = (ship - diver.position):normalized() * (15 + game.wave * 2.5)
    diveTimer = diveInterval(game.wave) * random(0.7, 1.3)
  end

  shootTimer = shootTimer - dt
  if shootTimer <= 0 then
    local from = inFormation[math.random(#inFormation)].position + vec3(0, 0, 1)
    game.spawnShot("enemyShot", from, (ship - from):normalized() * (16 + game.wave * 3))
    sound.playAt("sounds/enemy_shot.wav", from, 0.5)
    shootTimer = shootInterval(game.wave) * random(0.6, 1.4)
  end
end
