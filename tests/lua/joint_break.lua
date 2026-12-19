-- Breaking joints and the configurable joint from a script: breakForce, onJointBroken, isJointBroken, setJoint building
-- a broken joint again, and setJoint{type = "configurable"} with its axis modes

local SCRIPT = "../tests/fixtures/joint_break_listener.lua"

test.run(function()
  -- 10 kg hanging from the world: about 98 N on the joint. One holds it, the other is too weak
  local strong = engine.create("Strong", { model = "box", position = vec3(0, 5, 0), body = "dynamic", mass = 10, script = SCRIPT })
  local weak = engine.create("Weak", { model = "box", position = vec3(5, 5, 0), body = "dynamic", mass = 10, script = SCRIPT })
  strong:setJoint{ type = "fixed", breakForce = 300 }
  weak:setJoint{ type = "fixed", breakForce = 40 }
  wait(0.5)
  test.eq(strong.breaks, 0, "the strong joint holds")
  test.ok(not strong:isJointBroken(), "and is not broken")
  test.near(strong.position.y, 5, 0.01, "so the box stays")
  test.eq(weak.breaks, 1, "the weak one broke, once")
  test.ok(weak.lastForce > 40, "past its break force: " .. tostring(weak.lastForce))
  test.ok(weak:isJointBroken(), "it says it is broken")
  test.ok(weak.position.y < 4, "and its box fell")

  -- Set again (unbreakable now): built again where the box is, and it holds
  weak:setJoint{ type = "fixed" }
  wait(0.3)
  test.ok(not weak:isJointBroken(), "built again")
  local y = weak.position.y
  wait(0.3)
  test.near(weak.position.y, y, 0.01, "and holding")

  -- A ball joint: the bar hangs and swings about its top, which stays put
  local bar = engine.create("Bar", { model = "box", position = vec3(10, 5, 0), scale = vec3(0.2, 2, 0.2), body = "dynamic", mass = 5 })
  bar:setJoint{ type = "configurable", anchor = vec3(0, 0.5, 0) }
  bar.velocity = vec3(3, 0, 2)
  wait(0.4)
  test.near((bar.position - vec3(10, 6, 0)):length(), 1, 0.03, "the middle stays 1 from the pivot at its top")
  test.ok(math.abs(bar.rotation.x) + math.abs(bar.rotation.z) > 5, "and the bar swings")

  -- Wrong axis modes are errors
  local ok, err = pcall(function() bar:setJoint{ type = "configurable", linear = { "locked", "wobbly" } } end)
  test.ok(not ok and tostring(err):find("limited"), "an unknown axis mode is an error that names the choices")
  ok, err = pcall(function() bar:setJoint{ type = "configurable", angular = { "free", 1 } } end)
  test.ok(not ok and tostring(err):find("locked"), "a mode that is not a string is an error too")

  -- Steering the motor of a broken joint leaves it broken
  local door = engine.create("Door", { model = "box", position = vec3(20, 5, 0), body = "dynamic", mass = 10, script = SCRIPT })
  door:setJoint{ type = "hinge", axis = vec3(1, 0, 0), anchor = vec3(-0.5, 0, 0), breakTorque = 10 } -- the weight twists it off its axis
  wait(0.3)
  test.eq(door.breaks, 1, "the weak hinge broke under its weight (about 49 N*m)")
  door:setJointMotorSpeed(30)
  wait(0.2)
  test.ok(door:isJointBroken(), "steering its motor does not build it again")
end)
