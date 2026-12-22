-- A module that holds one table in several places, tables as keys, and another module's tables: a reload changes only
-- its own, each by the place it is in

local unused = os.tmpname()
os.remove(unused)
local base = unused:gsub("\\", "/"):match("^(.*)/") .. "/module_references_" .. os.time() .. "_" .. math.random(1, 1000000)

local function save(name, source)
  local out = assert(io.open(name .. ".lua", "w"))
  out:write(source)
  out:close()
end

local weapons, moves = base .. "_weapons", base .. "_moves"

local function source(current, weapon, slash, wait)
  return string.format([[
local Weapons = require("%s")
local M = { moves = { slash = { damage = %d }, thrust = { damage = 20 } }, own = { damage = 1 } }
M.current = M.moves.%s
M.weapon = %s
M.cooldown = { [M.moves.slash] = %s }
return M
]], weapons, slash, current, weapon, wait)
end

test.run(function()
  save(weapons, "return { sword = { reach = 1 }, axe = { reach = 2, heavy = true } }")
  save(moves, source("slash", "Weapons.sword", 10, "1.2"))
  local W, M = require(weapons), require(moves)
  local sword, axe, slash, thrust = W.sword, W.axe, M.moves.slash, M.moves.thrust
  test.ok(M.current == slash and M.weapon == sword)

  wait(0.05)
  save(moves, source("thrust", "Weapons.axe", 11, "2"))
  wait(1.2)
  test.ok(M.moves.slash == slash and M.moves.thrust == thrust, "each table is the one of its place")
  test.eq(slash.damage, 11)
  test.eq(thrust.damage, 20)
  test.ok(M.current == thrust, "the shortcut points at the other one")
  test.ok(M.weapon == axe, "and at the other module's other table")
  test.eq(sword.reach, 1, "which was not written over")
  test.eq(sword.heavy, nil)
  test.eq(M.cooldown[slash], 2, "a table as a key is the one everyone holds")
  local entries = 0
  for _ in pairs(M.cooldown) do entries = entries + 1 end
  test.eq(entries, 1)

  -- A table of its own in the place of the other module's
  wait(0.05)
  save(moves, source("slash", "{ reach = 9 }", 12, "3"))
  wait(1.2)
  test.eq(M.weapon.reach, 9)
  test.eq(axe.reach, 2, "the other module's is still as it was")
  test.eq(slash.damage, 12)
  test.ok(M.current == slash)
  test.eq(debug, nil, "scripts have no debug library")

  os.remove(weapons .. ".lua")
  os.remove(moves .. ".lua")
end)
