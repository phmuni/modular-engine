-- ui.model from Lua: the reference reads and writes values, arrays and records, and ends up gone with its model. What a
-- document shows of it is checked from C++ (luaPackTests.cpp).

test.run(function()
  local flags = { a = true, b = false }
  local m = ui.model("probe", { score = 0, name = "ann", items = {}, flags = flags, pos = vec3(1, 2, 3), ping = function() end })
  test.ok(m ~= nil)
  test.eq(m.score, 0)
  test.eq(m.name, "ann")
  test.eq(#m.items, 0, "an empty table is an array")
  test.eq(m.flags.a, true)
  test.eq(m.flags.b, false)
  test.eq(m.pos.y, 2, "a vec3 is a record x, y, z")
  test.ok(m.nothing == nil, "an unknown name is nil")
  test.ok(m.ping == nil, "a function is an event, not a value")

  m.score = 5
  test.eq(m.score, 5)
  m.score = "five"
  test.eq(m.score, "five", "the type can change")
  m.score = 12.5
  test.eq(m.score, 12.5)

  -- Arrays: append, insert, read, change an element's field, remove the last
  m.items[1] = { name = "pear", qty = 2 }
  table.insert(m.items, { name = "fig", qty = 4 })
  m.items[#m.items + 1] = { name = "plum", qty = 1 }
  test.eq(#m.items, 3)
  test.eq(m.items[2].name, "fig")
  m.items[2].qty = 40
  test.eq(m.items[2].qty, 40)
  m.items[1] = { name = "apple", qty = 9 }
  test.eq(m.items[1].name, "apple", "an element is replaced")
  local names = {}
  for i, item in ipairs(m.items) do names[i] = item.name end
  test.eq(table.concat(names, ","), "apple,fig,plum")
  m.items[#m.items] = nil
  test.eq(#m.items, 2, "nil removes the last element")
  table.remove(m.items, 1)
  test.eq(#m.items, 1)
  test.eq(m.items[1].name, "fig")

  -- Records: add and remove fields, walk them
  m.flags.c = true
  test.eq(m.flags.c, true)
  m.flags.a = nil
  test.ok(m.flags.a == nil)
  local seen = 0
  for key, value in pairs(m.flags) do seen = seen + 1 end
  test.eq(seen, 2)
  local copy = ui.snapshot(m.items)
  test.eq(copy[1].name, "fig")
  copy[1].name = "changed"
  test.eq(m.items[1].name, "fig", "a snapshot is a copy")
  test.eq(tostring(m.items[1]), "model probe.items[1]")

  -- Assigning a reference copies what it points at
  m.second = m.items
  test.eq(#m.second, 1)
  m.items[2] = { name = "kiwi", qty = 1 }
  test.eq(#m.second, 1, "a copy, not a link")

  -- A new top-level name works for the model (a document loaded before it cannot use it)
  m.extra = 1
  test.eq(m.extra, 1)

  -- Writes that lead nowhere warn and change nothing
  m.items[10] = { name = "far" }
  test.eq(#m.items, 2)
  test.ok(not pcall(function() m.bad = { 1, 2, x = 3 } end), "a table that is no array and no record is an error")
  test.ok(not pcall(function() m.bad = print end), "a function is no value")
  test.ok(not pcall(function() m.bad = {} ; m.bad = { f = print } end))

  -- Found again by name; made again, it keeps the same model with the new values
  local found = ui.findModel("probe")
  test.ok(found ~= nil)
  test.eq(found.name, "ann")
  local again = ui.model("probe", { score = 99, name = "bob", items = {} })
  test.eq(m.score, 99, "the old reference sees the new values")
  test.eq(again.name, "bob")
  test.eq(#m.items, 0)

  -- Taken by a menu's model: nothing
  test.ok(ui.findModel("nothing_here") == nil)

  -- Removed: the references are gone
  test.ok(ui.removeModel("probe"))
  test.ok(not ui.removeModel("probe"))
  test.ok(not pcall(function() return m.score end), "a reference to a removed model is an error")
  test.ok(ui.findModel("probe") == nil)
end)
