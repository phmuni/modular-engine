-- Save slots from Lua: save.useSlot / slot / slots / deleteSlot, slot values, play time, the save ids of scene entities,
-- per-entity saved state, destroyed entities staying gone and save.respawn. Slots live in memory in tests.

local scene = "../tests/fixtures/save_slot_scene.json"

local function load()
  engine.loadScene(scene)
  while engine.isLoadingScene() do wait() end
  wait()
end

local function count(name)
  local n = 0
  for _, e in ipairs(engine.findAll(name)) do
    if e.valid then n = n + 1 end
  end
  return n
end

local function withId(id)
  for _, name in ipairs({ "Chest", "Goblin", "Door", "Key" }) do
    for _, e in ipairs(engine.findAll(name)) do
      if e.saveId == id then return e end
    end
  end
  return nil
end

test.run(function()
  test.eq(save.slot(), nil, "no slot before useSlot")
  test.eq(#save.slots(), 0)
  load()

  local chest = engine.find("Chest")
  test.eq(chest.saveId, "chest001", "the id in the scene file")
  test.eq(chest.respawns, false)
  test.eq(withId("goblin01").respawns, true)
  -- A script's own field called state is still the script's
  chest.state = "closed"
  test.eq(chest.state, "closed")

  test.eq(chest:setSavedState("open", true), false, "no slot yet")

  test.ok(save.useSlot(1))
  test.eq(save.slot(), 1)
  test.ok(chest:setSavedState("open", true))
  test.ok(chest:setSavedState("loot", { "sword" }))
  test.eq(chest:savedState("open"), true)
  test.eq(chest:savedState("loot"), { "sword" })
  test.eq(chest:savedState("missing", "fallback"), "fallback")
  chest:setSavedState("loot", nil)
  test.eq(chest:savedState("loot"), nil, "nil forgets it")

  save.setSlotValue("souls", 1200)
  save.setSlotValue("bonfire", { scene = scene, name = "Firelink" })
  test.eq(save.slotValue("souls"), 1200)
  test.eq(save.slotValue("bonfire").name, "Firelink")
  test.eq(save.slotValue("missing", 0), 0)
  save.setSlotValue("bonfire", nil)
  test.eq(save.slotValue("bonfire"), nil)
  test.eq(save.get("souls"), nil, "slot values are not the game's saved data")

  local before = save.playTime()
  wait(10)
  test.ok(save.playTime() > before, "play time counts while the game runs")

  withId("goblin01"):destroy()
  engine.find("Door"):destroy()
  test.ok(save.write())
  load()
  test.eq(count("Door"), 0, "destroyed stays gone")
  test.eq(count("Key"), 0, "with its child")
  test.eq(count("Goblin"), 2)
  test.eq(engine.find("Chest"):savedState("open"), true, "the state is there after the load")

  save.respawn()
  load()
  test.eq(count("Goblin"), 3, "a bonfire rest brings back what respawns")
  test.eq(count("Door"), 0, "and only that")

  local slots = save.slots()
  test.eq(#slots, 1)
  test.eq(slots[1].slot, 1)
  test.ok(slots[1].savedAt > 0)

  test.ok(save.useSlot(2))
  test.eq(engine.find("Chest"):savedState("open"), nil, "another slot, another playthrough")
  load()
  test.eq(count("Door"), 1)
  test.ok(save.deleteSlot(1))
  test.eq(#save.slots(), 0)
end)
