-- streaming: a world file of areas that load when the focus nears them and unload when it leaves
-- (streaming.start, stop, isActive, setFocus, areas, error; engine.sceneBounds; the game script's onAreaLoaded and
-- onAreaUnloaded)

local DIR = "../tests/fixtures/streaming/"
local loaded, unloaded = {}, {}

function onAreaLoaded(scene)
  loaded[#loaded + 1] = scene
end

function onAreaUnloaded(scene)
  unloaded[#unloaded + 1] = scene
end

local function state(name)
  for _, area in ipairs(streaming.areas()) do
    if area.scene:find(name, 1, true) then
      return area.state
    end
  end
end

local function waitFor(name, wanted)
  for _ = 1, 200 do
    if state(name) == wanted then
      return true
    end
    wait()
  end
  test.eq(state(name), wanted, name .. " to be " .. wanted)
  return false
end

test.run(function()
  engine.loadScene(DIR .. "hub.json")
  while engine.isLoadingScene() do
    wait()
  end
  local focus = engine.create("Focus", { position = vec3(0, 0, 0) })

  test.eq(streaming.isActive(), false)
  test.eq(#streaming.areas(), 0, "no areas before it starts")

  -- Bad files are refused with the reason, and nothing starts
  test.eq(streaming.start(DIR .. "nowhere.json"), false)
  test.ok(streaming.error():find("could not open", 1, true), "the error says why: " .. streaming.error())
  test.eq(streaming.isActive(), false)

  test.eq(streaming.start(DIR .. "world.json", focus), true)
  test.eq(streaming.error(), "")
  test.eq(streaming.isActive(), true)
  local areas = streaming.areas()
  test.eq(#areas, 3)
  test.eq(areas[1].scene, DIR .. "area_a.json", "the scene as the world file spells it")
  test.eq(areas[1].state, "unloaded")
  test.near(areas[1].distance, 20, 0.01)
  test.near(areas[1].loadDistance, 15, 0.001)
  test.near(areas[1].unloadDistance, 25, 0.001)
  test.near(areas[1].min, vec3(20, -1, -5), 0.001)
  test.near(areas[1].max, vec3(30, 3, 5), 0.001)

  -- Near: it loads, and the callback comes with its entities in place
  focus.position = vec3(10, 0, 0)
  if waitFor("area_a", "loaded") then
    test.ok(engine.find("A Floor") ~= nil, "the area's entities are there")
    test.eq(loaded, { DIR .. "area_a.json" }, "onAreaLoaded once")
    test.eq(state("area_b"), "unloaded")
    test.eq(engine.isLoadingScene(), false, "streaming shows no loading screen")
  end

  local bounds = engine.sceneBounds(DIR .. "area_a.json")
  test.ok(bounds ~= nil, "the bounds of an open scene")
  test.near(bounds.min, vec3(20, -1, -5), 0.01)
  test.near(bounds.max, vec3(30, 3, 5), 0.01)
  test.eq(engine.sceneBounds(DIR .. "area_c.json"), nil, "not open: no bounds")

  -- Far: it unloads
  focus.position = vec3(-30, 0, 0)
  if waitFor("area_a", "unloaded") then
    test.eq(engine.find("A Floor"), nil, "the area's entities are gone")
    test.eq(unloaded, { DIR .. "area_a.json" }, "onAreaUnloaded once")
  end

  -- The focus can change: the camera (nil) is at the hub, 20 from A's box
  streaming.setFocus(nil)
  wait(0.3)
  test.eq(state("area_a"), "unloaded")
  streaming.setFocus(focus)

  -- Stop keeps what is loaded
  focus.position = vec3(10, 0, 0)
  waitFor("area_a", "loaded")
  streaming.stop()
  test.eq(streaming.isActive(), false)
  test.eq(#streaming.areas(), 0)
  focus.position = vec3(-300, 0, 0)
  wait(0.3)
  test.ok(engine.find("A Floor") ~= nil, "a stopped world leaves its areas open")
end)
