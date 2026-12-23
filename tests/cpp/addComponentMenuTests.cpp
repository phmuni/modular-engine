// The Properties panel's "+ Add Component" menu: each item adds its component, with the one it cannot do without, as
// one undo step, and what an entity cannot take is not offered.

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/hitbox.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/navAgent.h"
#include "components/navLink.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/skybox.h"
#include "components/springBones.h"
#include "components/tags.h"
#include "components/terrain.h"
#include "components/trail.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/app/stateSystem.h"
#include "testing.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
struct MenuProbe {
  float strength = 2.0f;
};

using Labels = std::set<std::string>;

// The menu's labels of the components an entity has
Labels componentsOf(Engine &engine, Entity entity) {
  auto &components = engine.getComponentManager();
  Labels found;
  const auto note = [&](const char *label, bool has) {
    if (has)
      found.insert(label);
  };
  note("Model...", components.has<Model>(entity));
  note("Light", components.has<Light>(entity));
  note("Camera", components.has<Camera>(entity));
  note("Camera Rig", components.has<CameraRig>(entity));
  note("Particle Emitter", components.has<ParticleEmitter>(entity));
  note("Trail", components.has<Trail>(entity));
  note("Cubemap", components.has<Cubemap>(entity));
  note("Decal", components.has<Decal>(entity));
  note("Lightmap", components.has<Lightmap>(entity));
  note("Light Probe Volume", components.has<LightProbeVolume>(entity));
  note("Terrain", components.has<Terrain>(entity));
  note("Skybox / Environment", components.has<Skybox>(entity));
  note("Rigid Body", components.has<RigidBody>(entity));
  note("Character Controller", components.has<CharacterController>(entity));
  note("Collision (AABB)", components.has<Collision>(entity));
  note("Joint", components.has<Joint>(entity));
  note("Hitbox", components.has<Hitbox>(entity));
  note("Nav Agent", components.has<NavAgent>(entity));
  note("Nav Link", components.has<NavLink>(entity));
  note("Script", components.has<Script>(entity));
  note("Audio Source", components.has<AudioSource>(entity));
  note("Reverb Zone", components.has<ReverbZone>(entity));
  note("Animator", components.has<Animator>(entity));
  note("Spring Bones", components.has<SpringBones>(entity));
  note("Animation State Machine", components.has<AnimationStateMachine>(entity));
  note("Tags", components.has<Tags>(entity));
  note("Transform", components.has<Transform>(entity));
  note("MenuProbe", components.has<MenuProbe>(entity));
  return found;
}

void checkComponents(Engine &engine, Entity entity, const Labels &expected, const std::string &when) {
  const Labels found = componentsOf(engine, entity);
  if (found == expected)
    return;
  std::string list;
  for (const std::string &label : found)
    list += (list.empty() ? "" : ", ") + label;
  testing::fail(__FILE__, __LINE__, when + ": the entity has [" + list + "]");
}

void showEditor(testing::Steps &steps, Engine &engine, bool shown) {
  steps.step(0, [&engine, shown] {
    engine.setWindowSize(1500, 1300);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, shown);
  });
}

void openMenu(testing::Steps &steps, Engine &engine, std::shared_ptr<Entity> entity) {
  steps.step(1, [&engine, entity] { engine.getSystemManager().getSystem<EditorUISystem>().selectOnly(*entity); });
  steps.step(4, [] { testing::widgets::press("PropertiesScroll", {std::string("+ Add Component")}); });
  steps.step(4, [] {});
}

void pick(testing::Steps &steps, Engine &engine, std::shared_ptr<Entity> entity, const std::string &label) {
  openMenu(steps, engine, entity);
  steps.step(0, [label] { testing::widgets::press("##Popup_", {label, std::string()}); });
  steps.step(3, [] {});
}

struct Item {
  std::string label;
  std::string brings = {}; // added with it to an entity without
};
} // namespace

TEST_CASE(add_component_menu_adds_each_component_as_one_undo_step) {
  engine.registerComponent<MenuProbe>("MenuProbe").field("strength", &MenuProbe::strength);
  showEditor(steps, engine, true);

  const auto addsEach = [&](std::function<Entity()> make, const std::vector<Item> &items) {
    for (const Item &item : items) {
      auto entity = std::make_shared<Entity>(-1);
      auto before = std::make_shared<Labels>();
      steps.step(0, [&engine, make, entity, before] {
        *entity = make();
        *before = componentsOf(engine, *entity);
      });
      pick(steps, engine, entity, item.label);
      const auto after = [before, item] {
        Labels expected = *before;
        expected.insert(item.label);
        if (!item.brings.empty())
          expected.insert(item.brings);
        return expected;
      };
      steps.step(0, [&engine, entity, after, item] {
        checkComponents(engine, *entity, after(), "adding " + item.label);
        engine.editing().undo();
      });
      steps.step(3, [&engine, entity, before, item] {
        checkComponents(engine, *entity, *before, "undoing " + item.label);
        engine.editing().redo();
      });
      steps.step(3, [&engine, entity, after, item] {
        checkComponents(engine, *entity, after(), "redoing " + item.label);
        engine.entity(*entity).destroy();
      });
    }
  };

  // "Model..." is left out: it opens the system's file dialog
  addsEach([&engine] { return engine.createEntity(); }, {{"Light"},
                                                         {"Camera"},
                                                         {"Particle Emitter"},
                                                         {"Trail"},
                                                         {"Cubemap", "Transform"},
                                                         {"Decal", "Transform"},
                                                         {"Lightmap"},
                                                         {"Light Probe Volume", "Transform"},
                                                         {"Terrain", "Transform"},
                                                         {"Skybox / Environment"},
                                                         {"Rigid Body"},
                                                         {"Character Controller"},
                                                         {"Collision (AABB)"},
                                                         {"Hitbox", "Transform"},
                                                         {"Nav Agent"},
                                                         {"Nav Link", "Transform"},
                                                         {"Script"},
                                                         {"Audio Source"},
                                                         {"Reverb Zone"},
                                                         {"Tags"},
                                                         {"Transform"},
                                                         {"MenuProbe"}});
  addsEach(
      [&engine] {
        const Entity entity = engine.createEntity();
        engine.getComponentManager().addInPlace<Camera>(entity);
        engine.getComponentManager().addInPlace<RigidBody>(entity);
        return entity;
      },
      {{"Camera Rig"}, {"Joint"}});
  // Where the entity is stays as it was
  auto placed = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, placed] {
    *placed = engine.createEntity();
    engine.getComponentManager().addInPlace<Transform>(*placed).position = glm::vec3(1.0f, 2.0f, 3.0f);
  });
  pick(steps, engine, placed, "Decal");
  steps.step(0, [&engine, placed] {
    CHECK(engine.getComponentManager().has<Decal>(*placed));
    CHECK(engine.getComponentManager().get<Transform>(*placed).position == glm::vec3(1.0f, 2.0f, 3.0f));
  });
  addsEach([&engine] { return engine.create("Animated", Desc("models/tentacle/tentacle.glb")).id(); },
           {{"Animator"}, {"Spring Bones", "Animator"}, {"Animation State Machine"}});
  showEditor(steps, engine, false);
}

TEST_CASE(add_component_menu_offers_only_what_the_entity_can_take) {
  showEditor(steps, engine, true);
  const auto offersNone = [&](std::function<Entity()> make, const std::vector<std::string> &labels) {
    auto entity = std::make_shared<Entity>(-1);
    auto before = std::make_shared<Labels>();
    steps.step(0, [&engine, make, entity, before] {
      *entity = make();
      *before = componentsOf(engine, *entity);
    });
    for (const std::string &label : labels) {
      pick(steps, engine, entity, label);
      steps.step(0, [&engine, entity, before, label] {
        checkComponents(engine, *entity, *before, "pressing " + label + ", which is not offered");
        ImGui::ClosePopupsOverWindow(nullptr, false);
      });
    }
    // The menu did open and take presses for this entity
    pick(steps, engine, entity, "Tags");
    steps.step(0, [&engine, entity] { CHECK(engine.getComponentManager().has<Tags>(*entity)); });
  };
  offersNone([&engine] { return engine.createEntity(); },
             {"Camera Rig", "Joint", "Animator", "Spring Bones", "Animation State Machine"});
  offersNone(
      [&engine] {
        const Entity entity = engine.createEntity();
        engine.getComponentManager().addInPlace<RigidBody>(entity);
        return entity;
      },
      {"Character Controller"});
  offersNone([&engine] { return engine.create("Box", Desc("box")).id(); },
             {"Terrain", "Animator", "Spring Bones", "Animation State Machine"});
  offersNone(
      [&engine] {
        const Entity entity = engine.createEntity();
        engine.getComponentManager().addInPlace<CharacterController>(entity);
        return entity;
      },
      {"Rigid Body"});
  showEditor(steps, engine, false);
}

// Typing narrows the list, whatever the case, and Enter takes the first that is left
TEST_CASE(add_component_menu_search_and_enter) {
  auto entity = std::make_shared<Entity>(-1);
  auto before = std::make_shared<Labels>();
  showEditor(steps, engine, true);
  steps.step(0, [&engine, entity, before] {
    *entity = engine.create("Box", Desc("box")).id(); // with a model, "Model..." and its file dialog are not offered
    *before = componentsOf(engine, *entity);
  });
  const auto search = [&](const char *text) {
    openMenu(steps, engine, entity);
    steps.step(0, [text] { ImGui::GetIO().AddInputCharactersUTF8(text); });
    steps.step(3, [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true); });
    steps.step(2, [] { ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false); });
    steps.step(3, [] {});
  };
  search("no such component");
  steps.step(0, [&engine, entity, before] {
    checkComponents(engine, *entity, *before, "searching for nothing there is");
    ImGui::ClosePopupsOverWindow(nullptr, false);
  });
  search("NAV"); // Nav Agent, then Nav Link
  steps.step(0, [&engine, entity, before] {
    Labels expected = *before;
    expected.insert("Nav Agent");
    checkComponents(engine, *entity, expected, "searching for NAV");
  });
  showEditor(steps, engine, false);
}
