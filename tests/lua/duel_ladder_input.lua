-- The ladder of the duel's arena (scripts/world/ladder.lua): the player goes up and down it with the keys, a blow knocks
-- them off, and the guard comes after them.

-- Started from the repository or from bin/
local Arena = assert(loadfile("tests/fixtures/duel_arena.lua") or loadfile("../tests/fixtures/duel_arena.lua"))()
local waitFor, tap = Arena.waitFor, Arena.tap

test.run(function()
  local player, guard = Arena.load()
  local ladder, body = engine.find("Ladder"), player.duelist
  local model = body.model
  camera.unlock()
  guard:teleport(vec3(-15, 0.95, 30))
  guard.sightRange = 0
  guard.lastSeen = -1000

  local function atFoot()
    player:teleport(ladder.position + vec3(-0.5, 0.95, 0), { rotation = vec3(0, -90, 0) })
    wait(0.2)
  end

  atFoot()
  test.eq(player.hud.prompt, "E   Climb")
  tap("E")
  waitFor(function() return model.animationState == "climb" end, 1, "it to take the rungs")
  test.eq(player:navLink(), ladder)
  input.simulateKey("W", true)
  waitFor(function() return player:climbing().height > 1.5 end, 3, "it to be halfway")
  test.near(player.position.x, ladder.position.x, 0.02)
  test.near(player:climbing().speed, player.climbSpeed, 0.05)
  input.simulateMouseButton(1, true)
  wait(0.1)
  input.simulateMouseButton(1, false)
  test.ok(not body.performer:busy(), "no sword on a ladder")
  local lap = player:climbing().height / 0.4
  test.near(model:param("climb"), lap, 0.1)
  waitFor(function() return model.animationState == "locomotion" end, 4, "it to walk over the edge")
  waitFor(function() return not player:climbing() end, 2, "it to be up")
  input.simulateKey("W", false)
  wait(0.4)
  test.near(player.position.y, 3.95, 0.1)
  test.ok(player.onGround)

  -- Down again, and a drop from the middle
  test.eq(player.hud.prompt, "E   Climb down")
  tap("E")
  waitFor(function() return model.animationState == "climb" end, 2, "it to be on the ladder")
  input.simulateKey("S", true)
  waitFor(function() return player:climbing().height < 1.6 end, 4, "it to come down")
  input.simulateKey("S", false)
  tap("Space")
  waitFor(function() return player.onGround end, 2, "it to land")
  test.eq(player:climbing(), nil)
  test.near(player.position.y, 0.95, 0.1)

  -- A blow that staggers it takes it off
  atFoot()
  tap("E")
  input.simulateKey("W", true)
  waitFor(function() return player:climbing() and player:climbing().height > 1 end, 3, "it to be up there")
  input.simulateKey("W", false)
  body:receive({ damage = 5, poise = 100, stamina = 0 }, guard)
  test.eq(player:climbing(), nil)
  waitFor(function() return not body.performer:busy() and player.onGround end, 3, "it to stand again")

  -- The guard goes up after whoever is up there
  player:teleport(vec3(13, 3.95, 49.5))
  guard:teleport(vec3(4, 0.95, 48))
  guard.sightRange = 40
  guard.loseTime = 60
  guard.lastSeen = guard.clock
  guard.state = "chase"
  waitFor(function() return guard.duelist.model.animationState == "climb" end, 8, "the guard to climb")
  test.eq(guard:navLink(), ladder)
  waitFor(function() return guard.position.y > 3.8 and not guard:navLink() end, 6, "the guard to be up")
end)
