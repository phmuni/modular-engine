-- Fixture script for tests/lua/scene_model.lua: calls streaming.load on a listed script area.
function onStart(self)
  streaming.load("../tests/fixtures/streaming/area_b.json")
end
