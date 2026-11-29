-- An entity script whose coroutine opens a document after a wait, and whose timer callback opens another: what a script
-- opens from a coroutine or a callback is still the entity's (tests/lua/script_ownership.lua)
function onStart(self)
  self:run(function()
    wait(0.1)
    ui.load("../tests/fixtures/ui/test.rml")
    game.coroutineLoaded = true
  end)
  time.after(0.1, function()
    ui.load("../tests/fixtures/ui/ownership_hud.rml")
    game.timerLoaded = true
  end)
end
