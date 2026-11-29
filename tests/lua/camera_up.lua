-- camera.lookAt with an up vector: the view rolls around the line of sight; without it the view is level again

test.run(function()
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0))
  test.near(camera.up(), vec3(0, 1, 0), 0.001, "level by default")

  -- Banked 30 degrees to one side: the top of the screen points up and sideways
  local roll = math.rad(30)
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0), vec3(math.sin(roll), math.cos(roll), 0))
  test.near(camera.up(), vec3(math.sin(roll), math.cos(roll), 0), 0.001, "the camera is rolled")
  test.near(camera.forward(), vec3(0, 0, -1), 0.001, "the line of sight is the same")
  test.near(camera.position(), vec3(0, 2, 10), 0.001)

  -- An up that is not across the view counts only by its part across it
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0), vec3(1, 1, 5))
  local up = camera.up()
  test.near(up:dot(camera.forward()), 0, 0.001, "up is across the view")
  test.near(up, vec3(1, 1, 0):normalized(), 0.001)

  -- Along the view, or nothing: the world's up
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0), vec3(0, 0, -1))
  test.near(camera.up(), vec3(0, 1, 0), 0.001, "an up along the view is no up at all")
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0), vec3(0, 0, 0))
  test.near(camera.up(), vec3(0, 1, 0), 0.001)

  -- Upside down
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0), vec3(0, -1, 0))
  test.near(camera.up(), vec3(0, -1, 0), 0.001)

  -- A lookAt without it straightens the view
  camera.lookAt(vec3(0, 2, 10), vec3(0, 2, 0))
  test.near(camera.up(), vec3(0, 1, 0), 0.001, "straight again")
  wait()
  test.near(camera.up(), vec3(0, 1, 0), 0.001)
end)
