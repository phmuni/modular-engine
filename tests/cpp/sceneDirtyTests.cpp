// What makes a scene count as changed (the editor's "*"): an edit, and not what the engine works out by itself once the
// scene is open (a state machine starting its Animator and parameters, what follows a bone, a still mouse).

#include "components/animator.h"
#include "components/camera.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "testing.h"

namespace {
const char *kScene = "../tests/fixtures/scenes/derived_state.json";

// An edit as the editor makes one: between checkpoints, which tell the dirty state to look again
template <typename F> void edit(Engine &engine, F change) {
  engine.editing().beginCheckpoint();
  change();
  engine.editing().endCheckpoint();
}
} // namespace

TEST_CASE(scene_dirty_ignores_what_the_engine_derives) {
  engine.loadScene(kScene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  // The knight's model loads in the background: the machine starts (and makes its Animator) once it is there
  steps.until([&engine] { return engine.tryGet<Animator>(engine.find("Hero").id()) != nullptr; },
              "the state machine to start", 600);
  steps.step(10, [&engine] {
    CHECK(!engine.editing()
               .isSceneDirty()); // the Animator, the parameters at their initial values, the sword on the hand bone
    CHECK(engine.editing().dirtyScenes().empty());
  });
}

TEST_CASE(scene_dirty_still_sees_edits_of_derived_components) {
  engine.loadScene(kScene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.until([&engine] { return engine.tryGet<Animator>(engine.find("Hero").id()) != nullptr; },
              "the state machine to start", 600);
  steps.step(2, [&engine] {
    CHECK(!engine.editing().isSceneDirty());
    edit(engine, [&engine] { engine.find("Hero").setParam("block", true); }); // away from its initial value
    CHECK(engine.editing().isSceneDirty());
    edit(engine, [&engine] { engine.find("Hero").setParam("block", false); }); // back where the file has it
    CHECK(!engine.editing().isSceneDirty());
    edit(engine, [&engine] { engine.find("Hero").setPosition(glm::vec3(1.0f, 0.0f, 0.0f)); }); // an ordinary edit
    CHECK(engine.editing().isSceneDirty());
  });
}

// The free camera's look turns with the mouse; a still mouse leaves the angles as they were (-30 is not rewritten as
// 330, which would be the same view but a change to the scene)
TEST_CASE(camera_still_mouse_keeps_its_angles) {
  auto &cameraSystem = engine.getSystemManager().getSystem<CameraSystem>();
  Camera *camera = engine.tryGet<Camera>(cameraSystem.getActiveCamera());
  CHECK(camera != nullptr);
  if (!camera)
    return;
  camera->yaw = -27.9f;
  camera->pitch = -20.0f;
  engine.setToggle(Toggle::FreeCamera, true); // navigating: the camera reads the mouse each frame
  engine.setToggle(Toggle::CursorLock, true);
  steps.step(5, [&engine, &cameraSystem] {
    const Camera *camera = engine.tryGet<Camera>(cameraSystem.getActiveCamera());
    CHECK_NEAR(camera->yaw, -27.9f, 1e-4f);
    CHECK_NEAR(camera->pitch, -20.0f, 1e-4f);
    engine.setToggle(Toggle::CursorLock, false);
  });
}

// Still clamped, though: a pitch past straight up would turn the view over
TEST_CASE(camera_still_mouse_still_clamps_the_pitch) {
  auto &cameraSystem = engine.getSystemManager().getSystem<CameraSystem>();
  Camera *camera = engine.tryGet<Camera>(cameraSystem.getActiveCamera());
  CHECK(camera != nullptr);
  if (!camera)
    return;
  camera->pitch = 95.0f;
  engine.setToggle(Toggle::FreeCamera, true);
  engine.setToggle(Toggle::CursorLock, true);
  steps.step(3, [&engine, &cameraSystem] {
    CHECK_NEAR(engine.tryGet<Camera>(cameraSystem.getActiveCamera())->pitch, 89.9f, 1e-4f);
    engine.setToggle(Toggle::CursorLock, false);
  });
}

// The sword follows the hand bone, so its Transform is left out of the comparison: moving it is still an edit, through
// its place on the bone (Parent's local, which the Transform system works out from the move by the end of the frame,
// before the editor closes the edit on a later one)
TEST_CASE(scene_dirty_sees_a_bone_child_moved) {
  engine.loadScene(kScene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.until([&engine] { return engine.tryGet<Animator>(engine.find("Hero").id()) != nullptr; },
              "the state machine to start", 600);
  steps.step(2, [&engine] {
    CHECK(!engine.editing().isSceneDirty());
    engine.editing().beginCheckpoint();
    GameEntity sword = engine.find("Sword");
    sword.setPosition(sword.position() + glm::vec3(0.0f, 0.5f, 0.0f));
  });
  steps.step(1, [&engine] {
    engine.editing().endCheckpoint();
    CHECK(engine.editing().isSceneDirty());
    CHECK(engine.editing().canUndo()); // a step of its own
  });
}

// With no machine file to run, nothing drives the Animator: it is the scene's own, and an edit of it counts
TEST_CASE(scene_dirty_sees_the_animator_of_a_machine_without_a_file) {
  engine.loadScene("../tests/fixtures/scenes/derived_state_no_machine_file.json");
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(5, [&engine] {
    CHECK(!engine.editing().isSceneDirty());
    const Entity hero = engine.find("Hero").id();
    edit(engine, [&engine, hero] { engine.get<Animator>(hero).speed = 2.0f; });
    CHECK(engine.editing().isSceneDirty());
  });
}
