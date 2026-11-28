-- Callbacks handed to the engine from inside a coroutine (time.after, time.every, tween.to, tween.value, ui.onClick)
-- outlive it: they must still run, and not crash, after the coroutine has ended and been collected

test.run(function()
  local log = {}
  for i = 1, 3 do
    local box = engine.create("Box " .. i, { model = "box" }) -- one each: a new tween of a property replaces the last
    engine.run(function()
      time.after(0.2, function() log[#log + 1] = "after" end)
      local every
      every = time.every(0.1, function()
        log[#log + 1] = "every"
        time.cancel(every)
      end)
      tween.value(0, 1, 0.2, "linear", function(v) log.value = v end, function() log[#log + 1] = "value done" end)
      tween.to(box, "position", vec3(0, 1, 0), 0.2, "linear", function() log[#log + 1] = "to done" end)
    end) -- the coroutine ends here, before any of them runs
  end
  collectgarbage("collect")
  collectgarbage("collect")
  wait(0.5)
  local count = {}
  for _, entry in ipairs(log) do count[entry] = (count[entry] or 0) + 1 end
  test.eq(count.after, 3, "time.after from a finished coroutine")
  test.eq(count.every, 3, "time.every from a finished coroutine")
  test.eq(count["value done"], 3, "tween.value's completion")
  test.eq(count["to done"], 3, "tween.to's completion")
  test.eq(log.value, 1, "tween.value's updates")
end)
