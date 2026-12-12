-- Spring bones from Lua: entity:setSpringBones{ chains, colliders, weight }, removeSpringBones, resetSpringBones,
-- has("SpringBones"), engine.create{ springBones = ... } and clear errors on wrong field types.

local MODEL = "models/banner/banner.glb"

test.run(function()
  -- engine.create with springBones
  local banner = engine.create("Banner", {
    model = MODEL,
    position = vec3(0, 3, 0),
    springBones = {
      chains = {
        { root = "banner_root", stiffness = 1.2, drag = 0.35, gravity = vec3(0, -1, 0), radius = 0.03, enabled = true },
      },
      colliders = {
        { bone = "banner_root", offset = vec3(0, -0.5, 0.2), tail = vec3(0, -0.5, 0.2), radius = 0.2 },
      },
      weight = 1.0,
    },
  })
  test.eq(banner:has("SpringBones"), true, "engine.create{ springBones = ... } adds the component")
  test.eq(banner:has("Animator"), true, "setSpringBones adds an Animator so rest pose simulates")

  wait(0.2)
  banner:resetSpringBones()
  wait(0.05)

  -- Updating and removing on another entity
  local other = engine.create("Other", { model = MODEL, position = vec3(2, 3, 0) })
  test.eq(other:has("SpringBones"), false)
  other:setSpringBones({
    chains = { { root = "banner_root", stiffness = 0.5 } },
    weight = 0.8,
  })
  test.eq(other:has("SpringBones"), true)
  other:resetSpringBones()
  other:removeSpringBones()
  test.eq(other:has("SpringBones"), false, "removed")
  other:removeSpringBones()
  test.eq(other:has("SpringBones"), false, "removing twice is harmless")

  -- Wrong types produce Lua errors naming the field
  local ok1, err1 = pcall(function()
    other:setSpringBones({ weight = "heavy" })
  end)
  test.eq(ok1, false, "string weight is an error")
  test.ok(tostring(err1):find("weight", 1, true), "error names weight: " .. tostring(err1))

  local ok2, err2 = pcall(function()
    other:setSpringBones({ chains = 123 })
  end)
  test.eq(ok2, false, "number chains is an error")
  test.ok(tostring(err2):find("chains", 1, true), "error names chains: " .. tostring(err2))

  local ok3, err3 = pcall(function()
    other:setSpringBones({ chains = { { root = "banner_root", stiffness = "stiff" } } })
  end)
  test.eq(ok3, false, "string stiffness is an error")
  test.ok(tostring(err3):find("stiffness", 1, true), "error names stiffness: " .. tostring(err3))

  local ok4, err4 = pcall(function()
    other:setSpringBones({ chains = { { root = "banner_root", gravity = 9.8 } } })
  end)
  test.eq(ok4, false, "number gravity is an error")
  test.ok(tostring(err4):find("gravity", 1, true), "error names gravity: " .. tostring(err4))

  local ok5, err5 = pcall(function()
    engine.create("Bad", { model = MODEL, springBones = 42 })
  end)
  test.eq(ok5, false, "non-table springBones in engine.create is an error")
  test.ok(tostring(err5):find("springBones", 1, true), "error names springBones: " .. tostring(err5))
end)
