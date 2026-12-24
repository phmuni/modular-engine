// The Properties panel: every component's section draws, and its Remove button takes that component and no other.

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/cameraRig.h"
#include "components/characterController.h"
#include "components/collision.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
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
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/app/stateSystem.h"
#include "testing.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {
struct PanelProbe {
  float strength = 2.0f;
};

constexpr size_t kSections = 26;

struct Section {
  std::string name;
  testing::widgets::Path button;
  std::function<bool()> present;
};

template <typename T> void addSection(std::vector<Section> &sections, Engine &engine, Entity entity, const char *id) {
  auto &components = engine.getComponentManager();
  if (!components.has<T>(entity))
    components.addInPlace<T>(entity);
  sections.push_back({id, {std::string(id)}, [&components, entity] { return components.has<T>(entity); }});
}
} // namespace

TEST_CASE(properties_panel_draws_and_removes_each_component) {
  engine.registerComponent<PanelProbe>("PanelProbe").field("strength", &PanelProbe::strength);
  auto sections = std::make_shared<std::vector<Section>>();
  auto entity = std::make_shared<Entity>(-1);

  steps.step(0, [&engine, sections, entity] {
    *entity = engine.createEntity();
    auto &components = engine.getComponentManager();
    auto &all = *sections;
    addSection<Tags>(all, engine, *entity, "Remove##tags");
    addSection<CameraRig>(all, engine, *entity, "Remove##rig");
    addSection<Light>(all, engine, *entity, "Remove##light");
    addSection<ParticleEmitter>(all, engine, *entity, "Remove##pe");
    addSection<Trail>(all, engine, *entity, "Remove##trail");
    addSection<Collision>(all, engine, *entity, "Remove##collision");
    addSection<AudioSource>(all, engine, *entity, "Remove##audio");
    addSection<ReverbZone>(all, engine, *entity, "Remove##reverb");
    addSection<RigidBody>(all, engine, *entity, "Remove##body");
    addSection<Joint>(all, engine, *entity, "Remove##joint");
    addSection<SpringBones>(all, engine, *entity, "Remove##springBones");
    addSection<Hitbox>(all, engine, *entity, "Remove##hitbox");
    addSection<Hurtboxes>(all, engine, *entity, "Remove##hurtboxes");
    addSection<Script>(all, engine, *entity, "Remove##script");
    addSection<Animator>(all, engine, *entity, "Remove##anim");
    addSection<AnimationStateMachine>(all, engine, *entity, "Remove##statemachine");
    addSection<CharacterController>(all, engine, *entity, "Remove##character");
    addSection<NavLink>(all, engine, *entity, "Remove##navlink");
    addSection<NavAgent>(all, engine, *entity, "Remove##navagent");
    addSection<Skybox>(all, engine, *entity, "Remove##sky");
    addSection<Cubemap>(all, engine, *entity, "Remove##probe");
    addSection<Decal>(all, engine, *entity, "Remove##decal");
    addSection<Lightmap>(all, engine, *entity, "Remove##lightmap");
    addSection<Terrain>(all, engine, *entity, "Remove##terrain");
    addSection<LightProbeVolume>(all, engine, *entity, "Remove##lightvolume");
    addSection<PanelProbe>(all, engine, *entity, "Remove");
    all.back().button = {std::string("PanelProbe"),
                         std::string("Remove")}; // a registered component's fields are under its name
    CHECK_EQ(all.size(), kSections);
    if (!components.has<Transform>(*entity))
      components.addInPlace<Transform>(*entity);
    components.addInPlace<FarModel>(*entity); // drawn, with no Remove of its own

    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.getSystemManager().getSystem<EditorUISystem>().selectedEntity = *entity;
  });

  for (size_t i = 0; i < kSections; i++) {
    steps.step(i == 0 ? 5 : 1, [sections, i] {
      CHECK((*sections)[i].present());
      testing::widgets::press("PropertiesScroll", (*sections)[i].button);
    });
    steps.step(3, [sections, i] {
      for (size_t other = 0; other < sections->size(); other++)
        if ((*sections)[other].present() != (other > i))
          testing::fail(__FILE__, __LINE__, (*sections)[other].name + " after pressing " + (*sections)[i].name);
    });
  }

  steps.step(1, [&engine, entity] {
    auto &components = engine.getComponentManager();
    CHECK(components.has<Transform>(*entity));
    CHECK(components.has<FarModel>(*entity));
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

// The panel edits a body and a joint on a copy: only drawing them must leave them as they were
TEST_CASE(properties_panel_leaves_what_it_draws_unchanged) {
  auto entity = std::make_shared<Entity>(-1);
  auto body = std::make_shared<RigidBody>();
  auto joint = std::make_shared<Joint>();

  steps.step(0, [&engine, entity, body, joint] {
    body->type = BodyType::Kinematic;
    body->friction = 0.37f;
    body->restitution = 0.21f;
    body->layer = "no such layer";
    joint->type = JointType::Slider;
    joint->target = "nobody";
    joint->limits = true;
    joint->min = -12.5f;
    joint->max = 33.0f;
    *entity = engine.createEntity();
    auto &components = engine.getComponentManager();
    if (!components.has<Transform>(*entity))
      components.addInPlace<Transform>(*entity);
    components.addInPlace<RigidBody>(*entity, *body);
    components.addInPlace<Joint>(*entity, *joint);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.getSystemManager().getSystem<EditorUISystem>().selectedEntity = *entity;
  });
  steps.step(6, [&engine, entity, body, joint] {
    auto &components = engine.getComponentManager();
    const RigidBody &drawnBody = components.get<RigidBody>(*entity);
    CHECK(drawnBody == *body);
    CHECK_EQ(drawnBody.layer, body->layer);
    const Joint &drawnJoint = components.get<Joint>(*entity);
    CHECK(drawnJoint.type == joint->type);
    CHECK_EQ(drawnJoint.target, joint->target);
    CHECK(drawnJoint.limits);
    CHECK_NEAR(drawnJoint.min, joint->min, 0.0f);
    CHECK_NEAR(drawnJoint.max, joint->max, 0.0f);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

namespace {
constexpr const char *kProperties = "PropertiesScroll";

// An entity with a T, selected in the editor
template <typename T> std::shared_ptr<Entity> selectWith(testing::Steps &steps, Engine &engine) {
  auto entity = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, entity] {
    *entity = engine.createEntity();
    engine.getComponentManager().addInPlace<T>(*entity);
    engine.setWindowSize(1500, 1300);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
    engine.getSystemManager().getSystem<EditorUISystem>().selectedEntity = *entity;
  });
  steps.step(5, [] {});
  return entity;
}

// Opens a dropdown and picks one of its items, by its place in the list
void choose(testing::Steps &steps, const char *window, const testing::widgets::Path &combo, int index,
            const std::string &label) {
  steps.step(1, [window, combo] { testing::widgets::press(window, combo); });
  steps.step(4, [index, label] { testing::widgets::press("##Combo_", {index, label}); });
  steps.step(4, [] {});
}
} // namespace

TEST_CASE(properties_panel_picks_a_ring_emitter_and_the_surface_of_a_sphere) {
  auto entity = selectWith<ParticleEmitter>(steps, engine);
  const auto emitter = [&engine, entity]() -> ParticleEmitter & {
    return engine.getComponentManager().get<ParticleEmitter>(*entity);
  };
  choose(steps, kProperties, {std::string("Emitter Shape##pe")}, 3, "Ring");
  steps.step(0, [emitter] { CHECK(emitter().emissionShape == EmissionShape::Ring); });
  choose(steps, kProperties, {std::string("Emitter Shape##pe")}, 1, "Sphere");
  steps.step(0, [emitter] {
    CHECK(emitter().emissionShape == EmissionShape::Sphere);
    CHECK(!emitter().sphereSurfaceOnly);
    testing::widgets::press(kProperties, {std::string("Surface Only##pe")});
  });
  steps.step(3, [&engine, emitter] {
    CHECK(emitter().sphereSurfaceOnly);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

TEST_CASE(properties_panel_turns_on_the_reflections_of_a_scene) {
  auto entity = selectWith<Skybox>(steps, engine);
  steps.step(0, [&engine] {
    CHECK(!engine.graphics().ssrActive());
    testing::widgets::press(kProperties, {std::string("ssr"), std::string("Screen-space reflections")});
  });
  steps.step(3, [&engine, entity] {
    CHECK(engine.getComponentManager().get<Skybox>(*entity).ssrEnabled);
    CHECK(engine.graphics().ssrActive());
    testing::widgets::press("Settings", {std::string("Rendering")}); // starts closed
  });
  steps.step(3, [&engine] {
    CHECK(engine.graphics().ssrSettings().halfResolution);
    testing::widgets::press("Settings", {std::string("Half resolution##ssr")});
  });
  steps.step(3, [&engine] {
    CHECK(!engine.graphics().ssrSettings().halfResolution);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}
