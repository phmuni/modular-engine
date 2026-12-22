-- require by a module's path in assets/, with slashes or dots: loaded once and shared; a missing one is an error that
-- names it

test.run(function()
  local Stamina = require("games/duel/scripts/combat/stamina")
  test.ok(type(Stamina.new) == "function")
  test.ok(require("games/duel/scripts/combat/stamina") == Stamina, "loaded once")
  test.ok(type(require("games.duel.scripts.combat.stamina").new) == "function", "dots are slashes")

  local found, message = pcall(require, "games/duel/scripts/nothing")
  test.ok(not found)
  test.ok(tostring(message):find("games/duel/scripts/nothing", 1, true), tostring(message))
end)
