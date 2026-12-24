// Ragdolls: a character goes limp and falls by physics, the skeleton follows the bodies, and a blend brings it back to
// the animation. The model is the knight (assets/models/knight), scaled 0.8 and hung under a capsule like the example.

#include "components/animationStateMachine.h"
#include "components/characterController.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "systems/animation/animationSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <cmath>
#include <limits>
#include <memory>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kIdle = "../tests/fixtures/animators/footik_none.json";

glm::vec3 position(const glm::mat4 &m) { return glm::vec3(m[3]); }

struct Knight {
  GameEntity body, model;
};

Knight makeKnight(Engine &engine, const std::string &name, float x, float height = 0.95f) {
  GameEntity body = engine.create(name, Desc().at(x, height, 0).character());
  GameEntity model = engine.create(name + " Model", Desc(kKnight).at(x, height - 0.9f, 0).size(0.8f));
  model.setParent(body);
  model.setAnimator(kIdle);
  return {body, model};
}

void makeFloor(Engine &engine) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(80, 1, 80).body(BodyType::Static));
}

PhysicsSystem &physics(Engine &engine) { return engine.getSystemManager().getSystem<PhysicsSystem>(); }
RagdollSystem &ragdolls(Engine &engine) { return engine.getSystemManager().getSystem<RagdollSystem>(); }

const MeshAnimation &animationOf(Engine &engine, Entity entity) {
  const Model &model = engine.get<Model>(entity);
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

// A node's place in the world, from the joint matrices on screen
glm::vec3 nodeWorld(Engine &engine, Entity entity, const std::string &name) {
  const Skeleton &skeleton = animationOf(engine, entity).skeleton;
  const std::vector<glm::mat4> &joints =
      *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(entity);
  for (size_t j = 0; j < skeleton.jointNodes.size(); ++j)
    if (skeleton.nodes[skeleton.jointNodes[j]].name == name)
      return position(TransformSystem::calculateModelMatrix(engine.get<Transform>(entity)) * joints[j] *
                      glm::inverse(skeleton.inverseBind[j]));
  return glm::vec3(0.0f);
}

// The pieces of the ragdoll of a model: their frames in the world by bone name
std::vector<glm::mat4> framesOf(Engine &engine, Entity model) {
  std::vector<glm::mat4> frames;
  physics(engine).ragdollFrames(ragdolls(engine).physicsId(model), frames);
  return frames;
}
int boneIndex(Engine &engine, Entity model, const std::string &name) {
  const RagdollDescription *description = ragdolls(engine).description(model);
  for (size_t i = 0; i < description->bones.size(); ++i)
    if (description->bones[i].name == name)
      return static_cast<int>(i);
  return -1;
}
float fastest(Engine &engine, Entity model) {
  float most = 0.0f;
  for (const glm::vec3 &velocity : physics(engine).ragdollVelocities(ragdolls(engine).physicsId(model)))
    most = std::max(most, glm::length(velocity));
  return most;
}
} // namespace

TEST_CASE(ragdoll_falls_comes_to_rest_and_the_skeleton_follows_the_bodies) {
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 1.5f);
  auto baseline = std::make_shared<size_t>();
  steps.step(20, [&engine, baseline]() { *baseline = physics(engine).getTotalBodyCount(); });
  steps.step(1, [&engine, k, baseline]() mutable {
    CHECK(k.model.ragdoll(true));
    CHECK(k.model.isRagdoll());
    CHECK(k.body.isRagdoll()); // asked of the character too
    CHECK(ragdolls(engine).description(k.model.id())->bones.size() >= 12);
  });
  steps.step(2, [&engine, baseline]() {
    // The capsule's own body left the world and the ragdoll's pieces came in: 14 bones, a capsule less
    CHECK_EQ(physics(engine).getTotalBodyCount(),
             *baseline - 1 + ragdolls(engine).description(engine.find("K Model").id())->bones.size());
  });
  steps.seconds(1.0f, [&engine, k]() {
    // Falling and in one piece
    CHECK(physics(engine).ragdollSane(ragdolls(engine).physicsId(k.model.id()), 1000.0f));
  });
  steps.seconds(6.0f, [&engine, k]() {
    const Entity model = k.model.id();
    const int id = ragdolls(engine).physicsId(model);
    CHECK(physics(engine).ragdollSane(id, 1000.0f));
    CHECK(fastest(engine, model) < 0.1f);
    // The joints held: within a few degrees of their limits
    CHECK(physics(engine).ragdollLimitExcess(id) < 12.0f);
    // Lying on the floor: the hips are a hip's thickness above it, and nothing is below
    const std::vector<glm::mat4> frames = framesOf(engine, model);
    CHECK(position(frames[0]).y > 0.0f && position(frames[0]).y < 0.3f);
    for (const glm::mat4 &frame : frames)
      CHECK(position(frame).y > -0.05f);
    // The character went where the hips are
    CHECK_NEAR(k.body.position().x, position(frames[0]).x, 0.3f);
    CHECK_NEAR(k.body.position().z, position(frames[0]).z, 0.3f);
    // The skeleton on screen follows the bodies: a node is where its body's frame is, whole bone by whole bone
    for (const char *name : {"hips", "chest", "head", "upperarm.l", "lowerleg.r", "foot.l"})
      CHECK_NEAR(nodeWorld(engine, model, name), position(frames[boneIndex(engine, model, name)]), 2e-3f);
    // And what is not a bone follows its parent: the hand stays at the end of its forearm
    const glm::vec3 elbow = position(frames[boneIndex(engine, model, "lowerarm.l")]);
    const float reach = glm::length(nodeWorld(engine, model, "hand.l") - elbow);
    CHECK(reach > 0.15f && reach < 0.6f);
  });
}

TEST_CASE(ragdoll_ignores_an_impulse_that_is_not_finite) {
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 1.0f);
  steps.step(20, [&engine, k]() mutable {
    engine.get<CharacterController>(k.body.id()).velocity = glm::vec3(NAN, 0, 0); // what the pieces would start with
    CHECK(k.model.ragdoll(true));
    const int id = ragdolls(engine).physicsId(k.model.id());
    physics(engine).ragdollImpulse(id, glm::vec3(NAN, 0, 0), glm::vec3(0, 1, 0));
    physics(engine).ragdollImpulse(id, glm::vec3(0, 0, 50), glm::vec3(0, INFINITY, 0));
  });
  steps.step(20,
             [&engine, k]() { CHECK(physics(engine).ragdollSane(ragdolls(engine).physicsId(k.model.id()), 100.0f)); });
}

TEST_CASE(ragdoll_an_impulse_pushes_it_the_way_it_points) {
  makeFloor(engine);
  Knight pushed = makeKnight(engine, "Pushed", 0, 1.0f);
  Knight still = makeKnight(engine, "Still", 10, 1.0f);
  steps.step(20, [pushed, still]() mutable {
    RagdollOptions options;
    options.impulse = glm::vec3(0, 0, 150); // 150 kg * m/s on 70 kg: about 2 m/s, which the floor soon takes
    pushed.model.ragdoll(true, options);
    still.model.ragdoll(true);
  });
  steps.seconds(1.5f, [&engine, pushed, still]() {
    const glm::vec3 a = position(framesOf(engine, pushed.model.id())[0]) - glm::vec3(0, 0, 0);
    const glm::vec3 b = position(framesOf(engine, still.model.id())[0]) - glm::vec3(10, 0, 0);
    CHECK(a.z - b.z > 0.5f);           // along the push
    CHECK_NEAR(a.x - b.x, 0.0f, 0.4f); // not sideways
  });
}

TEST_CASE(ragdoll_off_blends_back_and_the_character_stands_where_the_hips_ended) {
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 1.0f);
  Knight control = makeKnight(engine, "Control", 10, 1.0f);
  auto hips = std::make_shared<glm::vec3>();
  steps.step(30, [k]() mutable {
    RagdollOptions o;
    o.impulse = glm::vec3(40, 0, 0);
    k.model.ragdoll(true, o);
  });
  steps.seconds(3.0f, [&engine, k, hips]() mutable {
    *hips = position(framesOf(engine, k.model.id())[0]);
    RagdollOptions options;
    options.blendBack = 0.6f;
    CHECK(k.model.ragdoll(false, options));
    CHECK(!k.model.isRagdoll());
    // The bodies are gone at once; the pose is still the ragdoll's
    CHECK_EQ(ragdolls(engine).physicsId(k.model.id()), 0);
  });
  steps.seconds(0.3f, [&engine, k, control]() {
    // Half way: neither the ragdoll's pose nor the animation's, and finite
    const auto &system = engine.getSystemManager().getSystem<AnimationSystem>();
    for (const glm::mat4 &joint : *system.getJointMatrices(k.model.id()))
      CHECK(std::isfinite(joint[3].x + joint[3].y + joint[3].z));
    CHECK(glm::length(nodeWorld(engine, k.model.id(), "head") - nodeWorld(engine, control.model.id(), "head") -
                      (k.body.position() - control.body.position())) > 0.05f);
  });
  steps.seconds(1.2f, [&engine, k, control, hips]() {
    // Back to the animation, standing on the ground where the hips were
    CHECK(k.body.onGround());
    CHECK_NEAR(k.body.position().x, hips->x, 0.15f);
    CHECK_NEAR(k.body.position().z, hips->z, 0.15f);
    CHECK_NEAR(k.body.position().y, control.body.position().y, 0.06f);
    const auto &system = engine.getSystemManager().getSystem<AnimationSystem>();
    const auto &a = *system.getJointMatrices(k.model.id());
    const auto &b = *system.getJointMatrices(control.model.id());
    float most = 0.0f;
    for (size_t j = 0; j < a.size(); ++j)
      for (int c = 0; c < 4; ++c)
        most = std::max(most, glm::length(a[j][c] - b[j][c]));
    CHECK_NEAR(most, 0.0f, 2e-3f);
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
  });
  // The character walks again
  auto from = std::make_shared<float>();
  steps.step(1, [k, from]() mutable { *from = k.body.position().x; });
  steps.step(1, [k]() mutable { k.body.move(glm::vec3(2, 0, 0)); });
  steps.step(30, [k, from]() mutable {
    k.body.move(glm::vec3(2, 0, 0));
    CHECK(k.body.position().x - *from > 0.5f);
  });
}

TEST_CASE(ragdoll_a_destroyed_character_leaves_no_bodies_and_cycles_do_not_leak) {
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 1.0f);
  Knight other = makeKnight(engine, "Other", 10, 1.0f);
  auto steady = std::make_shared<size_t>();
  steps.step(30, [&engine, steady]() { *steady = physics(engine).getTotalBodyCount(); });
  // Twenty cycles, with and without a blend, and a blow now and then
  for (int cycle = 0; cycle < 20; ++cycle) {
    steps.step(2, [k, cycle]() mutable {
      RagdollOptions options;
      if (cycle % 3 == 0)
        options.impulse = glm::vec3(30, 0, 0);
      k.model.ragdoll(true, options);
    });
    steps.step(8, [k, cycle]() mutable {
      RagdollOptions options;
      options.blendBack = cycle % 2 ? 0.1f : 0.0f;
      k.model.ragdoll(false, options);
    });
  }
  steps.seconds(1.0f, [&engine, steady]() {
    CHECK_EQ(physics(engine).getTotalBodyCount(), *steady); // every cycle gave back what it took
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
  });
  // Destroying the character in the middle of a ragdoll takes its bodies with it
  steps.step(1, [other]() mutable { other.model.ragdoll(true); });
  steps.step(5, [&engine, steady]() { CHECK(physics(engine).getTotalBodyCount() > *steady); });
  steps.step(1, [other]() mutable { other.body.destroy(); });
  steps.step(3, [&engine, steady]() {
    CHECK_EQ(physics(engine).getTotalBodyCount(), *steady - 1); // only the floor and the first knight's capsule
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
  });
}

TEST_CASE(ragdoll_an_entity_with_no_skinned_model_is_refused) {
  GameEntity box = engine.create("Box", Desc("box").at(0, 1, 0));
  steps.step(1, [box]() mutable {
    CHECK(!box.ragdoll(true));
    CHECK(!box.isRagdoll());
  });
}

TEST_CASE(ragdoll_pieces_collide_with_each_other_except_the_joined_ones) {
  // Lying on the floor, the pieces that may touch (an arm and the chest, a leg and the other leg) are not inside each
  // other: in the old model no two pieces collided and they came to rest about 13 cm into one another
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 1.5f);
  steps.step(10, [k]() mutable { CHECK(k.model.ragdoll(true)); });
  steps.seconds(4.0f, [&engine, k]() {
    const int id = ragdolls(engine).physicsId(k.model.id());
    CHECK(physics(engine).ragdollSane(id, 1000.0f));
    CHECK(physics(engine).ragdollSelfOverlap(id) < 0.02f);
    CHECK(fastest(engine, k.model.id()) < 0.2f); // at rest: the pieces do not fight each other
  });
}

TEST_CASE(ragdoll_a_character_walks_through_it_and_shoves_the_pieces) {
  // Another character walking over the body lying there neither stops nor climbs on it: it goes through at its height,
  // and the pieces it meets are pushed out of its way
  makeFloor(engine);
  Knight k = makeKnight(engine, "K", 0, 0.95f);
  auto before = std::make_shared<std::vector<glm::mat4>>();
  auto walker = std::make_shared<GameEntity>();
  auto highest = std::make_shared<float>(0.0f);
  steps.step(10, [k]() mutable { CHECK(k.model.ragdoll(true)); });
  steps.seconds(4.0f, [&engine, k, before, walker]() {
    *before = framesOf(engine, k.model.id());
    *walker = engine.create("Walker", Desc().at(-3, 0.95f, 0).character());
  });
  for (int i = 0; i < 180; ++i)
    steps.step(1, [&engine, walker, highest]() {
      engine.get<CharacterController>(walker->id()).move = glm::vec3(2.5f, 0, 0);
      *highest = std::max(*highest, walker->position().y);
    });
  steps.step(1, [&engine, k, before, walker, highest]() {
    CHECK(walker->position().x > 3.5f); // through
    CHECK(*highest < 1.0f);             // not over it: it stood at 0.9
    const std::vector<glm::mat4> after = framesOf(engine, k.model.id());
    float most = 0.0f;
    for (size_t i = 0; i < after.size(); ++i)
      most = std::max(most, glm::length(position(after[i]) - position((*before)[i])));
    CHECK(most > 0.15f); // shoved
    CHECK(physics(engine).ragdollSane(ragdolls(engine).physicsId(k.model.id()), 1000.0f));
  });
}

// What the ragdoll was made from may be gone when it is asked to stand up, in the frame it went
TEST_CASE(ragdoll_ends_without_the_character_it_had) {
  makeFloor(engine);
  Knight plain = makeKnight(engine, "Plain", 0.0f), orphan = makeKnight(engine, "Orphan", 5.0f);
  steps.step(5, [plain, orphan]() mutable {
    CHECK(plain.model.ragdoll(true));
    CHECK(orphan.model.ragdoll(true));
  });
  steps.step(20, [&engine, plain, orphan]() mutable {
    engine.removeComponent<CharacterController>(plain.body.id());
    plain.model.ragdoll(false);
    orphan.model.setParent(GameEntity());
    orphan.body.destroy();
    orphan.model.ragdoll(false);
  });
  steps.step(5, [plain, orphan] {
    CHECK(!plain.model.isRagdoll());
    CHECK(!orphan.model.isRagdoll());
  });
}

// A character turned, sized or placed by 0/0: the physics looked for the nearest pose inside the joints' limits for
// good
TEST_CASE(ragdoll_of_a_model_that_is_nowhere_does_not_freeze_the_game) {
  makeFloor(engine);
  const float nan = std::nanf(""), inf = std::numeric_limits<float>::infinity();
  int at = 0;
  for (const glm::vec3 &odd : {glm::vec3(nan), glm::vec3(inf, 1, 1), glm::vec3(1e30f)})
    for (int what = 0; what < 3; ++what, ++at) {
      GameEntity model = makeKnight(engine, "Odd" + std::to_string(at), 3.0f * static_cast<float>(at)).model;
      model.setParent(GameEntity());
      const bool finite = std::isfinite(glm::dot(odd, glm::vec3(1.0f)));
      steps.step(2, [model, odd, what]() mutable {
        if (what == 0)
          model.setRotation(odd);
        else if (what == 1)
          model.setScale(odd);
        else
          model.setPosition(odd);
      });
      steps.step(2, [model, finite]() mutable {
        const bool limp = model.ragdoll(true);
        CHECK(finite || !limp);
      });
    }
  steps.step(10, []() {});
}
