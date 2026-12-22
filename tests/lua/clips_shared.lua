-- entity:addClips from Lua: a model plays the clips of another file with the same bones

test.run(function()
  local walker = engine.create("Walker", { model = "../tests/fixtures/models/rootwalker.glb" })
  local own = #walker:clips()
  test.ok(own > 0)
  test.eq(walker:addClips("models/no_such_model.glb"), false)
  test.eq(#walker:clips(), own)
  test.eq(walker:addClips("../tests/fixtures/models/rootwalker.glb"), true, "the same bones; its names are all taken")
  test.eq(#walker:clips(), own)
  local box = engine.create("Box", { model = "box" })
  test.eq(box:addClips("../tests/fixtures/models/rootwalker.glb"), false, "nothing to animate")
end)
