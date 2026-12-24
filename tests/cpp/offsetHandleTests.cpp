// "Edit in viewport" of the Light, Particle Emitter and Hitbox sections (editor/offsetHandles.h): what each handle
// writes back, which ones a component has, and "Move to child entity" of a light. The drag by the mouse itself is
// docked_editor_light_offset_is_dragged_input.

#include "components/hitbox.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/navLink.h"
#include "components/particleEmitter.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/componentHandles.h"
#include "editor/editorUISystem.h"
#include "editor/jointHandles.h"
#include "editor/offsetHandles.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "engine/engineEditing.h"
#include "systems/app/stateSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <memory>

namespace {
// Turned and scaled unevenly: what a handle forgets of either shows
GameEntity turnedEntity(Engine &engine) {
  GameEntity entity = engine.create("Holder", Desc().at(3, 1, -2).size(2, 0.5f, 4));
  entity.setRotation(glm::vec3(20, 70, -35));
  return entity;
}

using Handles = std::vector<OffsetHandle>;

glm::vec3 lampAt(Engine &engine, Entity entity) {
  return lightWorldPosition(engine.get<Light>(entity), engine.tryGet<Transform>(entity));
}
glm::vec3 lampAlong(Engine &engine, Entity entity) {
  return glm::normalize(lightWorldDirection(engine.get<Light>(entity), engine.tryGet<Transform>(entity)));
}
size_t lampsLit(Engine &engine) { return engine.getSystemManager().getSystem<LightSystem>().getLights().size(); }
} // namespace

// Dragged somewhere, a handle is there the next time it is drawn, and the entity has not moved
TEST_CASE(offset_handles_stay_where_they_are_dragged) {
  GameEntity entity = turnedEntity(engine);
  ComponentManager &components = engine.getComponentManager();
  components.addInPlace<Light>(entity.id(), Light::spot(glm::vec3(0, -1, 0), glm::vec3(1.0f), 3.0f, 15.0f, 25.0f));
  components.addInPlace<ParticleEmitter>(entity.id());
  components.addInPlace<Hitbox>(entity.id());
  components.get<ParticleEmitter>(entity.id()).attractMode = true;
  components.get<Hitbox>(entity.id()).hasPrevious = true;

  const glm::vec3 target(-1.5f, 4.0f, 2.5f);
  const glm::vec3 direction = glm::normalize(glm::vec3(0.4f, -0.3f, 0.8f));
  const auto check = [&](OffsetHandle handle) {
    const glm::mat4 to =
        offsetHandleTurns(handle) ? jointAxisHandle(target, direction) : glm::translate(glm::mat4(1.0f), target);
    CHECK(setOffsetHandle(components, entity.id(), handle, to));
    const auto now = offsetHandleMatrix(components, entity.id(), handle);
    CHECK(now.has_value());
    if (offsetHandleTurns(handle))
      CHECK_NEAR(glm::vec3((*now)[1]), direction, 1e-4f);
    else
      CHECK_NEAR(glm::vec3((*now)[3]), target, 1e-4f);
  };
  for (const OffsetHandleOwner owner :
       {OffsetHandleOwner::Light, OffsetHandleOwner::Emitter, OffsetHandleOwner::Hitbox})
    for (const OffsetHandle handle : offsetHandlesOf(components, entity.id(), owner))
      check(handle);
  components.get<ParticleEmitter>(entity.id()).attractPointRelative = true;
  check(OffsetHandle::EmitterAttractPoint);
  CHECK_NEAR(components.get<ParticleEmitter>(entity.id()).attractPoint, target - entity.position(), 1e-4f);

  // Where the light and the emitter really are
  CHECK_NEAR(lampAt(engine, entity.id()), target, 1e-4f);
  CHECK_NEAR(lampAlong(engine, entity.id()), direction, 1e-4f);
  CHECK_NEAR(components.get<ParticleEmitter>(entity.id()).offset, target - entity.position(), 1e-4f);
  CHECK(!components.get<Hitbox>(entity.id()).hasPrevious); // no sweep from the old blade to the new one
  CHECK_NEAR(entity.position(), glm::vec3(3, 1, -2), 1e-6f);
}

TEST_CASE(offset_handles_are_the_ones_the_component_uses) {
  GameEntity entity = turnedEntity(engine);
  const Entity id = entity.id();
  ComponentManager &components = engine.getComponentManager();
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Light).empty());
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Emitter).empty());
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Hitbox).empty());
  CHECK(!offsetHandleMatrix(components, id, OffsetHandle::LightOffset));
  CHECK(!offsetHandleMatrix(components, id, OffsetHandle::None));

  components.addInPlace<Light>(id, Light::point());
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Light) == Handles{OffsetHandle::LightOffset});
  CHECK(!setOffsetHandle(components, id, OffsetHandle::LightDirection, glm::mat4(1.0f)));
  components.get<Light>(id).type = LightType::Directional;
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Light) == Handles{OffsetHandle::LightDirection});

  components.addInPlace<ParticleEmitter>(id);
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Emitter) ==
        (Handles{OffsetHandle::EmitterOffset, OffsetHandle::EmitterDirection}));
  components.get<ParticleEmitter>(id).emissionShape = EmissionShape::Ring; // they leave outward
  components.get<ParticleEmitter>(id).attractMode = true;
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Emitter) ==
        (Handles{OffsetHandle::EmitterOffset, OffsetHandle::EmitterAttractPoint}));

  components.get<ParticleEmitter>(id).attractMode = false;
  components.get<ParticleEmitter>(id).distBasedColor = true; // by the distance to that point
  CHECK(offsetHandlesOf(components, id, OffsetHandleOwner::Emitter) ==
        (Handles{OffsetHandle::EmitterOffset, OffsetHandle::EmitterAttractPoint}));

  // Flat: no point of its space is there, so the blade stays as it was rather than becoming NaN
  components.addInPlace<Hitbox>(id);
  entity.setScale(glm::vec3(1, 0, 1));
  const glm::vec3 tip = components.get<Hitbox>(id).tip;
  CHECK(!setOffsetHandle(components, id, OffsetHandle::HitboxTip, glm::translate(glm::mat4(1.0f), glm::vec3(5, 5, 5))));
  CHECK_NEAR(components.get<Hitbox>(id).tip, tip, 1e-6f);
}

// The middle of a blade takes both ends with it, and the handles' own axes follow the blade
TEST_CASE(offset_handle_of_the_middle_moves_the_whole_blade) {
  GameEntity entity = turnedEntity(engine);
  const Entity id = entity.id();
  ComponentManager &components = engine.getComponentManager();
  components.addInPlace<Hitbox>(id);
  const Hitbox before = components.get<Hitbox>(id);
  const auto at = [&](OffsetHandle handle) { return *offsetHandleMatrix(components, id, handle); };
  const glm::vec3 start(at(OffsetHandle::HitboxStart)[3]), tip(at(OffsetHandle::HitboxTip)[3]);
  CHECK_NEAR(glm::vec3(at(OffsetHandle::HitboxCenter)[3]), (start + tip) * 0.5f, 1e-4f);
  for (const OffsetHandle handle : offsetHandlesOf(components, id, OffsetHandleOwner::Hitbox))
    CHECK_NEAR(glm::vec3(at(handle)[1]), glm::normalize(tip - start), 1e-4f);

  const glm::vec3 moved(0.5f, -1.0f, 2.0f);
  CHECK(setOffsetHandle(components, id, OffsetHandle::HitboxCenter,
                        glm::translate(glm::mat4(1.0f), (start + tip) * 0.5f + moved)));
  CHECK_NEAR(glm::vec3(at(OffsetHandle::HitboxStart)[3]), start + moved, 1e-4f);
  CHECK_NEAR(glm::vec3(at(OffsetHandle::HitboxTip)[3]), tip + moved, 1e-4f);
  CHECK_NEAR(components.get<Hitbox>(id).tip - components.get<Hitbox>(id).start, before.tip - before.start, 1e-4f);
}

TEST_CASE(handle_directions_snap_to_whole_steps) {
  const glm::vec3 near45 = glm::normalize(glm::vec3(0.68f, 0.03f, 0.73f));
  CHECK_NEAR(snappedDirection(near45, 15.0f), glm::normalize(glm::vec3(1, 0, 1)), 1e-4f);
  CHECK_NEAR(snappedDirection(glm::vec3(0.02f, -5.0f, 0.03f), 15.0f), glm::vec3(0, -1, 0), 1e-4f);
  CHECK_NEAR(snappedDirection(glm::vec3(0, -1, 0), 7.0f), glm::vec3(0, -1, 0), 0.02f); // 90 is no multiple of 7
  CHECK_NEAR(snappedDirection(near45, 0.0f), near45, 1e-6f);                           // no step: as it is
  CHECK_NEAR(snappedDirection(glm::vec3(0.0f), 15.0f), glm::vec3(0.0f), 1e-6f);
}

TEST_CASE(handle_ray_hits_a_capsule) {
  const glm::vec3 a(0, 0, 0), b(0, 2, 0), ahead(0, 0, -1);
  const auto hit = [&](const glm::vec3 &from, const glm::vec3 &along) {
    return rayHitsCapsule(from, along, a, b, 0.5f);
  };
  CHECK_NEAR(hit(glm::vec3(0, 1, 5), ahead).value_or(-1.0f), 4.5f, 1e-4f);               // the side
  CHECK_NEAR(hit(glm::vec3(0, 2.3f, 5), ahead).value_or(-1.0f), 4.6f, 1e-4f);            // the round end
  CHECK_NEAR(hit(glm::vec3(0, 5, 0), glm::vec3(0, -1, 0)).value_or(-1.0f), 2.5f, 1e-4f); // along the axis
  CHECK_NEAR(hit(glm::vec3(0.1f, 1, 0), ahead).value_or(-1.0f), 0.0f, 1e-6f);            // from inside
  CHECK(!hit(glm::vec3(0, 2.6f, 5), ahead));
  CHECK(!hit(glm::vec3(0.6f, 1, 5), ahead));
  CHECK(!hit(glm::vec3(0, 1, -5), ahead));                                                        // behind
  CHECK_NEAR(rayHitsCapsule(glm::vec3(0, 0, 5), ahead, a, a, 0.5f).value_or(-1.0f), 4.5f, 1e-4f); // a ball
}

// The steps stay usable whatever a settings file has
TEST_CASE(handle_steps_are_kept_in_range) {
  ComponentHandles &handles = engine.getSystemManager().getSystem<EditorUISystem>().componentHandles();
  const float step = handles.step(), angle = handles.angle();
  handles.setSteps(0.02f, 5.0f);
  CHECK_NEAR(handles.step(), 0.02f, 1e-6f);
  CHECK_NEAR(handles.angle(), 5.0f, 1e-6f);
  handles.setSteps(0.0f, -3.0f);
  CHECK(handles.step() > 0.0f && handles.angle() > 0.0f);
  handles.setSteps(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());
  CHECK_NEAR(handles.step(), 0.05f, 1e-6f);
  CHECK_NEAR(handles.angle(), 15.0f, 1e-6f);
  handles.setSteps(step, angle);
}

// The light goes to a child in the same place and along the same direction, which can then move by itself
TEST_CASE(light_moves_to_a_child_and_back) {
  GameEntity entity = turnedEntity(engine);
  const Entity id = entity.id();
  Light lamp = Light::spot(glm::vec3(0.2f, -1, 0.1f), glm::vec3(1, 0.5f, 0.2f), 3.0f, 15.0f, 25.0f);
  lamp.position = glm::vec3(1, 2, -0.5f);
  lamp.mode = LightMode::Mixed;
  engine.getComponentManager().addInPlace<Light>(id, lamp);
  engine.getSystemManager().getSystem<LightSystem>().createLight(id);
  const glm::vec3 at = lampAt(engine, id), along = lampAlong(engine, id);
  const size_t lit = lampsLit(engine);

  const Entity child = engine.editing().moveLightToChild(id);
  CHECK(child != -1);
  CHECK(!engine.has<Light>(id));
  CHECK_EQ(lampsLit(engine), lit);
  CHECK(engine.entity(child).name() == "Holder Light");
  CHECK_EQ(engine.entity(child).parent().id(), id);
  CHECK_NEAR(engine.get<Light>(child).position, glm::vec3(0.0f), 1e-6f);
  CHECK(engine.get<Light>(child).mode == LightMode::Mixed);
  CHECK_NEAR(engine.get<Light>(child).intensity, 3.0f, 1e-6f);
  CHECK_NEAR(lampAt(engine, child), at, 1e-3f);
  CHECK_NEAR(lampAlong(engine, child), along, 1e-3f);
  CHECK_EQ(engine.editing().moveLightToChild(id), -1); // none left to move

  steps.step(2, [&engine, child, at, along]() { // and it holds as the frames go by
    CHECK_NEAR(lampAt(engine, child), at, 1e-3f);
    CHECK_NEAR(lampAlong(engine, child), along, 1e-3f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id, at, lit]() {
    CHECK(engine.has<Light>(id));
    CHECK_NEAR(lampAt(engine, id), at, 1e-3f);
    CHECK_EQ(lampsLit(engine), lit);
    CHECK(!engine.find("Holder Light").valid());
  });
}

// Mirrored, or flat along an axis: the child's Transform cannot be turned as its parent is, and the light still shines
// from the same place, the same way
TEST_CASE(light_moves_to_a_child_of_a_mirrored_or_flat_parent) {
  for (const glm::vec3 &scale : {glm::vec3(-1, -1, 1), glm::vec3(-2, 1, 0.5f), glm::vec3(1, 0, 1)}) {
    GameEntity entity = turnedEntity(engine);
    const Entity id = entity.id();
    entity.setScale(scale);
    Light lamp = Light::spot(glm::vec3(0.2f, -1, 0.1f), glm::vec3(1.0f), 3.0f, 15.0f, 25.0f);
    lamp.position = glm::vec3(1, 2, -0.5f);
    engine.getComponentManager().addInPlace<Light>(id, lamp);
    const glm::vec3 at = lampAt(engine, id), along = lampAlong(engine, id);
    const Entity child = engine.editing().moveLightToChild(id);
    CHECK(child != -1);
    CHECK_NEAR(lampAt(engine, child), at, 2e-3f);
    CHECK_NEAR(lampAlong(engine, child), along, 2e-3f);
    steps.step(2, [&engine, child, at, along]() {
      CHECK_NEAR(lampAt(engine, child), at, 2e-3f);
      CHECK_NEAR(lampAlong(engine, child), along, 2e-3f);
    });
  }
}

// One set of handles at a time, for the entity they were turned on for, and off once another is selected
TEST_CASE(offset_handles_give_way_to_the_others) {
  GameEntity entity = turnedEntity(engine), other = engine.create("Other", Desc().at(0, 0, 0));
  const Entity id = entity.id(), otherId = other.id();
  engine.getComponentManager().addInPlace<Light>(id, Light::point());
  EditorUISystem &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  editor.selectOnly(id);
  editor.editOffset(OffsetHandle::LightOffset);
  CHECK(editor.offsetHandle(engine) == OffsetHandle::LightOffset);
  editor.editNavLink(true);
  CHECK(editor.offsetHandle(engine) == OffsetHandle::None);
  CHECK(editor.viewportEditOn());
  editor.editJoint(true);
  editor.editNavLink(true);
  editor.editNavLink(false);
  CHECK(!editor.viewportEditOn()); // the joint's went off as the link's came on
  editor.editOffset(OffsetHandle::LightOffset);
  editor.selectOnly(otherId);
  CHECK(editor.offsetHandle(engine) == OffsetHandle::None);
  editor.selectOnly(id);
  CHECK(editor.offsetHandle(engine) == OffsetHandle::None); // not on again by coming back
}

// The same button in each section, in a mode of its own: "Done" ends it, and so does Escape
TEST_CASE(viewport_edit_buttons_start_and_end_the_mode) {
  GameEntity entity = engine.create("Holder", Desc("box").at(0, 1, 0));
  const Entity id = entity.id();
  ComponentManager &components = engine.getComponentManager();
  components.addInPlace<Joint>(id);
  components.addInPlace<NavLink>(id);
  components.addInPlace<ParticleEmitter>(id);
  components.addInPlace<Hitbox>(id);
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.time().setPaused(true);
  EditorUISystem &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  steps.step(3, [&editor, id]() { editor.selectOnly(id); });
  const testing::widgets::Path joint{"jointHandles", "###editInViewport"}, link{"navLinkHandles", "###editInViewport"},
      emitter{"offsetHandles", static_cast<int>(OffsetHandleOwner::Emitter), "###editInViewport"},
      hitbox{"offsetHandles", static_cast<int>(OffsetHandleOwner::Hitbox), "###editInViewport"};
  for (const testing::widgets::Path &button : {joint, link, emitter, hitbox}) {
    steps.step(3, [&editor, button]() {
      CHECK(!editor.viewportEditOn());
      testing::widgets::press("PropertiesScroll", button);
    });
    steps.step(3, [&editor, button]() {
      CHECK(editor.viewportEditOn());
      testing::widgets::press("PropertiesScroll", button);
    });
  }
  // From one section straight to another
  steps.step(3, [link]() { testing::widgets::press("PropertiesScroll", link); });
  steps.step(3, [hitbox]() { testing::widgets::press("PropertiesScroll", hitbox); });
  const auto escape = [](bool down) { ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, down); };
  steps.step(3, [&editor, &engine, escape]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::HitboxStart);
    escape(true);
  });
  steps.step(3, [&editor, id, escape]() {
    CHECK(!editor.viewportEditOn());
    CHECK_EQ(editor.selectedEntity, id);
    escape(false);
  });
}

// The section's own widgets: the button that edits, and the one that makes the child, which it selects
TEST_CASE(light_section_edits_in_the_viewport_and_moves_to_a_child) {
  GameEntity entity = engine.create("Lantern", Desc("box").at(0, 1, 0));
  engine.getComponentManager().addInPlace<Light>(entity.id(),
                                                 Light::spot(glm::vec3(0, -1, 0), glm::vec3(1.0f), 3.0f, 15.0f, 25.0f));
  engine.getSystemManager().getSystem<LightSystem>().createLight(entity.id());
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.time().setPaused(true);
  EditorUISystem &editor = engine.getSystemManager().getSystem<EditorUISystem>();
  const Entity id = entity.id();
  steps.step(3, [&editor, id]() { editor.selectOnly(id); });
  steps.step(3, [&editor, &engine]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::None);
    testing::widgets::press("PropertiesScroll", {"offsetHandles", 0, "###editInViewport"});
  });
  steps.step(3, [&editor, &engine]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::LightOffset);
    testing::widgets::press("PropertiesScroll", {"offsetHandles", 0, "Direction"});
  });
  steps.step(3, [&editor, &engine, id]() {
    CHECK(editor.offsetHandle(engine) == OffsetHandle::LightDirection);
    engine.get<Light>(id).type = LightType::Point; // it has none now
    CHECK(editor.offsetHandle(engine) == OffsetHandle::LightOffset);
    testing::widgets::press("PropertiesScroll", {"Move to child entity##light"});
  });
  steps.step(3, [&editor, &engine, id]() {
    const GameEntity child = engine.find("Lantern Light");
    CHECK(child.valid());
    CHECK_EQ(editor.selectedEntity, child.id());
    CHECK(!engine.has<Light>(id));
    CHECK(editor.offsetHandle(engine) == OffsetHandle::None); // the child has a gizmo of its own
  });
}
