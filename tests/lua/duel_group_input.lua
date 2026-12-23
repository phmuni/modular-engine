-- Three guards of the duel against a player that only stands there: one attacks at a time, each gets its turn, those that
-- wait keep out of one another, and one that dies in its turn does not hold the others up

test.run(function()
  engine.loadGameLayer("games/duel/game.json")
  engine.loadScene("games/duel/scenes/arena_group.json")
  local player, guards
  repeat
    wait()
    player, guards = engine.find("Knight"), engine.findTagged("enemy")
  until not engine.isLoadingScene() and player and player.duelist and #guards == 3 and guards[3].duelist
  player.duelist.fighter.health = 1e6

  local swings, last, close, frames = { 0, 0, 0 }, {}, 0, 0
  -- `seconds` of the fight; the most that attacked in the same frame
  local function fight(seconds)
    local most = 0
    for _ = 1, seconds * 60 do
      wait()
      local attacking = 0
      for i, guard in ipairs(guards) do
        local move = guard.duelist.performer.move
        if move and move.blow then
          attacking = attacking + 1
          if last[i] ~= move then
            swings[i] = swings[i] + 1
          end
        end
        last[i] = move
        for j = i + 1, #guards do
          frames = frames + 1
          if guard:distanceTo(guards[j]) < 0.75 then
            close = close + 1
          end
        end
      end
      most = math.max(most, attacking)
    end
    return most
  end

  test.eq(fight(12), 1, "one at a time")
  for i = 1, 3 do
    test.ok(swings[i] > 0, "guard " .. i .. " got its turn")
  end
  test.ok(close / frames < 0.1, "they keep apart: " .. close / frames)

  -- The one whose turn it is dies in the middle of it
  local attacker
  for _ = 1, 180 do
    wait()
    for i, guard in ipairs(guards) do
      if guard.duelist.performer.move and guard.duelist.performer.move.blow then
        attacker = i
      end
    end
    if attacker then
      break
    end
  end
  if test.ok(attacker, "someone attacks") then
    guards[attacker].duelist:receive({ damage = 1e5 }, player)
    swings = { 0, 0, 0 }
    fight(3)
    test.eq(swings[attacker], 0)
    test.ok(swings[1] + swings[2] + swings[3] > 0, "the others go on")
  end

  -- The player dies and returns: all of them are back, whole, and it starts over
  player.respawnTime = 0.3
  player.duelist:receive({ damage = 1e7 }, guards[1])
  wait(1)
  test.ok(not player.dead)
  for _, guard in ipairs(guards) do
    test.eq(guard.duelist.fighter.health, guard.duelist.fighter.maxHealth)
  end
end)
