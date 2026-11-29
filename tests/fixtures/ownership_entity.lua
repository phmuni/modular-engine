-- An entity script that opens one of everything a script can open (tests/lua/script_ownership.lua reads what it did
-- from the shared `game` table). All of it is the entity's: it goes when the entity does.
local DOC = "../tests/fixtures/ui/test.rml"
local MENU = "../tests/fixtures/ui/menu_main.rml"

function onStart(self)
  game.started = (game.started or 0) + 1
  ui.load(DOC)
  game.menu = ui.menu(MENU, { name = "own_menu", pause = false, freeCursor = false, blockInput = false })
  game.music = sound.music("sounds/music.wav", 0.1)
  time.every(0.05, function()
    game.ticks = (game.ticks or 0) + 1
  end)
  time.after(0.4, function()
    game.timerFired = true
  end)
  tween.value(0, 1, 1000, "linear", function(value)
    game.tweenValue = value
  end, function()
    game.tweenDone = true
  end)
  ui.onClick("button", function()
    game.clicks = (game.clicks or 0) + 1
  end)
end
