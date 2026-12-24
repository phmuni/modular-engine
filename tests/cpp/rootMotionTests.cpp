// Root motion: a clip whose root bone moves takes the character with it instead of sliding the mesh away from the
// body. The model is tests/fixtures/models/rootwalker.glb (tools/generateRootMotionTestModel.py): "Walk" moves its
// root exactly 2 units along +Z in one second, "Idle" stays in place, "Spin" turns the root 90 degrees, "Drift" moves
// it 1 along X and 2 up. The machines are tests/fixtures/animators/rootmotion*.json: `mode` picks the state.

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/clipSampling.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <memory>
#include <vector>

namespace {
const std::string kWalker = "../tests/fixtures/models/rootwalker.glb";
const std::string kMachine = "../tests/fixtures/animators/rootmotion.json";
const std::string kFading = "../tests/fixtures/animators/rootmotion_fade.json";

// The values of `mode`, in the order of the states in the file
constexpr float Idle = 0, Walk = 1, WalkHalf = 2, WalkOff = 3, Spin = 4, SpinKeep = 5, Mix = 6, Back = 7, Once = 8,
                Drift = 9;

struct Walker {
  GameEntity body;  // the capsule
  GameEntity model; // the animated model, its child
};

// A capsule on a floor with the animated model as its child, the way the knight is put together
Walker makeWalker(Engine &engine, const std::string &machine = kMachine, bool agent = false) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  Desc description = Desc().at(0, 0.9f, 0).character();
  if (agent) {
    NavAgent settings;
    settings.faceMovement = false; // so that the capsule's turn (and with it where the clip goes) is the test's
    description.agent(settings);
  }
  GameEntity body = engine.create("Body", description);
  GameEntity model = engine.create("Model", Desc(kWalker).at(0, 0, 0));
  model.setParent(body);
  if (!machine.empty())
    model.setAnimator(machine);
  return {body, model};
}

const MeshAnimation &animationOf(Engine &engine, Entity entity) {
  const Model &model = engine.get<Model>(entity);
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

// Where the Root joint (the first) is in the model's space this frame
glm::mat4 rootOf(Engine &engine, Entity entity) {
  const auto &system = engine.getSystemManager().getSystem<AnimationSystem>();
  const std::vector<glm::mat4> *joints = system.getJointMatrices(entity);
  return (*joints)[0] * glm::inverse(animationOf(engine, entity).skeleton.inverseBind[0]);
}

// The same, fed to a step that runs every frame until it returns true
template <typename Fn> void everyFrame(testing::Steps &steps, int frames, Fn fn) {
  auto count = std::make_shared<int>(0);
  steps.until(
      [count, frames, fn]() mutable {
        fn(*count);
        return ++*count >= frames;
      },
      "the frames to pass", frames + 5);
}
} // namespace

TEST_CASE(rootmotion_the_character_moves_two_units_per_loop_and_the_mesh_stays_on_it) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Walk);
  steps.step(5, []() {});
  auto start = std::make_shared<glm::vec3>();
  steps.step(1, [walker, start]() { *start = walker.body.position(); });
  steps.step(120, [&engine, walker, start]() { // two loops: the wrap is crossed twice
    const glm::vec3 moved = walker.body.position() - *start;
    CHECK_NEAR(moved.z, 4.0f, 0.04f);
    CHECK_NEAR(moved.x, 0.0f, 0.01f);
    CHECK_NEAR(walker.body.position().y, 0.9f, 0.05f); // the ground and gravity are the controller's
    // The mesh did not slide off: the model is where it was on the capsule, and the root bone is at the origin
    CHECK_NEAR(walker.model.position() - walker.body.position(), glm::vec3(0, -0.9f, 0), 0.02f);
    CHECK_NEAR(glm::vec3(rootOf(engine, walker.model.id())[3]), glm::vec3(0), 1e-4f);
    CHECK(walker.model.rootMotionActive());
    CHECK(walker.body.rootMotionActive()); // asked of the character too
    CHECK_NEAR(walker.model.rootMotionDelta().z, 2.0f / 60.0f, 0.004f);
    CHECK_NEAR(walker.body.rootMotionDelta().z, 2.0f / 60.0f, 0.004f);
  });
}

TEST_CASE(rootmotion_off_leaves_the_body_and_the_pose_as_they_were) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", WalkOff);
  steps.step(40, [&engine, walker]() {
    CHECK_NEAR(walker.body.position().z, 0.0f, 0.01f);
    CHECK(!walker.model.rootMotionActive());
    CHECK(!walker.body.rootMotionActive());
    CHECK_EQ(walker.model.rootMotionDelta(), glm::vec3(0));
    // The pose is the clip's own, as sampled: the root has gone along with it
    const Entity id = walker.model.id();
    const MeshAnimation &animation = animationOf(engine, id);
    const Animator &animator = engine.get<Animator>(id);
    CHECK(!animator.rootMotion.enabled);
    std::vector<NodePose> pose;
    ClipSampling::sample(animation, animation.clips[animation.findClip("Walk")], animator.time, pose);
    std::vector<glm::mat4> globals, joints;
    SkeletonPose::jointMatrices(animation.skeleton, pose, globals, joints);
    const auto &shown = *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(id);
    for (size_t j = 0; j < joints.size(); ++j)
      CHECK_NEAR(glm::vec3(shown[j][3]), glm::vec3(joints[j][3]), 1e-5f);
    CHECK(animator.time > 0.5f);
    CHECK_NEAR(glm::vec3(rootOf(engine, id)[3]).z, animator.time * 2.0f, 1e-3f);
  });
}

TEST_CASE(rootmotion_scale_scales_the_movement) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", WalkHalf);
  steps.step(3, []() {});
  auto start = std::make_shared<float>();
  steps.step(1, [walker, start]() { *start = walker.body.position().z; });
  steps.step(120, [walker, start]() { CHECK_NEAR(walker.body.position().z - *start, 2.0f, 0.03f); });
}

TEST_CASE(rootmotion_a_blend_moves_by_the_share_of_the_moving_clip) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mix", 0.25f);
  walker.model.setParam("mode", Mix);
  steps.step(3, []() {});
  auto start = std::make_shared<float>();
  steps.step(1, [walker, start]() { *start = walker.body.position().z; });
  steps.step(120, [&engine, walker, start]() {
    CHECK_NEAR(walker.body.position().z - *start, 1.0f, 0.03f); // 25% of Walk's 4 units
    // The root of the pose is held where the clips start
    CHECK_NEAR(glm::vec3(rootOf(engine, walker.model.id())[3]), glm::vec3(0), 1e-4f);
  });
}

TEST_CASE(rootmotion_crossfades_in_and_out_move_smoothly) {
  Walker walker = makeWalker(engine, kFading);
  auto trail = std::make_shared<std::vector<float>>();
  // Idle, then a half second fade into Walk, a second of Walk, and a half second fade back into Idle
  everyFrame(steps, 20, [walker, trail](int) { trail->push_back(walker.body.position().z); });
  steps.step(1, [walker]() mutable { walker.model.setParam("mode", Walk); });
  everyFrame(steps, 90, [walker, trail](int) { trail->push_back(walker.body.position().z); });
  steps.step(1, [walker]() mutable { walker.model.setParam("mode", Idle); });
  everyFrame(steps, 90, [walker, trail](int) { trail->push_back(walker.body.position().z); });
  steps.step(1, [walker, trail]() {
    float biggest = 0.0f, smallest = 1.0f;
    for (size_t i = 1; i < trail->size(); ++i) {
      const float step = (*trail)[i] - (*trail)[i - 1];
      biggest = std::max(biggest, step);
      smallest = std::min(smallest, step);
    }
    CHECK(biggest <= 2.0f / 60.0f + 0.004f); // never faster than the clip, so no jump anywhere
    CHECK(smallest >= -0.004f);              // and never backward
    // The fade in covers 0.5 s of a ramp up (0.5 units), the second of Walk 2 units and the fade out the ramp down
    CHECK_NEAR(trail->back(), 0.5f + 2.0f + 0.5f, 0.15f);
    CHECK(!walker.model.rootMotionActive());
    // Standing again: no more movement in the last frames
    CHECK_NEAR(trail->back() - (*trail)[trail->size() - 10], 0.0f, 0.005f);
  });
}

TEST_CASE(rootmotion_a_clock_going_backward_moves_the_character_backward) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Back);
  steps.step(3, []() {});
  auto start = std::make_shared<float>();
  steps.step(1, [walker, start]() { *start = walker.body.position().z; });
  steps.step(120, [walker, start]() { CHECK_NEAR(walker.body.position().z - *start, -4.0f, 0.04f); });
}

TEST_CASE(rootmotion_a_clip_that_ends_stops_the_character_but_keeps_it_in_charge) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Once);
  steps.step(90, [walker]() mutable {
    CHECK_NEAR(walker.body.position().z, 2.0f, 0.04f); // one pass, then it stands at the end of the clip
    CHECK(walker.model.rootMotionActive());            // the state still has root motion
    walker.body.move(glm::vec3(0, 0, -3));             // ...so this goes nowhere
  });
  steps.step(30, [walker]() { CHECK_NEAR(walker.body.position().z, 2.0f, 0.06f); });
}

TEST_CASE(rootmotion_a_wall_stops_the_character) {
  Walker walker = makeWalker(engine);
  engine.create("Wall", Desc("box").at(0, 1.5f, 3.5f).size(10, 3, 1).body(BodyType::Static)); // its face is at z = 3
  walker.model.setParam("mode", Walk);
  steps.step(240, [walker]() {
    CHECK(walker.body.position().z < 2.7f);
    CHECK(walker.body.position().z > 2.4f); // up to it: radius 0.35 short of the face
  });
}

TEST_CASE(rootmotion_the_vertical_part_of_the_root_is_not_taken) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Drift);
  steps.step(60, []() {});
  auto start = std::make_shared<glm::vec3>();
  steps.step(1, [walker, start]() { *start = walker.body.position(); });
  steps.step(60, [&engine, walker, start]() {
    const glm::vec3 moved = walker.body.position() - *start;
    CHECK_NEAR(moved.x, 1.0f, 0.03f);
    CHECK_NEAR(moved.y, 0.0f, 0.05f); // the two units up stayed in the pose, which is held where it starts: none
    // ...it is the pose's: the root goes up with the clip, and sideways it is held at the origin
    const glm::vec3 root = rootOf(engine, walker.model.id())[3];
    CHECK_NEAR(root.y, engine.get<Animator>(walker.model.id()).time * 2.0f, 1e-3f);
    CHECK_NEAR(root.x, 0.0f, 1e-4f);
  });
}

TEST_CASE(rootmotion_the_turn_goes_to_the_character_when_asked_and_stays_in_the_pose_when_not) {
  Walker turning = makeWalker(engine);
  turning.model.setParam("mode", Spin);
  steps.step(60, [&engine, turning]() {
    // The turn is the capsule's, a quarter of a circle a second; the root bone stays unturned in the pose
    CHECK_NEAR(turning.body.rotation().y, 90.0f, 2.0f);
    const glm::mat4 root = rootOf(engine, turning.model.id());
    CHECK_NEAR(glm::vec3(root[0]), glm::vec3(1, 0, 0), 1e-3f);
  });
}

TEST_CASE(rootmotion_without_rotation_the_turn_stays_in_the_pose) {
  Walker keeping = makeWalker(engine);
  keeping.model.setParam("mode", SpinKeep);
  steps.step(30, [&engine, keeping]() {
    CHECK_NEAR(keeping.body.rotation().y, 0.0f, 0.01f);
    const glm::mat4 root = rootOf(engine, keeping.model.id());
    CHECK(std::abs(root[0].z) > 0.3f); // half way through a quarter turn: sin(22.5..45 degrees)
  });
}

TEST_CASE(rootmotion_moves_the_entitys_own_transform_without_a_character) {
  GameEntity model = engine.create("Model", Desc(kWalker).at(1, 0, 0));
  model.setAnimator(kMachine);
  model.setParam("mode", Walk);
  steps.step(3, []() {});
  auto start = std::make_shared<glm::vec3>();
  steps.step(1, [model, start]() { *start = model.position(); });
  steps.step(120, [model, start]() {
    CHECK_NEAR(model.position() - *start, glm::vec3(0, 0, 4.0f), 0.04f);
    CHECK(model.rootMotionActive());
  });
}

TEST_CASE(rootmotion_follows_the_scale_and_the_turn_of_the_model_entity) {
  // The delta goes through the model's world transform: scaled by 2 and turned a quarter, +Z is +X and doubles
  GameEntity model = engine.create("Model", Desc(kWalker).at(0, 0, 0).size(2.0f));
  model.setRotation(glm::vec3(0, 90, 0));
  model.setAnimator(kMachine);
  model.setParam("mode", Walk);
  steps.step(3, []() {});
  auto start = std::make_shared<glm::vec3>();
  steps.step(1, [model, start]() { *start = model.position(); });
  steps.step(60, [model, start]() { CHECK_NEAR(model.position() - *start, glm::vec3(4.0f, 0, 0), 0.06f); });
}

TEST_CASE(rootmotion_owns_the_horizontal_move_while_it_is_active_and_gives_it_back) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Walk);
  steps.step(4, []() {}); // the machine takes a frame or two to enter the state
  // A script (here, the test) pushes sideways every frame: it is overridden while the clip's root moves the character
  everyFrame(steps, 60, [walker](int) mutable { walker.body.move(glm::vec3(5, 0, 0)); });
  steps.step(1, [walker]() mutable {
    CHECK_NEAR(walker.body.position().x, 0.0f, 0.01f);
    CHECK(walker.body.position().z > 1.0f);
    CHECK(walker.body.rootMotionActive());
    walker.model.setParam("mode", Idle);
  });
  everyFrame(steps, 30, [walker](int) mutable { walker.body.move(glm::vec3(5, 0, 0)); });
  steps.step(1, [walker]() {
    CHECK(!walker.body.rootMotionActive());
    CHECK(walker.body.position().x > 1.0f); // and now the push counts
  });
}

TEST_CASE(rootmotion_a_nav_agents_walk_is_replaced_while_it_lasts) {
  Walker walker = makeWalker(engine, kMachine, true);
  steps.step(3, [&engine, walker]() mutable {
    CHECK(engine.navigation().build(glm::vec3(-20, -1, -20), glm::vec3(20, 6, 20)));
    CHECK(walker.body.moveTo(glm::vec3(8, 0, 0)));
    walker.model.setParam("mode", Walk);
  });
  steps.step(40, [walker]() {
    CHECK_EQ(walker.body.agentState(), std::string("moving")); // it still wants to go there
    CHECK_NEAR(walker.body.position().x, 0.0f, 0.02f);         // but the clip carries it along Z
    CHECK(walker.body.position().z > 1.0f);
    CHECK(walker.body.rootMotionActive());
  });
  steps.step(1, [walker]() mutable { walker.model.setParam("mode", Idle); });
  steps.seconds(1.5f, [walker]() {
    CHECK(!walker.body.rootMotionActive());
    CHECK(walker.body.position().x > 0.5f); // and now the agent walks
  });
}

TEST_CASE(rootmotion_a_manual_play_can_have_it) {
  Walker walker = makeWalker(engine, "");
  walker.model.play("Walk", 0.0f, true, RootMotion{true, 1.0f, false});
  steps.step(3, []() {});
  auto start = std::make_shared<float>();
  steps.step(1, [walker, start]() { *start = walker.body.position().z; });
  steps.step(60, [&engine, walker, start]() {
    CHECK_NEAR(walker.body.position().z - *start, 2.0f, 0.03f);
    CHECK_NEAR(glm::vec3(rootOf(engine, walker.model.id())[3]), glm::vec3(0), 1e-4f);
  });
  steps.step(1, [walker]() mutable { walker.model.play("Walk", 0.0f, true); }); // the same clip, now without
  steps.step(2, []() {});
  steps.step(1, [walker]() { CHECK(!walker.model.rootMotionActive()); });
}

// The example knight: the dodge is Dodge_Forward with root motion, and the capsule goes about as far as the script's
// push used to (1.2 units) with the mesh still on it
TEST_CASE(rootmotion_the_knights_dodge_moves_the_capsule_with_the_mesh_on_it) {
  engine.loadGameLayer("../assets/games/knight/game.json");
  engine.loadScene("../assets/games/knight/scenes/character.json");
  steps.until([&engine]() { return !engine.isLoadingScene() && engine.find("Knight Model").valid(); },
              "the scene to load", 300);
  auto start = std::make_shared<glm::vec3>();
  auto offset = std::make_shared<glm::vec3>();
  steps.step(30, [&engine, start, offset]() {
    GameEntity knight = engine.find("Knight"), model = engine.find("Knight Model");
    *start = knight.position();
    *offset = model.position() - knight.position();
    model.trigger("dodge");
  });
  auto sawOffset = std::make_shared<bool>(true);
  everyFrame(steps, 40, [&engine, offset, sawOffset](int) {
    GameEntity knight = engine.find("Knight"), model = engine.find("Knight Model");
    if (glm::distance(model.position() - knight.position(), *offset) > 0.02f)
      *sawOffset = false;
  });
  steps.step(30, [&engine, start, offset, sawOffset]() {
    GameEntity knight = engine.find("Knight");
    CHECK(*sawOffset);
    const float moved = glm::length(glm::vec2(knight.position().x - start->x, knight.position().z - start->z));
    printf("[rootmotion] the dodge moved the capsule %.3f\n", moved);
    CHECK_NEAR(moved, 1.2f, 0.15f);
    CHECK_EQ(engine.find("Knight Model").animationState(), std::string("locomotion"));
  });
}

// Frames of uneven lengths, as a display that is not in step with the game gives them: the capsule goes on at the
// clip's own speed (2 a second) in each of them, instead of by fits and starts
static void walkInUnevenFrames(Engine &engine, testing::Steps &steps, float shorter, float longer) {
  Walker walker = makeWalker(engine);
  walker.model.setParam("mode", Walk);
  engine.physics().setInterpolation(true);
  auto last = std::make_shared<glm::vec3>();
  steps.step(20, []() {});
  everyFrame(steps, 90, [&engine, walker, last, shorter, longer](int i) {
    const float length = i % 2 ? shorter : longer;
    engine.getSystemManager().getSystem<TimeSystem>().setFixedStep(length); // of the next frame
    const glm::vec3 position = walker.body.position();
    // What is seen here is the move of the frame before this one, whose length was set two calls ago
    if (i > 12)
      CHECK_NEAR(glm::length(position - *last) / length, 2.0f, 0.02f);
    *last = position;
  });
}

TEST_CASE(rootmotion_keeps_its_speed_in_uneven_frames_around_60_a_second) {
  walkInUnevenFrames(engine, steps, 0.0145f, 0.0188f);
}

TEST_CASE(rootmotion_keeps_its_speed_in_uneven_frames_around_144_a_second) {
  walkInUnevenFrames(engine, steps, 0.0045f, 0.0094f);
}
