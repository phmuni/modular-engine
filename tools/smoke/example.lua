-- Drives an example game (in Lua, or with C++ too: the screens are the same): main menu -> Options -> Back ->
-- Play -> pause menu (Resume, and its Options) -> game over (Try again, Main menu) -> Play again.
local smoke = dofile(os.getenv("SMOKE_DIR") .. "/common.lua") -- the folder of these scripts, set by smoke_templates.py

-- Saves game.lua as an editor would, and waits until the engine has loaded it again: what the game keeps must survive
local function saveGameScript(count)
  local path = package.path:match("^[^?]*") .. "game.lua"
  local file = assert(io.open(path, "a"))
  file:write("\nfunction onReload() game.reloads = (game.reloads or 0) + 1 end\n")
  file:close()
  for _ = 1, 120 do
    if game.reloads == count then return end
    smoke.frames(1)
  end
  error("smoke: game.lua was not loaded again after it was saved")
end

function onStart()
  smoke.run(function()
    -- Main menu, and its Options screen
    smoke.waitFor("[data-event-click*=play]", "the main menu")
    smoke.visitOptions()
    smoke.waitFor("[data-event-click*=play]", "the main menu again")

    -- Start the game: the main menu goes away, also when the script was saved while it showed
    saveGameScript(1)
    smoke.press("play", "Play")
    smoke.gone("[data-event-click*=play]", "the main menu")

    -- The pause menu: open, visit Options, Resume
    ui.pauseMenu():open()
    smoke.frames(2)
    smoke.check(ui.pauseMenu():isOpen(), "the pause menu did not open")
    smoke.waitFor("[data-event-click*=resume]", "the pause menu's Resume")
    smoke.visitOptions()
    smoke.press("resume", "Resume")
    smoke.frames(2)
    smoke.check(not ui.pauseMenu():isOpen(), "the pause menu did not close")

    saveGameScript(2) -- and in the middle of a round

    -- Game over: a meteor hits the player, who stands still (time runs fast)
    time.setScale(30)
    smoke.waitFor("[data-event-click*=retry]", "the game over screen", 600)
    time.setScale(1)
    smoke.press("retry", "Try again")
    smoke.gone("[data-event-click*=retry]", "the game over screen")

    -- ... and back to the main menu from a second one
    time.setScale(30)
    smoke.waitFor("[data-event-click*=menu]", "the second game over screen", 600)
    time.setScale(1)
    smoke.press("'menu'", "Main menu")
    smoke.waitFor("[data-event-click*=play]", "the main menu after the game over")
    smoke.press("play", "Play")
  end, 3000)
end
