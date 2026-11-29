-- Simulated input goes through the same path as real SDL events: a key reaches input.pressed, a click reaches a UI
-- button under the cursor.

test.run(function()
  input.bindings("../tests/fixtures/input_fire.json")
  wait()
  test.eq(input.pressed("fire"), false)

  input.simulateKey("Space", true)
  wait() -- the event is read by the next frame
  test.eq(input.pressed("fire"), true, "the simulated key press is an action press")
  test.eq(input.keyPressed("Space"), true)
  test.eq(input.down("fire"), true)
  wait()
  test.eq(input.pressed("fire"), false, "pressed lasts a frame")
  test.eq(input.down("fire"), true, "held until released")
  input.simulateKey("Space", false)
  wait()
  test.eq(input.down("fire"), false)
  test.eq(input.keyReleased("Space"), true)

  test.expectError("input.simulateKey")
  input.simulateKey("No Such Key", true)

  -- The mouse: moves, then a click on a button that fills the window
  test.ok(ui.load("../tests/fixtures/ui/click_target.rml"))
  local clicks = 0
  test.ok(ui.onClick("target", function() clicks = clicks + 1 end))
  wait(0.1)
  input.simulateMouseMove(120, 80)
  wait()
  local mx, my = input.mouse()
  test.near(mx, 120, 0.5, "the cursor moved")
  test.near(my, 80, 0.5)
  test.eq(clicks, 0)
  input.simulateMouseButton(1, true)
  wait()
  test.eq(clicks, 0, "a click is the press and the release")
  input.simulateMouseButton(1, false)
  wait()
  wait()
  test.eq(clicks, 1, "the simulated click reached the button")
  input.simulateMouseButton() -- a press with the defaults: left button down
  wait()
  test.eq(input.mouseDown(1), false, "the button under the cursor took the press, not the game")
  input.simulateMouseButton(1, false)
  wait()
  test.eq(clicks, 2)
end)
