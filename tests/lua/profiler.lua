-- profiler: engine.setProfiling / profiling / profile() from a script: rows in tree order with names, depth, CPU times
-- and GPU times (absent where there are none).

test.run(function()
  test.eq(engine.profiling(), false, "off by default")
  test.eq(#engine.profile(), 0, "nothing recorded while off")

  engine.setProfiling(true)
  test.eq(engine.profiling(), true)
  for _ = 1, 20 do
    wait()
  end

  local rows = engine.profile()
  test.ok(#rows > 10, "a row per stage")
  test.eq(rows[1].name, "frame")
  test.eq(rows[1].depth, 0)
  test.eq(rows[1].path, "frame")
  test.ok(rows[1].cpuMs > 0, "the frame took time")
  test.ok(rows[1].cpuMax >= rows[1].cpuMs, "the worst is not below the average")

  local byPath = {}
  for _, row in ipairs(rows) do
    byPath[row.path] = row
    test.eq(type(row.name), "string")
    test.ok(row.depth >= 0)
    test.eq(row.gpuMs == nil, row.gpuMax == nil, "both GPU fields or neither")
  end
  test.ok(byPath["frame/update"] ~= nil, "update")
  test.ok(byPath["frame/update/scripts"] ~= nil, "scripts")
  test.ok(byPath["frame/render/scene/opaque"] ~= nil, "opaque")
  test.ok(byPath["frame/swap"] ~= nil, "swap")
  test.eq(byPath["frame/update/scripts"].depth, 2)
  test.ok(byPath["frame/update/scripts"].cpuMs >= 0)

  engine.setToggle("showProfiler", true)
  test.eq(engine.isToggled("showProfiler"), true)
  engine.setToggle("showProfiler", false)

  engine.setProfiling(false)
  test.eq(engine.profiling(), false)
end)
