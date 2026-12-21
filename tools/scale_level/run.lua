-- Plays the scale test level by itself: the knight runs the loop burg > catacombs > cathedral > bridge > burg at a
-- steady pace, stopping to fight in three places, and every frame's time is written to $SCALE_OUT as CSV
-- (tools/scale_level/measure.py runs this and reads it). With $SCALE_PROFILE set ("cpu" or "gpu"), the profiler's
-- averages are sampled twice a second instead, into $SCALE_OUT too, and shortly after an area loads or unloads, each
-- stage's worst recent frame (a frame's own time stops at 250 ms, where the engine caps it; the profiler's does not).
-- $SCALE_RENDER is the render scale, $SCALE_TWEAK Lua to run first (a setting to compare).

local STEPS = { -- x, z, the part of the level the way there counts as, seconds to stand and fight there
  { 0, 8, "burg" }, { 0, 6, "burg fight", 4 }, { 0, 0, "burg" }, { 60, 0, "burg" }, { 90, 0, "stairs down" },
  { 120, 0, "catacombs" }, { 120, 20, "catacombs" }, { 140, 20, "catacombs" }, { 140, 22, "catacombs fight", 3 },
  { 140, 50, "catacombs" }, { 140, 79, "stairs up" }, { 140, 154, "cathedral" }, { 140, 155, "boss fight", 5 },
  { 140, 92, "cathedral" }, { 111, 92, "cathedral" }, { 111, 100.5, "cathedral" }, { 100, 100, "cathedral" },
  { 30, 100, "bridge" }, { 30, 50, "bridge" }, { 0, 50, "burg again" },
}
local SPEED = tonumber(os.getenv("SCALE_SPEED") or 9)

local out = assert(io.open(os.getenv("SCALE_OUT"), "w"))
local profile = os.getenv("SCALE_PROFILE")
local knight, step, frame, running, still, last = nil, 1, 0, false, 0, nil
local direction = vec3(0, 0, -1)
local finished = false -- the file is closed
local spikes = {} -- frames at which to write the stages' worst times, and what happened
local fought, sampled, swung, walking = 0, 0, 0, false

local function walk(on)
  if on ~= walking then
    input.simulateKey("W", on)
    walking = on
  end
end

local function spike(what)
  if profile and running then
    table.insert(spikes, { frame + 20, what })
  end
end

function onAreaLoaded(scene)
  spike("load " .. scene:match("([%w_]+)%.json"))
  if finished then
    return
  end
  out:write(string.format("event,%d,loaded %s\n", frame, scene:match("([%w_]+)%.json")))
end
function onAreaUnloaded(scene)
  spike("unload " .. scene:match("([%w_]+)%.json"))
  if finished then
    return
  end
  out:write(string.format("event,%d,unloaded %s\n", frame, scene:match("([%w_]+)%.json")))
end

local function finish()
  finished = true
  out:close()
  print("SCALE done")
  engine.quit()
end

function onStart()
  engine.run(function()
    while engine.isLoadingScene() or not engine.find("Burg guard 0") or not engine.find("links step 4") do
      wait()
    end
    wait(2) -- textures sharpen, the navigation map is made
    knight = engine.find("Knight")
    knight.runSpeed, knight.maxHealth, knight.health = SPEED, 1e9, 1e9
    engine.setRenderScale(tonumber(os.getenv("SCALE_RENDER") or 1))
    assert(load(os.getenv("SCALE_TWEAK") or ""))()
    wait(0.5)
    local width, height = engine.renderResolution()
    out:write(string.format("resolution,%d,%d\n", width, height))
    if profile then
      engine.setProfiling(true, profile == "gpu")
    end
    print("SCALE segment " .. STEPS[1][3])
    running = true
  end)
end

function onUpdate(dt)
  if not running then
    return
  end
  local target = STEPS[step]
  local position = knight.position
  frame = frame + 1
  if not profile then
    out:write(string.format("frame,%d,%s,%.4f,%.1f,%.1f\n", frame, target[3], dt * 1000, position.x, position.z))
  else
    if spikes[1] and frame >= spikes[1][1] then
      for _, entry in ipairs(engine.profile()) do
        out:write(string.format("spike,%s,%s,%.3f\n", spikes[1][2] .. " at frame " .. spikes[1][1] - 20, entry.path, entry.cpuMax))
      end
      table.remove(spikes, 1)
    end
    sampled = sampled + dt
    if sampled > 0.5 then
      sampled = 0
      for _, entry in ipairs(engine.profile()) do
        out:write(string.format("profile,%s,%s,%.4f,%.4f\n", target[3], entry.path, entry.cpuMs, entry.gpuMs or -1))
      end
    end
  end

  local way = vec3(target[1] - position.x, 0, target[2] - position.z)
  if fought > 0 or (target[4] and way:length() < 2.5) then
    -- Stands and swings, looking around
    walk(false)
    fought = fought + dt
    swung = swung + dt
    local turn = 0.6 * dt
    direction = vec3(direction.x * math.cos(turn) - direction.z * math.sin(turn), 0,
                     direction.x * math.sin(turn) + direction.z * math.cos(turn))
    if swung > 0.8 then
      swung = 0
      input.simulateMouseButton(1, true)
    elseif swung > 0.4 then
      input.simulateMouseButton(1, false)
    end
  else
    walk(true)
    if way:length() > 0.01 then
      local wanted = way:normalized()
      local mixed = direction + (wanted - direction) * math.min(1, 8 * dt)
      direction = mixed:length() > 0.05 and mixed:normalized() or wanted
    end
    -- Held up by a body in the way: put past it, and said, so that a run always ends
    still = (last and (position - last):length() < 0.5 * dt) and still + dt or 0
    if still > 1.5 then
      still = 0
      out:write(string.format("event,%d,stuck near %.0f %.0f\n", frame, position.x, position.z))
      knight.position = position + direction * 2 + vec3(0, 0.3, 0)
    end
  end
  last = position
  camera.lookAt(position - direction * 4.5 + vec3(0, 1.8, 0), position + vec3(0, 0.6, 0) + direction * 2)

  if (target[4] and fought > target[4]) or (not target[4] and way:length() < 1.0) then
    fought = 0
    input.simulateMouseButton(1, false)
    step = step + 1
    if step > #STEPS then
      running = false
      finish()
    elseif STEPS[step][3] ~= target[3] then
      print("SCALE segment " .. STEPS[step][3])
    end
  end
end
