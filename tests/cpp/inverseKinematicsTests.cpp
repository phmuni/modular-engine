// Inverse kinematics: the two-bone and look-at solvers on their own, then foot IK and look-at on the knight: feet that
// stand on a step, a flat floor that changes nothing, the fade in the air, and a head that turns within its limit.

#include "components/animationStateMachine.h"
#include "components/characterController.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/animation/inverseKinematics.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <cmath>
#include <memory>

namespace {
using namespace InverseKinematics;

const std::string kKnight = "models/knight/knight.glb";
const std::string kFootIK = "../tests/fixtures/animators/footik.json";
const std::string kNoIK = "../tests/fixtures/animators/footik_none.json";

struct Knight {
  GameEntity body, model;
};

// A capsule with the knight under it, scaled 0.8, standing at (x, height, z) (the scene's setup)
Knight makeKnight(Engine &engine, const std::string &name, float x, float z, const std::string &machine,
                  float height = 1.0f) {
  GameEntity body = engine.create(name, Desc().at(x, height, z).character());
  GameEntity model = engine.create(name + " Model", Desc(kKnight).at(x, height - 0.9f, z).size(0.8f));
  model.setParent(body);
  model.setAnimator(machine);
  return {body, model};
}

const MeshAnimation &animationOf(Engine &engine, Entity entity) {
  const Model &model = engine.get<Model>(entity);
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

// A node's world matrix: its model-space one (the joint matrix times the inverse bind) in the entity's world
glm::mat4 nodeWorld(Engine &engine, Entity entity, const std::string &name) {
  const MeshAnimation &animation = animationOf(engine, entity);
  const std::vector<glm::mat4> &joints =
      *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(entity);
  const Skeleton &skeleton = animation.skeleton;
  for (size_t j = 0; j < skeleton.jointNodes.size(); ++j)
    if (skeleton.nodes[skeleton.jointNodes[j]].name == name) {
      const Transform &transform = engine.get<Transform>(entity);
      return TransformSystem::calculateModelMatrix(transform) * joints[j] * glm::inverse(skeleton.inverseBind[j]);
    }
  return glm::mat4(1.0f);
}
glm::vec3 nodePosition(Engine &engine, Entity entity, const std::string &name) {
  return glm::vec3(nodeWorld(engine, entity, name)[3]);
}

// A joint's skin matrix by the name of its node
glm::mat4 jointMatrix(Engine &engine, Entity entity, const std::string &name) {
  const Skeleton &skeleton = animationOf(engine, entity).skeleton;
  const std::vector<glm::mat4> &joints =
      *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(entity);
  for (size_t j = 0; j < skeleton.jointNodes.size(); ++j)
    if (skeleton.nodes[skeleton.jointNodes[j]].name == name)
      return joints[j];
  return glm::mat4(0.0f);
}

float mostDifferent(Engine &engine, Entity a, Entity b) {
  const auto &system = engine.getSystemManager().getSystem<AnimationSystem>();
  const auto &ja = *system.getJointMatrices(a);
  const auto &jb = *system.getJointMatrices(b);
  float most = 0.0f;
  for (size_t i = 0; i < ja.size(); ++i)
    for (int c = 0; c < 4; ++c)
      most = std::max(most, glm::length(ja[i][c] - jb[i][c]));
  return most;
}

AnimationSystem &animationSystem(Engine &engine) { return engine.getSystemManager().getSystem<AnimationSystem>(); }
} // namespace

// ---- The solvers ----

TEST_CASE(ik_two_bone_reaches_a_target_within_reach) {
  const glm::vec3 root(0, 1, 0), mid(0, 0.5f, 0.1f), end(0, 0, 0);
  const glm::vec3 target(0.3f, 0.35f, 0.25f);
  const TwoBoneSolution s = solveTwoBone(root, mid, end, target, glm::vec3(0, 0, 1));
  CHECK(s.reached);
  CHECK_NEAR(glm::length(s.endPosition - target), 0.0f, 1e-4f);
  // The bones keep their lengths
  CHECK_NEAR(glm::length(s.midPosition - root), glm::length(mid - root), 1e-4f);
  CHECK_NEAR(glm::length(s.endPosition - s.midPosition), glm::length(end - mid), 1e-4f);
  // And the rotations it hands back carry the bones there
  CHECK_NEAR(s.root * (mid - root) + root, s.midPosition, 1e-4f);
  CHECK_NEAR(s.mid * s.root * (end - mid) + s.midPosition, s.endPosition, 1e-4f);
}

TEST_CASE(ik_two_bone_clamps_an_unreachable_target_to_a_straight_limb) {
  const glm::vec3 root(0, 1, 0), mid(0, 0.5f, 0.1f), end(0, 0, 0);
  const glm::vec3 target(2, 1, 0);
  const TwoBoneSolution s = solveTwoBone(root, mid, end, target, glm::vec3(0, 0, 1));
  CHECK(!s.reached);
  const float reach = glm::length(mid - root) + glm::length(end - mid);
  CHECK_NEAR(glm::length(s.endPosition - root), reach, 1e-4f);
  // Straight: root, mid and end on the line toward the target
  const glm::vec3 direction = glm::normalize(target - root);
  CHECK_NEAR(glm::length(glm::cross(s.midPosition - root, direction)), 0.0f, 1e-4f);
  CHECK_NEAR(glm::length(glm::cross(s.endPosition - root, direction)), 0.0f, 1e-4f);
  CHECK(glm::dot(s.endPosition - root, direction) > 0.0f);
}

TEST_CASE(ik_two_bone_bends_toward_the_pole) {
  const glm::vec3 root(0, 1, 0), mid(0, 0.5f, 0.0f), end(0, 0, 0);
  const glm::vec3 target(0, 0.4f, 0);
  for (const glm::vec3 &pole : {glm::vec3(0, 0, 1), glm::vec3(0, 0, -1), glm::vec3(1, 0, 0), glm::vec3(-1, 0, 0)}) {
    const TwoBoneSolution s = solveTwoBone(root, mid, end, target, pole);
    CHECK_NEAR(glm::length(s.endPosition - target), 0.0f, 1e-4f);
    // The middle joint is off the root-target line on the pole's side
    CHECK(glm::dot(s.midPosition - glm::vec3(0, 0.7f, 0), pole) > 0.1f);
  }
  // No hint (zero, or along the line): it keeps the side the limb is bent to now
  const glm::vec3 bent(0, 0.5f, 0.15f);
  const TwoBoneSolution kept = solveTwoBone(root, bent, end, target, glm::vec3(0.0f));
  CHECK(kept.midPosition.z > 0.1f);
  const TwoBoneSolution along = solveTwoBone(root, bent, end, target, glm::vec3(0, 1, 0));
  CHECK(along.midPosition.z > 0.1f);
}

TEST_CASE(ik_two_bone_folded_and_degenerate_cases_stay_finite) {
  const glm::vec3 root(0, 1, 0), mid(0, 0.6f, 0.1f), end(0, 0.1f, 0);
  for (const glm::vec3 &target : {root, root + glm::vec3(0, -0.01f, 0), root + glm::vec3(0, 0.05f, 0), end}) {
    const TwoBoneSolution s = solveTwoBone(root, mid, end, target, glm::vec3(0, 0, 1));
    CHECK(std::isfinite(s.midPosition.x + s.midPosition.y + s.midPosition.z));
    CHECK(std::isfinite(s.endPosition.x + s.endPosition.y + s.endPosition.z));
    CHECK_NEAR(glm::length(s.midPosition - root), glm::length(mid - root), 1e-3f);
    CHECK_NEAR(glm::length(s.root), 1.0f, 1e-4f);
  }
  const TwoBoneSolution zero = solveTwoBone(root, root, root, root, glm::vec3(0, 0, 1)); // a limb with no length
  CHECK(std::isfinite(zero.endPosition.x));
}

TEST_CASE(ik_look_at_turns_toward_the_target_within_its_limit) {
  const glm::vec3 forward(0, 0, 1);
  const glm::vec3 toTarget = glm::normalize(glm::vec3(1, 0, 0));                  // 90 degrees away
  CHECK_NEAR(angleOf(lookAtTurn(forward, toTarget, 1.0f, 180.0f)), 90.0f, 1e-3f); // all the way
  CHECK_NEAR(angleOf(lookAtTurn(forward, toTarget, 1.0f, 35.0f)), 35.0f, 1e-3f);  // held to the limit
  CHECK_NEAR(angleOf(lookAtTurn(forward, toTarget, 0.5f, 180.0f)), 45.0f, 1e-3f); // half the weight
  CHECK_NEAR(angleOf(lookAtTurn(forward, toTarget, 0.0f, 180.0f)), 0.0f, 1e-3f);
  // The turn is toward the target: the forward ends up nearer to it, by exactly the angle turned
  const glm::vec3 turned = lookAtTurn(forward, toTarget, 1.0f, 35.0f) * forward;
  CHECK_NEAR(glm::degrees(std::acos(glm::dot(turned, toTarget))), 55.0f, 1e-2f);
  // Opposite directions turn about some axis, and straight ahead is no turn at all
  CHECK_NEAR(angleOf(lookAtTurn(forward, -forward, 1.0f, 180.0f)), 180.0f, 1e-3f);
  CHECK_NEAR(angleOf(lookAtTurn(forward, forward, 1.0f, 180.0f)), 0.0f, 1e-3f);
}

TEST_CASE(ik_ground_tilt_is_limited_and_smoothing_is_frame_rate_independent) {
  const glm::vec3 up(0, 1, 0);
  const glm::vec3 slope = glm::normalize(glm::vec3(0.5f, 1, 0));
  CHECK_NEAR(angleOf(groundTilt(up, slope, 90.0f)), glm::degrees(std::atan(0.5f)), 1e-3f);
  CHECK_NEAR(angleOf(groundTilt(up, slope, 10.0f)), 10.0f, 1e-3f);
  CHECK_NEAR(angleOf(groundTilt(up, up, 10.0f)), 0.0f, 1e-3f);
  // Two half steps chase as far as one whole one
  const float whole = smoothingFactor(8.0f, 1.0f / 30.0f);
  const float half = smoothingFactor(8.0f, 1.0f / 60.0f);
  CHECK_NEAR(1.0f - (1.0f - half) * (1.0f - half), whole, 1e-6f);
}

TEST_CASE(ik_humanoid_bones_are_found_by_name) {
  makeKnight(engine, "K", 0, 0, kNoIK);
  steps.step(1, [&engine]() {
    const GameEntity model = engine.find("K Model");
    const Skeleton &skeleton = animationOf(engine, model.id()).skeleton;
    const HumanoidRig rig = detectHumanoid(skeleton);
    CHECK(rig.hasLegs());
    CHECK_EQ(skeleton.nodes[rig.hips].name, std::string("hips"));
    CHECK_EQ(skeleton.nodes[rig.head].name, std::string("head"));
    CHECK_EQ(skeleton.nodes[rig.chest].name, std::string("chest"));
    CHECK_EQ(skeleton.nodes[rig.legs[0].foot].name, std::string("foot.l"));
    CHECK_EQ(skeleton.nodes[rig.legs[1].knee].name, std::string("lowerleg.r"));
    CHECK_EQ(skeleton.nodes[rig.arms[1].lower].name, std::string("lowerarm.r"));
  });
}

// ---- Foot IK on the knight ----

TEST_CASE(footik_plants_both_feet_on_a_step_and_lowers_the_pelvis) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  // A step under the knight's left foot (+X) and the middle (its edge is between the feet); the right foot has the
  // floor, 0.2 lower
  engine.create("Step", Desc("box").at(2.465f, 0.1f, 0).size(5.07f, 0.2f, 4).body(BodyType::Static));
  Knight on = makeKnight(engine, "On", 0.0f, 0.0f, kFootIK, 1.3f);
  // The same on flat ground, to measure the height of the ankle above the ground the animation has
  Knight flat = makeKnight(engine, "Flat", 20.0f, 0.0f, kFootIK, 1.0f);
  auto record = std::make_shared<std::vector<float>>();
  steps.seconds(2.0f, [&engine, on, flat]() {
    const float ankle = nodePosition(engine, flat.model.id(), "foot.l").y - 0.0f;
    const float left = nodePosition(engine, on.model.id(), "foot.l").y - 0.2f;  // above the step's top
    const float right = nodePosition(engine, on.model.id(), "foot.r").y - 0.0f; // above the floor
    CHECK(ankle > 0.03f && ankle < 0.2f);
    CHECK_NEAR(left, ankle, 0.025f);
    CHECK_NEAR(right, ankle, 0.025f);
    const auto info = animationSystem(engine).footIKInfo(on.model.id());
    CHECK(info.weight > 0.95f);
    CHECK(info.pelvisOffset < -0.1f); // 0.2 down for the foot on the floor, as far as the leg allows
    // The hips are lower than the flat knight's, relative to the capsule's base
    const float hipsOn = nodePosition(engine, on.model.id(), "hips").y - on.model.position().y;
    const float hipsFlat = nodePosition(engine, flat.model.id(), "hips").y - flat.model.position().y;
    CHECK(hipsOn < hipsFlat - 0.1f);
  });
  // With foot IK off in the state, the right foot hangs where the animation had it, 0.2 above the floor
  steps.step(1, [on]() mutable { on.model.setParam("off", true); });
  steps.seconds(1.5f, [&engine, on]() {
    CHECK(nodePosition(engine, on.model.id(), "foot.r").y > 0.2f + 0.05f);
    CHECK_NEAR(animationSystem(engine).footIKInfo(on.model.id()).weight, 0.0f, 0.01f);
  });
}

TEST_CASE(footik_changes_nothing_on_flat_ground) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  Knight with = makeKnight(engine, "With", 0, 0, kFootIK);
  Knight without = makeKnight(engine, "Without", 5, 0, kNoIK);
  steps.seconds(1.5f, [&engine, with, without]() {
    CHECK(animationSystem(engine).footIKInfo(with.model.id()).weight > 0.9f); // it is on...
    CHECK_NEAR(animationSystem(engine).footIKInfo(with.model.id()).pelvisOffset, 0.0f, 1e-3f);
    CHECK_NEAR(mostDifferent(engine, with.model.id(), without.model.id()), 0.0f,
               2e-3f); // ...and the pose is the animation's
  });
}

TEST_CASE(footik_fades_out_in_the_air_and_back_on_the_ground) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  Knight knight = makeKnight(engine, "K", 0, 0, kFootIK, 4.0f); // drops 3 units
  steps.seconds(0.2f, [&engine, knight]() {
    CHECK(!knight.body.onGround());
    CHECK(animationSystem(engine).footIKInfo(knight.model.id()).weight < 0.4f); // on its way out
  });
  steps.seconds(0.2f,
                [&engine, knight]() { CHECK(animationSystem(engine).footIKInfo(knight.model.id()).weight < 0.05f); });
  steps.until([knight]() { return knight.body.onGround(); }, "to land", 120);
  steps.seconds(1.0f,
                [&engine, knight]() { CHECK(animationSystem(engine).footIKInfo(knight.model.id()).weight > 0.95f); });
}

// ---- Look-at ----

namespace {
// The way the head faces in world space: its forward (+Z at rest, as the look-at takes it) through the head's pose
glm::vec3 headFacing(Engine &engine, Entity model) {
  const MeshAnimation &animation = animationOf(engine, model);
  const Skeleton &skeleton = animation.skeleton;
  const HumanoidRig rig = detectHumanoid(skeleton);
  std::vector<glm::mat4> restGlobals, restJoints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), restGlobals, restJoints);
  const glm::mat3 restRotation(glm::normalize(restGlobals[rig.head][0]), glm::normalize(restGlobals[rig.head][1]),
                               glm::normalize(restGlobals[rig.head][2]));
  const glm::vec3 local = glm::inverse(restRotation) * glm::vec3(0, 0, 1);
  const glm::mat4 world = nodeWorld(engine, model, "head");
  glm::mat3 now(glm::normalize(world[0]), glm::normalize(world[1]), glm::normalize(world[2]));
  return glm::normalize(now * local);
}
float angleBetween(const glm::vec3 &a, const glm::vec3 &b) {
  return glm::degrees(std::acos(glm::clamp(glm::dot(glm::normalize(a), glm::normalize(b)), -1.0f, 1.0f)));
}
} // namespace

TEST_CASE(lookat_turns_the_head_toward_a_point_within_the_limit_and_back_when_cleared) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  Knight looker = makeKnight(engine, "Looker", 0, 0, kNoIK);
  Knight control = makeKnight(engine, "Control", 5, 0, kNoIK);
  const glm::vec3 target(6.0f, 1.6f, 0.0f); // far to the side of the looker (facing +Z), at the head's height
  auto before = std::make_shared<float>();
  steps.seconds(0.5f, [&engine, looker, before, target]() mutable {
    *before = angleBetween(headFacing(engine, looker.model.id()), glm::vec3(1, 0, 0));
    CHECK(*before > 80.0f);
    LookAtOptions options;
    options.bones = {"head"};
    options.maxAngle = 40.0f;
    looker.model.lookAt(target, options);
    CHECK(looker.model.isLookingAt());
  });
  steps.seconds(1.0f, [&engine, looker, control, before]() {
    const glm::vec3 facing = headFacing(engine, looker.model.id());
    const glm::vec3 untouched = headFacing(engine, control.model.id());
    // It turned by the limit (40 degrees) toward the target: the angle to it fell by that much
    CHECK_NEAR(angleBetween(facing, untouched), 40.0f, 1.5f);
    const glm::vec3 toTarget = glm::vec3(6.0f, 1.6f, 0.0f) - nodePosition(engine, looker.model.id(), "head");
    CHECK(angleBetween(facing, toTarget) < angleBetween(untouched, toTarget) - 35.0f);
  });
  // Without the limit it faces the target, and the body below the head did not move
  steps.step(1, [looker]() mutable {
    LookAtOptions options;
    options.bones = {"head"};
    options.maxAngle = 180.0f;
    looker.model.lookAt(glm::vec3(6.0f, 1.6f, 0.0f), options);
  });
  steps.seconds(1.5f, [&engine, looker, control]() {
    const glm::vec3 toTarget = glm::vec3(6.0f, 1.6f, 0.0f) - nodePosition(engine, looker.model.id(), "head");
    CHECK(angleBetween(headFacing(engine, looker.model.id()), toTarget) < 4.0f);
    for (const char *name : {"hips", "spine", "chest", "upperarm.l"})
      CHECK_NEAR(glm::vec3(jointMatrix(engine, looker.model.id(), name)[3]),
                 glm::vec3(jointMatrix(engine, control.model.id(), name)[3]), 1e-4f);
  });
  // Let go: it eases out and the pose is the animation's again
  steps.step(1, [looker]() mutable { looker.model.stopLookAt(); });
  steps.step(1, [looker]() { CHECK(!looker.model.isLookingAt()); });
  steps.seconds(2.0f, [&engine, looker, control]() {
    CHECK_NEAR(mostDifferent(engine, looker.model.id(), control.model.id()), 0.0f, 1e-3f);
  });
}

TEST_CASE(lookat_follows_an_entity_and_shares_the_turn_among_its_bones) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
  Knight looker = makeKnight(engine, "Looker", 0, 0, kNoIK);
  Knight control = makeKnight(engine, "Control", 5, 0, kNoIK);
  GameEntity marker = engine.create("Marker", Desc("sphere").at(3, 1.6f, 3).size(0.2f));
  steps.step(30, [looker, marker]() mutable {
    LookAtOptions options;
    options.bones = {"spine", "chest", "head"};
    options.maxAngle = 90.0f;
    looker.model.lookAt(marker, options);
  });
  steps.seconds(1.5f, [&engine, looker, control, marker]() mutable {
    // All three bones turned: the spine and the chest too, not only the head
    for (const char *name : {"spine", "chest", "head"})
      CHECK(glm::length(jointMatrix(engine, looker.model.id(), name)[0] -
                        jointMatrix(engine, control.model.id(), name)[0]) > 0.01f);
    const glm::vec3 toMarker = marker.position() - nodePosition(engine, looker.model.id(), "head");
    CHECK(angleBetween(headFacing(engine, looker.model.id()), toMarker) < 5.0f);
    marker.setPosition(glm::vec3(-3, 1.6f, 3)); // it follows the entity as it moves
  });
  steps.seconds(1.5f, [&engine, looker, marker]() {
    const glm::vec3 toMarker = marker.position() - nodePosition(engine, looker.model.id(), "head");
    CHECK(angleBetween(headFacing(engine, looker.model.id()), toMarker) < 5.0f);
  });
}
