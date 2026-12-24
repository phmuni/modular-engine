// The markers of what has no model to click in the view (editor/viewportMarkers.h): who has one, where and which. The
// clicks and drags are the docked_editor_marker_* tests.

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/skybox.h"
#include "describe.h"
#include "editor/viewportMarkers.h"
#include "engine/engine.h"
#include "testing.h"
#include <algorithm>

namespace {
std::vector<ViewportMarker> of(Engine &engine, Entity entity) {
  std::vector<ViewportMarker> found = viewportMarkers(engine.getComponentManager(), nullptr);
  found.erase(std::remove_if(found.begin(), found.end(), [&](const ViewportMarker &m) { return m.entity != entity; }),
              found.end());
  return found;
}
} // namespace

TEST_CASE(markers_are_of_what_has_no_model) {
  ComponentManager &components = engine.getComponentManager();
  const auto kindOf = [&](const GameEntity &entity) {
    const std::vector<ViewportMarker> found = of(engine, entity.id());
    CHECK_EQ(found.size(), size_t(1));
    return found.empty() ? MarkerKind::Empty : found.front().kind;
  };
  GameEntity spawn = engine.create("Spawn", Desc().at(1, 2, 3));
  CHECK(kindOf(spawn) == MarkerKind::Empty);
  CHECK_NEAR(of(engine, spawn.id()).front().at, glm::vec3(1, 2, 3), 1e-5f);

  GameEntity lamp = engine.create("Lamp", Desc().at(0, 1, 0));
  Light light = Light::point();
  light.position = glm::vec3(0, 2, 0);
  components.addInPlace<Light>(lamp.id(), light);
  CHECK(kindOf(lamp) == MarkerKind::PointLight);
  CHECK_NEAR(of(engine, lamp.id()).front().at, glm::vec3(0, 3, 0), 1e-5f); // where it shines from
  CHECK(of(engine, lamp.id()).front().handle == OffsetHandle::None);       // the entity is what moves
  components.get<Light>(lamp.id()).type = LightType::Directional;
  CHECK(kindOf(lamp) == MarkerKind::Sun);
  CHECK_NEAR(of(engine, lamp.id()).front().at, glm::vec3(0, 1, 0), 1e-5f);

  GameEntity radio = engine.create("Radio", Desc()), hall = engine.create("Hall", Desc());
  components.addInPlace<AudioSource>(radio.id());
  components.addInPlace<ReverbZone>(hall.id());
  CHECK(kindOf(radio) == MarkerKind::Sound);
  CHECK(kindOf(hall) == MarkerKind::ReverbZone);

  // A click on a model gets it, or the parents of it: none
  GameEntity box = engine.create("Box", Desc("box")), holder = engine.create("Holder", Desc());
  box.setParent(holder);
  CHECK(of(engine, box.id()).empty());
  CHECK(of(engine, holder.id()).empty());
  GameEntity below = engine.create("Below", Desc());
  below.setParent(box);
  CHECK(kindOf(below) == MarkerKind::Empty); // under a model, not above one

  components.addInPlace<Hidden>(spawn.id());
  CHECK(of(engine, spawn.id()).empty());
  GameEntity sky = engine.create("Sky", Desc());
  components.addInPlace<Skybox>(sky.id());
  CHECK(of(engine, sky.id()).empty()); // it is nowhere
}

TEST_CASE(markers_of_components_kept_off_their_model) {
  ComponentManager &components = engine.getComponentManager();
  GameEntity box = engine.create("Box", Desc("box").at(1, 0, 0));
  const Entity id = box.id();
  components.addInPlace<Light>(id, Light::point());
  components.addInPlace<ParticleEmitter>(id);
  CHECK(of(engine, id).empty()); // in the model's own place
  components.get<Light>(id).position = glm::vec3(0, 2, 0);
  components.get<ParticleEmitter>(id).offset = glm::vec3(0, 0, 3);
  const std::vector<ViewportMarker> found = of(engine, id);
  CHECK_EQ(found.size(), size_t(2));
  if (found.size() != 2)
    return;
  CHECK(found[0].handle == OffsetHandle::LightOffset);
  CHECK_NEAR(found[0].at, glm::vec3(1, 2, 0), 1e-5f);
  CHECK(found[1].handle == OffsetHandle::EmitterOffset);
  CHECK_NEAR(found[1].at, glm::vec3(1, 0, 3), 1e-5f);
}

TEST_CASE(marker_of_a_camera_but_not_of_the_one_looked_through) {
  ComponentManager &components = engine.getComponentManager();
  GameEntity shot = engine.create("Shot", Desc().at(5, 5, 5));
  components.addInPlace<Camera>(shot.id());
  components.get<Camera>(shot.id()).position = glm::vec3(1, 2, 3); // its own place, not its Transform's
  const std::vector<ViewportMarker> found = of(engine, shot.id());
  CHECK_EQ(found.size(), size_t(1));
  CHECK(!found.empty() && found.front().kind == MarkerKind::Camera);
  CHECK_NEAR(found.front().at, glm::vec3(1, 2, 3), 1e-5f);
  for (const ViewportMarker &marker : viewportMarkers(components, &components.get<Camera>(shot.id())))
    CHECK(marker.entity != shot.id());
}
