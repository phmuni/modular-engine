-- Starts Space Aliens straight into the game, for tools/regression.py's "aliens" case: waits for the main menu, seeds
-- the random numbers (the formations' entry paths, the dives and the enemy fire depend on them), and clicks Play as a
-- player would. Run with `engine aliens --deterministic --script tools/smoke/aliens_start.lua`.

function onStart()
  engine.run(function()
    while not ui.isVisible("[data-event-click*=play]") do
      wait()
    end
    math.randomseed(1)
    ui.click("[data-event-click*=play]")
  end)
end
