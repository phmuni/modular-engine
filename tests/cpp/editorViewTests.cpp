// The editor's own view (CameraSystem::movableView): flying around while editing, focusing an entity and the view's
// settings leave the scene's camera, which is what gets saved, where it is.

#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "engine/engineEditing.h"
#include "frozenSteps.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "testing.h"
#include <memory>

namespace {
CameraSystem &cameras(Engine &engine) { return engine.getSystemManager().getSystem<CameraSystem>(); }

// With the editor shown, seen through a camera of the scene
Entity edited(Engine &engine) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  engine.getEntityManager().setCreatingRuntime(false); // the scene's own: a Stop keeps it
  engine.createCameraEntity("Scene Camera", glm::vec3(0.0f), 0.0f, 0.0f, 60.0f, true);
  engine.getEntityManager().setCreatingRuntime(true);
  engine.activeCamera()->lookAt(glm::vec3(0, 3, 10), glm::vec3(0, 1, 0));
  engine.activeCamera()->fov = 70.0f;
  return cameras(engine).getActiveCamera();
}

// Freezes the game for editing, runs the steps and lets it go again
void whileEditing(Engine &engine, testing::Steps &steps, const std::shared_ptr<testing::FrozenSteps> &frozen) {
  frozen->step([&engine]() { engine.editing().resume(); });
  steps.step(3, [&engine, frozen]() {
    engine.editing().pause();
    testing::FrozenSteps::start(frozen);
  });
  steps.until([frozen]() { return frozen->done(); }, "the steps of the frozen game", 600);
}

void fly(Engine &engine, const glm::vec3 &to) {
  Camera *view = cameras(engine).movableView();
  CHECK(view != nullptr);
  if (view)
    view->lookAt(to, glm::vec3(0.0f));
}
} // namespace

TEST_CASE(editor_view_flies_without_the_scenes_camera) {
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  GameEntity box = engine.create("Box", Desc("box").at(20, 0, 0));
  frozen->step([&engine, camera, box]() {
    CHECK(engine.editing().isFrozen());
    // Until it is moved the editor sees what the game's camera does, edits of that one included
    CHECK(cameras(engine).viewCamera() == engine.tryGet<Camera>(camera));
    CHECK_EQ(cameras(engine).viewId(), camera);
    engine.getSystemManager().getSystem<EditorUISystem>().focusEntity(engine, engine.getSystemManager(),
                                                                      engine.getComponentManager(), box.id());
  });
  frozen->step([&engine, camera, box]() {
    CHECK_NEAR(engine.get<Camera>(camera).position, glm::vec3(0, 3, 10), 1e-5f); // not moved
    const Camera *view = cameras(engine).viewCamera();
    CHECK(view != engine.tryGet<Camera>(camera));
    CHECK(glm::distance(view->position, box.position()) < 6.0f); // looking at the box from near
    CHECK_NEAR(view->fov, 70.0f, 1e-4f);
    CHECK(cameras(engine).viewId() != camera); // the frames before are of another view
    // A click is over the picture: what is picked is what is seen from there
    const auto ray = engine.screenRay(glm::vec2(engine.windowSize()) * 0.5f);
    CHECK(ray.has_value());

    // The lens of the scene's camera shows as it is edited, unless the view has one of its own
    engine.get<Camera>(camera).fov = 40.0f;
    engine.get<Camera>(camera).viewDistance = 500.0f;
  });
  frozen->step([&engine]() {
    CHECK_NEAR(cameras(engine).viewCamera()->fov, 40.0f, 1e-4f);
    CHECK_NEAR(cameras(engine).viewCamera()->viewDistance, 500.0f, 1e-4f);
    cameras(engine).viewSettings = {12.0f, 2.0f, 95.0f};
  });
  frozen->step([&engine, camera]() {
    CHECK_NEAR(cameras(engine).viewCamera()->fov, 95.0f, 1e-4f);
    CHECK_NEAR(cameras(engine).viewCamera()->moveSpeed, 12.0f, 1e-4f);
    CHECK_NEAR(cameras(engine).viewCamera()->mouseSensitivity, 2.0f, 1e-4f);
    CHECK_NEAR(engine.get<Camera>(camera).fov, 40.0f, 1e-4f);
    CHECK_NEAR(engine.get<Camera>(camera).moveSpeed, Camera{}.moveSpeed, 1e-4f);
    // F2: without the editor the game's camera is what there is; the view is back with it
    cameras(engine).setEditorNavigation(true, false);
    CHECK(cameras(engine).viewCamera() == engine.tryGet<Camera>(camera));
    cameras(engine).setEditorNavigation(true, true);
    CHECK(cameras(engine).editorHasOwnView());
  });
  whileEditing(engine, steps, frozen);
}

// Play runs from the game's camera, and Stop brings the editor back to where it was looking from
TEST_CASE(editor_view_comes_back_after_play) {
  testing::resumesAfterStop() = false;
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  frozen->step([&engine]() { fly(engine, glm::vec3(30, 5, 0)); });
  frozen->step([&engine]() { engine.editing().play(); });
  frozen->step([&engine]() {
    CHECK(engine.editing().isTesting());
    CHECK(cameras(engine).viewCamera() == engine.activeCamera());
    CHECK_NEAR(engine.activeCamera()->position, glm::vec3(0, 3, 10), 1e-4f);
    engine.editing().pause(); // the view starts from the game's, not from where it was before Play
  });
  frozen->step([&engine]() {
    CHECK_NEAR(cameras(engine).viewCamera()->position, glm::vec3(0, 3, 10), 1e-4f);
    fly(engine, glm::vec3(-9, 5, 0));
    engine.editing().stop();
  });
  frozen->step([&engine, camera]() {
    CHECK(!engine.editing().isTesting());
    CHECK_NEAR(cameras(engine).viewCamera()->position, glm::vec3(30, 5, 0), 1e-4f);
    CHECK_NEAR(engine.get<Camera>(camera).position, glm::vec3(0, 3, 10), 1e-4f);
    engine.editing().resume();
  });
  frozen->step([&engine]() { CHECK(cameras(engine).viewCamera() == engine.activeCamera()); });
  whileEditing(engine, steps, frozen);
}

// An undo takes the scene's camera back and leaves the view alone, whatever is selected
TEST_CASE(editor_view_stays_on_undo) {
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  frozen->step([&engine, camera]() {
    fly(engine, glm::vec3(30, 5, 0));
    engine.editing().beginCheckpoint();
    engine.get<Camera>(camera).position = glm::vec3(7, 7, 7);
    engine.editing().endCheckpoint();
    engine.editing().undo();
  });
  frozen->step([&engine, camera]() {
    CHECK_NEAR(engine.get<Camera>(camera).position, glm::vec3(0, 3, 10), 1e-4f);
    CHECK_NEAR(cameras(engine).viewCamera()->position, glm::vec3(30, 5, 0), 1e-4f);
  });
  whileEditing(engine, steps, frozen);
}

// The two ways between them, for a camera placed by its Transform too and for one that is not the active one
TEST_CASE(editor_view_and_cameras_align) {
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  GameEntity other = engine.create("Other Camera", Desc().at(100, 0, 0));
  Camera relative;
  relative.isRelative = true;
  relative.lookAt(glm::vec3(1, 2, 3), glm::vec3(0, 2, 0));
  engine.getComponentManager().addInPlace<Camera>(other.id(), relative);
  frozen->step([&engine, camera, other]() {
    CameraSystem &system = cameras(engine);
    const glm::vec3 front = engine.get<Camera>(other.id()).front;
    system.lookThrough(other.id());
    CHECK_NEAR(system.viewCamera()->position, glm::vec3(101, 2, 3), 1e-4f);
    CHECK_NEAR(system.viewCamera()->front, front, 1e-4f);
    CHECK_EQ(system.getActiveCamera(), camera); // still the game's

    fly(engine, glm::vec3(30, 5, 0));
    const Camera view = *system.viewCamera();
    system.alignWithView(other.id());
    CHECK_NEAR(engine.get<Camera>(other.id()).position, glm::vec3(-70, 5, 0), 1e-4f); // from its Transform
    system.alignWithView(camera);
    CHECK_NEAR(engine.get<Camera>(camera).position, view.position, 1e-4f);
    CHECK_NEAR(engine.get<Camera>(camera).yaw, view.yaw, 1e-4f);
    CHECK_NEAR(engine.get<Camera>(camera).pitch, view.pitch, 1e-4f);

    system.lookThrough(camera);
    CHECK(system.viewCamera() == engine.tryGet<Camera>(camera));
    CHECK(!system.editorHasOwnView());
  });
  whileEditing(engine, steps, frozen);
}

// The active camera's rig leaves it where it was aligned to, until the game runs
TEST_CASE(editor_view_aligns_a_camera_that_has_a_rig) {
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  engine.create("Followed", Desc("box").at(0, 0, 0));
  CameraRig rig;
  rig.target = "Followed";
  engine.getComponentManager().addInPlace<CameraRig>(camera, rig);
  GameEntity other = engine.create("Other Camera", Desc().at(0, 0, 0));
  Camera away;
  away.lookAt(glm::vec3(50, 9, 0), glm::vec3(0.0f));
  engine.getComponentManager().addInPlace<Camera>(other.id(), away);
  frozen->step([&engine, camera, other]() {
    cameras(engine).lookThrough(other.id());
    cameras(engine).alignWithView(camera);
  });
  for (int i = 0; i < 3; ++i)
    frozen->step([&engine, camera]() { CHECK_NEAR(engine.get<Camera>(camera).position, glm::vec3(50, 9, 0), 1e-4f); });
  whileEditing(engine, steps, frozen);
}

// The section's own buttons, and the outline of a camera that is selected
TEST_CASE(editor_view_buttons_of_the_camera_section) {
  const Entity camera = edited(engine);
  const auto frozen = testing::FrozenSteps::make();
  frozen->step([&engine, camera]() {
    engine.getSystemManager().getSystem<EditorUISystem>().selectOnly(camera);
    fly(engine, glm::vec3(30, 5, 0));
  });
  frozen->step([]() { testing::widgets::press("PropertiesScroll", {"Align with view##ce"}); });
  frozen->step([&engine, camera]() {
    CHECK_NEAR(engine.get<Camera>(camera).position, glm::vec3(30, 5, 0), 1e-4f);
    fly(engine, glm::vec3(0, 5, 30));
    testing::widgets::press("PropertiesScroll", {"Look through##ce"});
  });
  frozen->step([&engine, camera]() { CHECK(cameras(engine).viewCamera() == engine.tryGet<Camera>(camera)); });
  whileEditing(engine, steps, frozen);
}
