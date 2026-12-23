// The editor's scene list: the filter's terms (name, t:, tag:) on their own, and the panel drawn on a scene with a
// family, a single-entity prefab instance and a few hundred plain entities, with and without a search.

#include "components/light.h"
#include "components/model.h"
#include "components/prefabInstance.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFilter.h"
#include "engine/engine.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <algorithm>
#include <cstdlib>

namespace {
bool fits(const std::string &search, const std::string &name, const std::vector<std::string> &components,
          const std::vector<std::string> &tags) {
  auto has = [](const std::vector<std::string> &list, const std::string &term) {
    for (const std::string &item : list)
      if (sceneFilter::lower(item) == term)
        return true;
    return false;
  };
  return sceneFilter::matches(
      sceneFilter::parse(search), name, [&](const std::string &term) { return has(components, term); },
      [&](const std::string &term) { return has(tags, term); });
}
} // namespace

TEST_CASE(scene_filter_terms) {
  CHECK(sceneFilter::parse("").empty());
  CHECK(sceneFilter::parse("  t:  ").empty()); // a term still being typed
  CHECK(fits("", "Anything", {}, {}));
  CHECK(fits("wheel", "Car_Wheel_FL", {}, {}));
  CHECK(fits("WHEEL fl", "Car_Wheel_FL", {}, {}));
  CHECK(!fits("wheel rr", "Car_Wheel_FL", {}, {}));
  CHECK(fits("t:light", "Lamp", {"Light", "Transform"}, {}));
  CHECK(fits("T:Light", "Lamp", {"Light"}, {}));
  CHECK(!fits("t:model", "Lamp", {"Light"}, {}));
  CHECK(fits("tag:Enemy", "Orc", {}, {"enemy"}));
  CHECK(!fits("tag:ally", "Orc", {}, {"enemy"}));
  CHECK(fits("orc t:model tag:enemy", "Orc", {"Model"}, {"enemy"}));
  CHECK(!fits("orc t:model tag:enemy", "Orc", {"Light"}, {"enemy"}));
}

TEST_CASE(scene_list_draws) {
  const std::string file = testing::tempDir("scene_list") + "/lamp.json";
  GameEntity prefab = engine.create("Lamp", Desc("sphere"));
  CHECK(engine.getSceneSerializer().applyInstance(prefab.id(), file));
  prefab.destroy();

  GameEntity car = engine.create("Car", Desc("box"));
  GameEntity wheel = engine.create("Wheel_FL", Desc("sphere").at(1, 0, 0).tags({"enemy"}));
  CHECK(wheel.setParent(car));
  for (int i = 0; i < 300; ++i)
    engine.create("Crate " + std::to_string(i), Desc("box").at(float(i), 0, 5));

  auto &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  editor.selectedEntity = wheel.id();
  steps.step(1, [&engine, file]() {
    const auto placed = engine.getSceneSerializer().instantiate(file);
    CHECK_EQ(placed.size(), size_t(1)); // a single-entity instance
    CHECK(engine.has<PrefabInstance>(placed[0]));
    if (std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.setWindowSize(1500, 1300);
  });
  steps.step(6, [&engine]() {
    if (const char *path = std::getenv("KEEP_TEST_SCREENSHOT"))
      engine.captureScreenshot(path, 0.0f, false);
  });
  steps.step(3, [&editor]() { editor.setSceneFilter("t:Model wheel"); });
  steps.step(4, [&editor]() { editor.setSceneFilter("tag:enemy"); });
  steps.step(3, [&editor]() { editor.setSceneFilter("crate 29"); });
  steps.step(3, [&editor]() { editor.setSceneFilter("nothing matches this"); });
  steps.step(3, [&editor]() { editor.setSceneFilter(""); });
  steps.step(3, [&engine]() { engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false); });
}

// The Explorer's Environment group: the active scene's roots that are only a sky or a sun
TEST_CASE(scene_list_environment_group_holds_bare_skies_and_suns) {
  engine.graphics().setSkyColor(glm::vec3(0.4f, 0.6f, 0.9f)); // makes "Sky"
  const Entity sky = engine.find("Sky").id();
  const Entity sun = engine.entities()
                         .create("Sun")
                         .withTransform(glm::vec3(0.0f))
                         .withLight(Light::directional(glm::vec3(0.0f, -1.0f, 0.0f)))
                         .build();
  GameEntity ball = engine.create("SunBall", Desc("sphere"));
  engine.getComponentManager().addInPlace<Light>(ball.id(), Light::directional(glm::vec3(0.0f, -1.0f, 0.0f)));
  GameEntity holder = engine.create("Holder", Desc("box"));
  const Entity heldSun = engine.entities()
                             .create("HeldSun")
                             .withTransform(glm::vec3(0.0f))
                             .withLight(Light::directional(glm::vec3(0.0f, -1.0f, 0.0f)))
                             .build();
  CHECK(engine.entity(heldSun).setParent(holder));
  engine.entities().create("Lamp").withLight(Light::point()).build();

  std::vector<Entity> group = EditorUISystem::environmentGroup(engine);
  CHECK(sky != -1);
  CHECK_EQ(int(group.size()), 2);
  CHECK(std::find(group.begin(), group.end(), sky) != group.end());
  CHECK(std::find(group.begin(), group.end(), sun) != group.end());

  // A sun that gets a child leaves the group; the ball's sun joins it once its model is gone
  const Entity child = engine.entities().create("Flare").withTransform(glm::vec3(0.0f)).build();
  CHECK(engine.entity(child).setParent(engine.entity(sun)));
  engine.removeComponent<Model>(ball.id());
  group = EditorUISystem::environmentGroup(engine);
  CHECK(std::find(group.begin(), group.end(), sun) == group.end());
  CHECK(std::find(group.begin(), group.end(), ball.id()) != group.end());
}
