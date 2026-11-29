-- An entity script that makes a data model and loads a document that uses it (tests/cpp/luaPackTests.cpp): both are the
-- entity's, and go when it does.
function onStart(self)
  game.model = ui.model("hud", { score = 3, lives = 2, hot = true, items = {}, buy = function() end })
  ui.load("../tests/fixtures/ui/model.rml")
end
