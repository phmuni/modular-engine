-- teleport: entity:teleport moves an entity and, while a world streams, holds the game until the areas at the
-- destination are loaded (engine.isTeleporting; the game script's onTeleported)

local DIR = "../tests/fixtures/streaming/"
local heard = {}

function onTeleported(entity)
  heard[#heard + 1] = entity.name
end

test.run(function()
  engine.loadScene(DIR .. "hub.json")
  while engine.isLoadingScene() do
    wait()
  end
  local hero = engine.create("Hero", { position = vec3(0, 0, 0) })
  test.eq(streaming.start(DIR .. "world.json", hero), true)

  test.eq(hero:teleport(vec3(105, 0, 0), { rotation = vec3(0, 180, 0) }), true)
  test.near(hero.position, vec3(105, 0, 0), 1e-4)
  test.near(hero.rotation, vec3(0, 180, 0), 1e-4)
  local frames = 0
  while engine.isTeleporting() and frames < 300 do -- a frame wait still goes on while the game is held
    wait()
    frames = frames + 1
  end
  test.eq(engine.isTeleporting(), false, "the teleport ended")
  test.ok(engine.find("C Floor") ~= nil, "the destination's area is there")
  test.eq(#heard, 1)
  test.eq(heard[1], "Hero")

  -- wait = false: moved at once
  test.eq(hero:teleport(vec3(0, 0, 0), { wait = false }), true)
  test.eq(engine.isTeleporting(), false)
  test.eq(#heard, 2)
end)
