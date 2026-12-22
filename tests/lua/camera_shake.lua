-- camera.shake from Lua: the camera itself stays where it is, and what the call takes. What is seen is checked in C++
-- (tests/cpp/cameraShakeTests.cpp).

test.run(function()
  camera.lookAt(vec3(0, 0, 10), vec3(0, 0, 0))
  wait()
  local position, forward = camera.position(), camera.forward()
  camera.shake(3)
  camera.shake(2, 0.5)
  camera.shake(1, 0.5, 20)
  for _ = 1, 5 do
    wait()
    test.near(camera.position(), position, 1e-4)
    test.near(camera.forward(), forward, 1e-4)
  end
  camera.stopShake()
  test.ok(not pcall(camera.shake, "much"), "degrees are a number")
end)
