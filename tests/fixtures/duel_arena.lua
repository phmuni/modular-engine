-- The duel's practice arena for tests/lua/duel_arena_input.lua and duel_guard_input.lua: loads it, and helpers to play it

local Arena = {}
local player, guard

-- Waits until `condition` holds, `seconds` at most
function Arena.waitFor(condition, seconds, what)
  local frames = math.floor(seconds * 60)
  for _ = 1, frames do
    if condition() then
      return true
    end
    wait()
  end
  return test.ok(false, "waited " .. seconds .. " s for " .. what)
end

function Arena.click(button)
  input.simulateMouseButton(button, true)
  wait()
  wait()
  input.simulateMouseButton(button, false)
end

function Arena.tap(key)
  input.simulateKey(key, true)
  wait()
  wait()
  input.simulateKey(key, false)
end

-- Both whole and idle, face to face at `distance`; the guard decides nothing by itself (`patience` is endless)
function Arena.faceOff(distance)
  Arena.waitFor(function() return not player.duelist.performer:busy() and not guard.duelist.performer:busy() end, 4, "both to be idle")
  guard.patience, guard.guardChance, guard.reactChance, guard.comboChance = 1e6, 0, 0, 0
  guard.circleSpeed, guard.circleFor, guard.shieldUp, guard.combo = 0, 1e6, false, false
  guard.state = "duel"
  player.duelist.fighter:revive()
  guard.duelist.fighter:revive()
  player.position, player.rotation = vec3(0, 0.95, 46), vec3(0, 0, 0)
  guard.position, guard.rotation = vec3(0, 0.95, 46 - distance), vec3(0, 180, 0)
  wait(0.3)
end

function Arena.state(entity)
  return entity.duelist.model.animationState
end

-- Loads it; the player and the guard (or the boss, from arena_boss.json)
function Arena.load(scene, foe)
  engine.loadGameLayer("games/duel/game.json")
  engine.loadScene("games/duel/scenes/" .. (scene or "arena") .. ".json")
  Arena.waitFor(function()
    player, guard = engine.find("Knight"), engine.find(foe or "Guard")
    return not engine.isLoadingScene() and player and guard and player.duelist and guard.duelist
  end, 10, "the arena")
  return player, guard
end

return Arena
