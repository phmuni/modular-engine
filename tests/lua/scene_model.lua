-- Lua behavior test: script areas (streaming.load/unload + ScriptOwnership) and loadSceneAdditive as script area.

local DIR = "../tests/fixtures/streaming/"

local function findArea(suffix)
  for _, area in ipairs(streaming.areas()) do
    if area.scene:sub(-#suffix) == suffix then return area end
  end
  return nil
end

function onStart()
  engine.run(function()
    engine.loadScene(DIR .. "hub.json")
    while engine.isLoadingScene() do wait() end

    -- loadSceneAdditive shows up as a `script` area in streaming.areas()
    engine.loadSceneAdditive(DIR .. "area_a.json")
    for _ = 1, 60 do
      if engine.find("A Floor") then break end
      wait()
    end
    test.ok(engine.find("A Floor") ~= nil, "area_a loaded via loadSceneAdditive")
    local area = findArea("area_a.json")
    test.ok(area ~= nil, "loadSceneAdditive shows up in streaming.areas()")
    test.eq(area.load, "script", "loadSceneAdditive area has load = 'script'")
    test.eq(area.state, "loaded")

    -- streaming.unload unloads it
    test.eq(streaming.unload(DIR .. "area_a.json"), true)
    for _ = 1, 30 do
      if not engine.find("A Floor") then break end
      wait()
    end
    test.ok(engine.find("A Floor") == nil, "area_a unloaded")

    -- Entity script ownership: an entity loading an additive area owns it; destroying the entity unloads it
    local holder = engine.create("AreaHolder", { script = "../tests/fixtures/scripts/load_area_owner.lua" })
    for _ = 1, 60 do
      if engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") ~= nil, "entity script loaded area_b")
    local b = findArea("area_b.json")
    test.ok(b ~= nil and b.load == "script", "entity-loaded area_b is a script area")

    holder:destroy()
    for _ = 1, 30 do
      if not engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") == nil, "destroying owning entity unloads its script area")

    test.done()
  end)
end
