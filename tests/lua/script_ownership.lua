-- Who owns what a script opens: what an entity script opens (documents, menus, music, timers, tweens, click handlers)
-- goes with its entity (destroyed, its scene unloaded or replaced), what the game script opens stays. The test is the
-- game script here, so what it opens is the game's. Fixtures: tests/fixtures/ownership_*.lua.

local OWNER = "../tests/fixtures/ownership_entity.lua"
local COROUTINE = "../tests/fixtures/ownership_coroutine.lua"
local SCENE = "../tests/fixtures/ownership_scene.json"
local OTHER = "../tests/fixtures/additive_a.json"
local ANOTHER = "../tests/fixtures/additive_b.json"
local DOC = "../tests/fixtures/ui/test.rml"
local OPTIONS = "../tests/fixtures/ui/menu_options.rml"

local function frames(count)
  for _ = 1, count do
    wait()
  end
end

local function waitLoaded()
  local guard = 0
  while engine.isLoadingScene() and guard < 300 do
    wait()
    guard = guard + 1
  end
  test.eq(engine.isLoadingScene(), false, "the load finished")
  frames(2)
end

-- Everything the entity script opens is there while it lives
local function checkOpen(label)
  test.eq(ui.isVisible("#banner"), true, label .. ": its document is shown")
  test.eq(game.menu:isOpen(), true, label .. ": its menu is open")
  test.eq(sound.isMusicPlaying(game.music), true, label .. ": its music plays")
  local ticks = game.ticks or 0
  frames(10)
  test.ok(game.ticks > ticks, label .. ": its timer runs")
  local value = game.tweenValue or 0
  frames(5)
  test.ok(game.tweenValue > value, label .. ": its tween runs")
  local clicks = game.clicks or 0
  test.ok(ui.click("#button"))
  test.eq(game.clicks, clicks + 1, label .. ": its click handler runs")
end

-- And nothing is left of it afterwards
local function checkGone(label)
  frames(3)
  test.eq(ui.isVisible("#banner"), false, label .. ": its document is closed")
  test.eq(game.menu:isOpen(), false, label .. ": its menu is closed")
  test.eq(sound.isMusicPlaying(game.music), false, label .. ": its music stopped")
  local ticks, value, clicks = game.ticks, game.tweenValue, game.clicks
  wait(0.6) -- past its 0.4 s timer too
  test.eq(game.ticks, ticks, label .. ": its timer was cancelled")
  test.eq(game.tweenValue, value, label .. ": its tween was cancelled")
  test.eq(game.tweenDone, nil, label .. ": its tween never completed")
  test.eq(game.timerFired, nil, label .. ": its one-shot timer never ran")
  test.eq(ui.click("#button"), false)
  test.eq(game.clicks, clicks, label .. ": its click handler is gone")
end

local function reset()
  game.ticks, game.tweenValue, game.tweenDone, game.timerFired, game.clicks = nil, nil, nil, nil, nil
end

test.run(function()
  -- Destroying the entity
  reset()
  local e = engine.create("Owner", { script = OWNER })
  frames(3)
  test.eq(game.started, 1)
  checkOpen("destroy")
  e:destroy()
  checkGone("destroy")

  -- Its scene unloaded
  reset()
  engine.loadScene(OTHER)
  waitLoaded()
  engine.loadSceneAdditive(SCENE)
  waitLoaded()
  test.eq(game.started, 2)
  checkOpen("unload")
  test.eq(engine.unloadScene(SCENE), true)
  waitLoaded()
  checkGone("unload")

  -- Its scene replaced
  reset()
  engine.loadSceneAdditive(SCENE)
  waitLoaded()
  test.eq(game.started, 3)
  checkOpen("replace")
  engine.loadScene(OTHER)
  waitLoaded()
  checkGone("replace")

  -- A coroutine of the entity, and a timer callback of it, that open documents give them to it
  local c = engine.create("Coroutine", { script = COROUTINE })
  wait(0.4)
  test.eq(game.coroutineLoaded, true)
  test.eq(game.timerLoaded, true)
  test.eq(ui.isVisible("#banner"), true, "the coroutine's document is shown")
  test.eq(ui.isVisible("#hud_label"), true, "the timer callback's document is shown")
  c:destroy()
  frames(3)
  test.eq(ui.isVisible("#banner"), false, "the coroutine's document went with the entity")
  test.eq(ui.isVisible("#hud_label"), false, "so did the timer callback's")

  -- A coroutine that is still waiting when its entity goes does not open anything afterwards
  game.coroutineLoaded = nil
  local d = engine.create("Coroutine", { script = COROUTINE })
  frames(3)
  d:destroy()
  wait(0.4)
  test.eq(game.coroutineLoaded, nil)
  test.eq(ui.isVisible("#banner"), false)

  -- The game's own document, loaded again by an entity: it outlives the entity
  ui.load(DOC)
  frames(2)
  reset()
  local f = engine.create("Owner", { script = OWNER })
  frames(3)
  f:destroy()
  frames(3)
  test.eq(ui.isVisible("#banner"), true, "the game's document outlives the entity that loaded it again")
  test.eq(game.menu:isOpen(), false, "but its menu went")
  -- The entity first, the game script after: the game script takes it over
  ui.unload(DOC)
  frames(2)
  test.eq(ui.isVisible("#banner"), false)
  reset()
  local g = engine.create("Owner", { script = OWNER })
  frames(3)
  test.eq(ui.isVisible("#banner"), true)
  ui.load(DOC)
  g:destroy()
  frames(3)
  test.eq(ui.isVisible("#banner"), true, "a document the game script loaded after the entity is the game's")

  -- Two entities with the same document: it stays until the last one goes
  ui.unload(DOC)
  frames(2)
  reset()
  local h1 = engine.create("Owner", { script = OWNER })
  local h2 = engine.create("Owner", { script = OWNER })
  frames(3)
  h1:destroy()
  frames(3)
  test.eq(ui.isVisible("#banner"), true, "still held by the second entity")
  test.eq(game.menu:isOpen(), true, "so is the menu")
  h2:destroy()
  frames(3)
  test.eq(ui.isVisible("#banner"), false, "the last holder closes it")
  test.eq(game.menu:isOpen(), false)

  -- What the game script opens survives scenes coming and going
  local menu = ui.menu(OPTIONS, { pause = false, freeCursor = false, blockInput = false })
  local music = sound.music("sounds/music.wav", 0.1)
  local ticks = 0
  time.every(0.05, function() ticks = ticks + 1 end)
  ui.load(DOC)
  engine.loadSceneAdditive(ANOTHER)
  waitLoaded()
  engine.unloadScene(ANOTHER)
  waitLoaded()
  engine.loadScene(ANOTHER)
  waitLoaded()
  engine.loadScene(OTHER)
  waitLoaded()
  test.eq(menu:isOpen(), true, "the game's menu")
  test.eq(sound.isMusicPlaying(music), true, "the game's music")
  test.eq(ui.isVisible("#banner"), true, "the game's document")
  local before = ticks
  frames(10)
  test.ok(ticks > before, "the game's timer")

  -- Many cycles leave nothing behind
  for _ = 1, 40 do
    local owner = engine.create("Owner", { script = OWNER })
    frames(2)
    owner:destroy()
    frames(1)
  end
  frames(2)
  test.eq(game.menu:isOpen(), false)
  local count = game.ticks
  frames(10)
  test.eq(game.ticks, count, "no timer of the destroyed ones is left")
end)
