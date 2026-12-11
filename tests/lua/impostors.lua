-- impostors: far detailed models drawn as pictures; on by default, and switched off and on between frames. And how far
-- the camera sees.

test.run(function()
  test.eq(engine.impostors(), true, "on by default")
  for i = 1, 30 do
    engine.create("Ball" .. i, { model = "sphere", position = vec3(i - 15, 0, -40) })
  end
  for i = 1, 5 do wait() end
  engine.setImpostors(false)
  test.eq(engine.impostors(), false)
  wait()
  engine.setImpostors(true)
  test.eq(engine.impostors(), true)
  wait()

  test.eq(camera.viewDistance(), 100)
  camera.setViewDistance(400)
  test.eq(camera.viewDistance(), 400)
  camera.setViewDistance(0)
  test.eq(camera.viewDistance(), 400, "nonsense is ignored")
  test.eq(camera.shadowDistance(), 80)
  camera.setShadowDistance(300)
  camera.setShadowDistance(-1)
  test.eq(camera.shadowDistance(), 300)
end)
