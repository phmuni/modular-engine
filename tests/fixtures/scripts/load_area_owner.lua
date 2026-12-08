-- Fixture script for tests/lua/scene_model.lua: loads area_b as an entity-owned script area.
function onStart(self)
  engine.loadSceneAdditive("../tests/fixtures/streaming/area_b.json")
end
