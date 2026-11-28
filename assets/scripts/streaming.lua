-- Starts streaming the demo world (assets/worlds/demo.json): the knight is the focus, so the areas along the path load
-- as it nears them and unload behind it. This scene is the hub; the areas are scenes/streaming/area_*.json.

function onStart(self)
  streaming.start("worlds/demo.json", engine.find("Knight"))
end
