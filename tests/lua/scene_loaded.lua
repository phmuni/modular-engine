-- The game script (and this --script one) hears of a scene that replaced the open ones, not of additive ones; ui.unload
-- closes a document ui.load opened

local heard = {}
function onSceneLoaded(path) heard[#heard + 1] = path end

test.run(function()
  engine.loadScene("scenes/physics.json")
  while engine.isLoadingScene() do wait() end
  wait()
  test.eq(heard, { "scenes/physics.json" }, "a scene that replaced the others")
  engine.loadSceneAdditive("../tests/fixtures/additive_a.json")
  while engine.isLoadingScene() do wait() end
  wait()
  test.eq(#heard, 1, "not an additive one")

  test.ok(ui.load("../tests/fixtures/ui/test.rml"))
  test.ok(ui.isVisible("#score"), "shown")
  test.ok(ui.unload("../tests/fixtures/ui/test.rml"), "closed")
  wait()
  test.ok(not ui.isVisible("#score"), "gone")
  test.ok(not ui.unload("../tests/fixtures/ui/test.rml"), "not open any more")
  test.ok(ui.load("../tests/fixtures/ui/test.rml"), "loads again")
  test.ok(ui.isVisible("#score"))
end)
