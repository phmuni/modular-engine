-- The turns of a group in the cases that go wrong: a guard staggered on its way in, impatient ones, and a guard that
-- backs away with the end of the floor behind it

test.run(function()
  engine.loadGameLayer("games/duel/game.json")
  engine.loadScene("games/duel/scenes/arena_group.json")
  local player, guards
  repeat
    wait()
    player, guards = engine.find("Knight"), engine.findTagged("enemy")
  until not engine.isLoadingScene() and player and player.duelist and #guards == 3 and guards[3].duelist
  player.duelist.fighter.health = 1e6
  local a, b, c = guards[1], guards[2], guards[3]

  local function attacking(guard)
    local move = guard.duelist.performer.move
    return move ~= nil and move.blow ~= nil
  end
  -- Out of the way, and not to be hunted down either
  local function dismiss(guard)
    guard.sightRange, guard.state, guard.lastSeen = 0.1, "patrol", -1000
    guard.position = vec3(15, 0.95, 25)
  end
  dismiss(c)

  -- `a` is staggered on its way in, for longer than its turn lasts; `b` was waiting and comes. Never both.
  player.position = vec3(0, 0.95, 46)
  a.position, b.position = vec3(0, 0.95, 42.5), vec3(3, 0.95, 46)
  a.plan, a.closeSpeed, a.state, a.stateTime = "chop", 0.1, "close", 0
  a.lastSeen, b.lastSeen = a.clock, b.clock
  b.state, b.stateTime, b.circleFor = "duel", 1, 0
  wait(0.1)
  test.eq(a.state, "close")
  test.eq(b.state, "duel", "it waits")
  a.duelist.performer:start("stagger", true)
  a.closeSpeed = 2.6
  local both, came = false, false
  for _ = 1, 150 do
    wait()
    both = both or (attacking(a) and attacking(b))
    came = came or b.state == "close" or attacking(b)
  end
  test.ok(came, "the other one takes the turn")
  test.ok(not both, "never both at once")

  -- Two that hardly wait still take turns
  local order = {}
  a.patience, b.patience, a.comboChance, b.comboChance = 0.1, 0.1, 0, 0
  a.staminaRegen, b.staminaRegen = 1000, 1000
  a.duelist.fighter.stamina.regen, b.duelist.fighter.stamina.regen = 1000, 1000
  local last = {}
  for _ = 1, 600 do
    wait()
    for name, guard in pairs({ a = a, b = b }) do
      if attacking(guard) and not last[name] then
        order[#order + 1] = name
      end
      last[name] = attacking(guard)
    end
  end
  local text = table.concat(order)
  test.ok(#order >= 4, text)
  test.ok(not text:find("aaa") and not text:find("bbb"), "in turns: " .. text)

  -- The floor ends at z = 20: resting next to the edge, it does not back off it
  dismiss(b)
  for _ = 1, 150 do -- its last swing over
    if not a.duelist.performer:busy() then
      break
    end
    wait()
  end
  player.position = vec3(0, 0.95, 23)
  a.position, a.state, a.lastSeen = vec3(0, 0.95, 21.2), "rest", a.clock
  a.duelist.fighter.stamina.regen = 0
  a.duelist.fighter.stamina:lose(1000)
  local farthest = 100
  for _ = 1, 150 do
    wait()
    farthest = math.min(farthest, a.position.z)
  end
  test.eq(a.state, "rest")
  test.ok(farthest > 20.2 and a.position.y > 0.8, "it stays on the floor: " .. farthest)
end)
