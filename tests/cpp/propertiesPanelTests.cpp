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
#include "foundation/core/engine.h"
#include "foundation/ecs/componentManager.h"
#include "systems/editorUISystem.h"
#include "systems/stateSystem.h"
#include "testing.h"

#include <cstring>
#include <functional>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <memory>
#include <string>
#include <vector>

namespace {
struct PanelProbe {
  float strength = 2.0f;
};

constexpr size_t kSections = 25;

struct Section {
  std::string name;
  std::vector<const char *> button; // the ids from the panel's window down to the button
  std::function<bool()> present;
};

template <typename T> void addSection(std::vector<Section> &sections, Engine &engine, Entity entity, const char *id) {
  auto &components = engine.getComponentManager();
  if (!components.has<T>(entity))
    components.addInPlace<T>(entity);
  sections.push_back({id, {id}, [&components, entity] { return components.has<T>(entity); }});
}

// Presses a button of the panel, wherever it is scrolled to; ImGui does it in the next frame
void press(const std::vector<const char *> &path) {
  ImGuiWindow *panel = nullptr;
  for (ImGuiWindow *window : ImGui::GetCurrentContext()->Windows)
    if (std::strstr(window->Name, "PropertiesScroll"))
      panel = window;
  CHECK(panel != nullptr);
  if (!panel)
    return;
  ImGuiID id = panel->ID;
  for (const char *part : path)
    id = ImHashStr(part, 0, id);
  ImGui::ActivateItemByID(id);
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
    all.back().button = {"PanelProbe", "Remove"}; // a registered component's fields are under its name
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
      press((*sections)[i].button);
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
