-- Bakes the lighting and the cubemaps of the scale test level (tools/scale_level/measure.py --bake runs it on all.json)
function onStart()
  engine.run(function()
    while engine.isLoadingScene() or not engine.find("Boss") or not engine.find("Burg guard 0") or not engine.find("links step 4") do
      wait()
    end
    wait(1)
    print("SCALE baked " .. engine.bakeLighting() .. " lightmaps and volumes")
    wait(0.5)
    print("SCALE baked " .. engine.bakeCubemaps() .. " cubemaps")
    engine.quit()
  end)
end
