-- Lua behavior test: script areas (streaming.load/unload + ScriptOwnership), D2 refusal on distance areas,
-- and fix 5 (loadSceneAdditive dynamic script area survives streaming restart on setActiveScene).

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

    -- 1. loadSceneAdditive shows up as a `script` area in streaming.areas()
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

    -- 2. Fix 5: loadSceneAdditive from an entity script, then streaming.start + setActiveScene:
    --    destroying the entity still unloads the area.
    local holder = engine.create("AreaHolder", { script = "../tests/fixtures/scripts/load_area_owner.lua" })
    for _ = 1, 60 do
      if engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") ~= nil, "entity script loaded area_b")
    -- Start streaming a world (which restarts StreamingSystem) and add + switch active scene
    test.eq(streaming.start(DIR .. "world_close.json"), true)
    -- D2: streaming.load/unload on a `distance` area returns false
    test.eq(streaming.load(DIR .. "close_a.json"), false, "streaming.load refuses distance area")
    test.eq(streaming.unload(DIR .. "close_a.json"), false, "streaming.unload refuses distance area")

    -- Destroying the entity still unloads its dynamic script area even after streaming restarted
    holder:destroy()
    for _ = 1, 30 do
      if not engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") == nil, "destroying owning entity unloads its script area after streaming restart")

    -- 3. streaming.load from game script stays until streaming.unload or scene switch
    engine.loadScene(DIR .. "hub.json")
    while engine.isLoadingScene() do wait() end
    engine.loadSceneAdditive(DIR .. "area_a.json")
    for _ = 1, 60 do
      if engine.find("A Floor") then break end
      wait()
    end
    test.ok(engine.find("A Floor") ~= nil, "game-script additive area stays loaded")
    -- Scene switch drops it
    engine.loadScene(DIR .. "hub.json")
    while engine.isLoadingScene() do wait() end
    test.ok(engine.find("A Floor") == nil, "scene switch drops game-script area")

    -- 4. streaming.load from an entity script on a listed `script` area unloads when entity is destroyed
    local scenePath = "../tests/fixtures/streaming/script_area_scene.json"
    engine.loadScene(scenePath)
    while engine.isLoadingScene() do wait() end
    local scriptHolder = engine.create("ScriptAreaHolder", { script = "../tests/fixtures/scripts/streaming_load_owner.lua" })
    for _ = 1, 60 do
      if engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") ~= nil, "entity script loaded listed script area via streaming.load")
    scriptHolder:destroy()
    for _ = 1, 30 do
      if not engine.find("B Floor") then break end
      wait()
    end
    test.ok(engine.find("B Floor") == nil, "destroying owning entity unloads streaming.load script area")

    test.done()
  end)
end
