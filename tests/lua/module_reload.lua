-- A module whose file changes while the game runs is brought up to date in the table everyone already holds: functions,
-- values, nested tables, lists, objects made with it. What the game keeps in it stays, and a broken file changes nothing.

-- Beside the temporary files, under a name without dots (in a module's name a dot is a slash; on Windows the temporary
-- names have one)
local unused = os.tmpname()
os.remove(unused)
local name = unused:gsub("\\", "/"):match("^(.*)/") .. "/module_reload_" .. os.time() .. "_" .. math.random(1, 1000000)
local file = name .. ".lua"

-- The engine looks at the files twice a second, and tells by their time
local function save(source)
  local out = assert(io.open(file, "w"))
  out:write(source)
  out:close()
end

local function edit(source)
  wait(0.05)
  save(source)
  wait(1.2)
end

test.run(function()
  save([[
local M = { damage = 10, blow = { cost = 1, kind = "a" }, list = { 1, 2, 3 } }
M.__index = M
local bonus = 1
function M.new(health) return setmetatable({ health = health }, M) end
function M:left() return self.health - M.damage - bonus end
function M.same(other) return other == M end
return M
]])
  local M = require(name)
  local blow, list = M.blow, M.list
  local someone = M.new(100)
  test.eq(someone:left(), 89)
  M.now = { hits = 7 } -- state the game keeps in the module
  local now = M.now

  edit([[
local M = { damage = 25, blow = { cost = 4, extra = true }, list = { 9 } }
M.__index = M
local bonus = 5
function M.new(health) return setmetatable({ health = health }, M) end
function M:left() return self.health - M.damage - bonus end
function M:half() return self:left() / 2 end
function M.same(other) return other == M end
return M
]])
  test.ok(require(name) == M, "the table everyone holds")
  test.eq(M.damage, 25)
  test.ok(M.blow == blow, "a table inside is the same one too")
  test.eq(blow.cost, 4)
  test.eq(blow.extra, true)
  test.eq(blow.kind, "a", "a field the new file does not have stays")
  test.ok(M.list == list)
  test.eq(#list, 1, "a list gets as short as the new one")
  test.eq(list[1], 9)
  test.eq(someone:left(), 70, "an object made before goes by the new code and values")
  test.eq(someone:half(), 35, "and has the new methods")
  test.ok(M.same(M), "the module's own local is the table everyone holds")
  test.ok(M.now == now and now.hits == 7, "what the game keeps in it stays")
  M.damage = 30
  test.eq(M.new(100):left(), 65, "the new functions read the table everyone holds")

  -- A file with an error, then one that fails while it runs: reported, and the module goes on as it was
  test.expectError("unexpected symbol")
  edit("local M = { damage = = 3 }\nreturn M\n")
  test.eq(M.damage, 30)
  test.eq(someone:left(), 65)
  test.expectError("broken on purpose")
  edit("error('broken on purpose')\n")
  test.eq(someone:left(), 65)

  edit("local M = { damage = 1 }\nreturn M\n")
  test.eq(M.damage, 1, "fixed")
  test.ok(require(name) == M)
  os.remove(file)
  wait(0.7)
  test.eq(M.damage, 1, "a file that is gone changes nothing")
end)
