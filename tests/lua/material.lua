-- Material files from Lua: entity:setMaterial / material, shared between entities until one of them changes its part

local RED = "../tests/fixtures/materials/red_metal.mat.json"

test.run(function()
  local a = engine.create("A", { model = "box" })
  local b = engine.create("B", { model = "box", position = vec3(3, 0, 0) })
  test.eq(a:material(), "", "the model file's own material at first")

  test.ok(a:setMaterial(RED), "set on every part")
  test.ok(b:setMaterial(RED, 0), "set on part 0")
  test.eq(a:material(), RED)
  test.eq(b:material(0), RED)

  -- Changing one entity's part keeps the file's name (its copy came from it) and leaves the other alone
  a:setRoughness(0.9)
  test.eq(a:material(), RED)
  test.eq(b:material(), RED)

  test.ok(not a:setMaterial("materials/does_not_exist.mat.json"), "a missing file changes nothing")
  test.eq(a:material(), RED)
  test.ok(a:setMaterial(""), "back to the model file's own material")
  test.eq(a:material(), "")
end)
