// The ragdoll of a skeleton that is not a humanoid (describeRagdoll of a MeshAnimation): what it is made of, for an
// animal made by hand, and the tentacle falling, coming to rest and getting up. A person's is ragdollTests.cpp.

#include "components/animator.h"
#include "components/model.h"
#include "components/ragdoll.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "systems/animation/animationSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <nlohmann/json.hpp>

namespace {
using JointKind = RagdollBoneDescription::Joint;
const glm::vec3 kLow(-0.5f, 0.0f, -1.3f), kHigh(0.5f, 2.0f, 1.6f);

// A trunk with a neck and one hind leg bent at the knee, the thigh forward and the shin back
struct Animal {
  MeshAnimation animation;
  int node(const std::string &name, int parent, glm::vec3 at) {
    SkeletonNode added;
    added.name = name;
    added.parent = parent;
    added.translation = at;
    Skeleton &skeleton = animation.skeleton;
    skeleton.nodes.push_back(added);
    skeleton.order.push_back(static_cast<int>(skeleton.nodes.size()) - 1);
    skeleton.jointNodes.push_back(skeleton.order.back());
    skeleton.inverseBind.push_back(glm::mat4(1.0f));
    animation.skinJointCount = skeleton.jointNodes.size();
    return skeleton.order.back();
  }
  void tube(int owner, glm::vec3 from, glm::vec3 to, float radius) {
    const glm::vec3 axis = glm::normalize(to - from);
    const glm::vec3 u = glm::normalize(glm::cross(axis, glm::vec3(0.3f, 0.5f, 0.81f))), v = glm::cross(axis, u);
    for (int i = 0; i < 12; ++i)
      for (int k = 0; k < 8; ++k) {
        const float angle = 0.7853982f * static_cast<float>(k);
        animation.bodyPoints.push_back(
            {glm::mix(from, to, static_cast<float>(i) / 11.0f) + (u * std::cos(angle) + v * std::sin(angle)) * radius,
             owner, false});
      }
  }
  Animal() {
    const int trunk = node("trunk", -1, {0, 1, 0});
    const int neck = node("neck", trunk, {0, 0, 1});
    const int thigh = node("thigh", trunk, {0.2f, 0, -0.8f});
    const int shin = node("shin", thigh, {0, -0.5f, 0.3f});
    tube(trunk, {0, 1, -1}, {0, 1, 1}, 0.3f);
    tube(neck, {0, 1, 1}, {0, 1.9f, 1}, 0.12f);
    tube(thigh, {0.2f, 1, -0.8f}, {0.2f, 0.5f, -0.5f}, 0.08f);
    tube(shin, {0.2f, 0.5f, -0.5f}, {0.2f, 0.0f, -0.8f}, 0.06f);
  }
};

const RagdollBoneDescription *boneOf(const RagdollDescription &description, const std::string &name) {
  for (const RagdollBoneDescription &bone : description.bones)
    if (bone.name == name)
      return &bone;
  return nullptr;
}

RagdollSystem &ragdolls(Engine &engine) { return engine.getSystemManager().getSystem<RagdollSystem>(); }
PhysicsSystem &physics(Engine &engine) { return engine.getSystemManager().getSystem<PhysicsSystem>(); }

std::vector<glm::mat4> framesOf(Engine &engine, Entity model) {
  std::vector<glm::mat4> frames;
  physics(engine).ragdollFrames(ragdolls(engine).physicsId(model), frames);
  return frames;
}
} // namespace

TEST_CASE(ragdoll_of_any_skeleton_comes_from_its_mesh) {
  const Animal animal;
  const RagdollDescription description = describeRagdoll(animal.animation, kLow, kHigh, nullptr);
  CHECK(description.valid());
  CHECK(!description.humanoid);
  CHECK_EQ(description.bones.size(), size_t(4));
  const RagdollBoneDescription *trunk = boneOf(description, "trunk"), *neck = boneOf(description, "neck"),
                               *shin = boneOf(description, "shin");
  CHECK(trunk && neck && shin);
  if (!trunk || !neck || !shin)
    return;
  CHECK_EQ(trunk->parent, -1);
  CHECK(trunk->joint == JointKind::None);
  CHECK(neck->joint == JointKind::SwingTwist);
  CHECK_EQ(description.bones[static_cast<size_t>(shin->parent)].name, std::string("thigh"));
  // Around the mesh, not from the joint on: the trunk's is in the middle of it
  CHECK_NEAR(trunk->length, 2.0f, 0.1f);
  CHECK_NEAR(glm::length(trunk->offset + trunk->direction * (trunk->length * 0.5f)), 0.0f, 0.05f);
  CHECK(trunk->radius < 0.3f && trunk->radius > 0.2f); // thinner than the mesh
  // The mass by the volume, all of it, and nothing too light for its joint
  float total = 0.0f, least = 1e9f;
  for (const RagdollBoneDescription &bone : description.bones) {
    total += bone.mass;
    least = std::min(least, bone.mass);
  }
  CHECK_NEAR(total, 70.0f, 1e-2f);
  CHECK(trunk->mass > 10.0f * neck->mass);
  CHECK(least >= trunk->mass * 0.02f - 1e-4f);

  CHECK(!describeRagdoll(MeshAnimation(), kLow, kHigh, nullptr).valid());
  CHECK(!describeRagdoll(MeshAnimation(), kLow, kHigh, nullptr).error.empty());
}

TEST_CASE(ragdoll_of_any_skeleton_takes_the_files_changes) {
  const Animal animal;
  const nlohmann::json file = nlohmann::json::parse(R"({"mass": 30, "bones": {
    "shin": {"joint": "hinge"}, "neck": {"swing": 10, "twist": [-5, 6], "radius": 0.05, "mass": 2}}})");
  RagdollDescription description = describeRagdoll(animal.animation, kLow, kHigh, &file);
  const RagdollBoneDescription *shin = boneOf(description, "shin"), *neck = boneOf(description, "neck");
  CHECK(shin && neck);
  if (!shin || !neck)
    return;
  CHECK_NEAR(description.mass, 30.0f, 1e-4f);
  CHECK_NEAR(neck->swingNormal, 10.0f, 1e-4f);
  CHECK_NEAR(neck->twistMax, 6.0f, 1e-4f);
  CHECK_NEAR(neck->radius, 0.05f, 1e-5f);
  CHECK_NEAR(neck->mass, 2.0f, 1e-5f);
  // The knee folds the way it is bent at rest (the shin goes further back) and straightens, but not past straight
  CHECK(shin->joint == JointKind::Hinge);
  const float bent = 2.0f * glm::degrees(std::atan2(0.3f, 0.5f));
  CHECK_NEAR(shin->flexMin, -bent, 4.0f);
  CHECK_NEAR(shin->flexMax, 145.0f - bent, 4.0f);
  const glm::vec3 folded = glm::angleAxis(glm::radians(30.0f), shin->hingeAxis) * shin->direction;
  CHECK(folded.z < shin->direction.z - 0.1f);

  // A bone left out: what hung from it hangs from the one above. The root stays
  const nlohmann::json without =
      nlohmann::json::parse(R"({"bones": {"thigh": {"skip": true}, "trunk": {"skip": true}}})");
  description = describeRagdoll(animal.animation, kLow, kHigh, &without);
  CHECK_EQ(description.bones.size(), size_t(3));
  shin = boneOf(description, "shin");
  CHECK(shin && description.bones[static_cast<size_t>(shin->parent)].name == "trunk");

  const nlohmann::json wrong = nlohmann::json::parse(R"({"bones": {"neck": {"radius": "thick"}}})");
  CHECK(!describeRagdoll(animal.animation, kLow, kHigh, &wrong).valid());
}

// Two skeletons in one file: the bodies are still one ragdoll, of the bigger one, parents first
TEST_CASE(ragdoll_of_a_skeleton_with_two_roots_is_one) {
  Animal small;
  Animal animal;
  // A lone root before the animal in the list
  MeshAnimation both;
  both.skeleton.nodes.push_back(SkeletonNode());
  both.skeleton.nodes[0].name = "tag";
  both.skeleton.nodes[0].translation = glm::vec3(1, 1, 0);
  both.skeleton.order.push_back(0);
  both.skeleton.jointNodes.push_back(0);
  for (SkeletonNode node : animal.animation.skeleton.nodes) {
    node.parent += node.parent >= 0 ? 1 : 0;
    both.skeleton.order.push_back(static_cast<int>(both.skeleton.nodes.size()));
    both.skeleton.jointNodes.push_back(static_cast<int>(both.skeleton.nodes.size()));
    both.skeleton.nodes.push_back(node);
  }
  both.skeleton.inverseBind.assign(both.skeleton.nodes.size(), glm::mat4(1.0f));
  both.skinJointCount = both.skeleton.jointNodes.size();
  for (BodyPoint point : animal.animation.bodyPoints) {
    ++point.node;
    both.bodyPoints.push_back(point);
  }
  for (const BodyPoint &point : small.animation.bodyPoints) // a neck's worth of mesh on the tag
    if (point.node == 1)
      both.bodyPoints.push_back({point.position + glm::vec3(1, 0, -1), 0, false});
  const RagdollDescription description = describeRagdoll(both, kLow, kHigh, nullptr);
  CHECK_EQ(description.bones.size(), size_t(5));
  if (description.bones.size() != 5)
    return;
  CHECK_EQ(description.bones[0].name, std::string("trunk"));
  for (size_t i = 0; i < description.bones.size(); ++i)
    CHECK(i == 0 ? description.bones[i].parent == -1
                 : description.bones[i].parent >= 0 && description.bones[i].parent < static_cast<int>(i));
  CHECK_EQ(boneOf(description, "tag")->parent, 0);
}

TEST_CASE(ragdoll_of_the_tentacle_falls_rests_and_gets_up) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40).body(BodyType::Static));
  GameEntity beast = engine.create("Beast", Desc("models/tentacle/tentacle.glb").at(1, 1.0f, 2));
  const Entity id = beast.id();
  steps.step(10, [&engine, beast, id]() mutable {
    RagdollOptions push;
    push.impulse = glm::vec3(30, 0, 0); // it is balanced on its end
    CHECK(beast.ragdoll(true, push));
    CHECK(beast.isRagdoll());
    CHECK(framesOf(engine, id).size() >= 2);
  });
  steps.seconds(7.0f, [&engine, beast, id]() mutable {
    const int physicsId = ragdolls(engine).physicsId(id);
    CHECK(physics(engine).ragdollSane(physicsId, 1000.0f));
    CHECK(physics(engine).ragdollLimitExcess(physicsId) < 12.0f);
    for (const glm::vec3 &velocity : physics(engine).ragdollVelocities(physicsId))
      CHECK(glm::length(velocity) < 0.2f);
    // On the floor, and what is drawn is where the bodies are
    const RagdollDescription &description = *ragdolls(engine).description(id);
    const std::vector<glm::mat4> frames = framesOf(engine, id);
    const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(id));
    const Mesh &mesh = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(id).meshHandle);
    const Skeleton &skeleton = mesh.getAnimation()->skeleton;
    const std::vector<glm::mat4> &joints = *engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(id);
    float highest = -1e9f;
    for (size_t i = 0; i < frames.size(); ++i) {
      const glm::vec3 at(frames[i][3]);
      CHECK(at.y > -0.6f); // a joint may be out of its capsule, but not far
      highest = std::max(highest, at.y);
      for (size_t j = 0; j < skeleton.jointNodes.size(); ++j)
        if (skeleton.jointNodes[j] == description.bones[i].node)
          CHECK_NEAR(glm::vec3((world * joints[j] * glm::inverse(skeleton.inverseBind[j]))[3]), at, 5e-3f);
    }
    CHECK(highest < (mesh.getBoundsMax().y - mesh.getBoundsMin().y) * 0.75f); // no longer standing
    const glm::vec3 root(frames[0][3]);
    CHECK(beast.ragdoll(false));
    CHECK(!beast.isRagdoll());
    // Its root stays where it was, on the ground
    CHECK_NEAR(beast.position().x, root.x, 0.6f);
    CHECK_NEAR(beast.position().z, root.z, 0.6f);
  });
  steps.seconds(1.0f, [&engine, beast]() {
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
    CHECK_NEAR(beast.position().y, 0.0f, 0.05f); // its feet at the floor
  });
}

// A model nothing animates (no Animator) is drawn where its bodies are, a person's too, and is itself again after
TEST_CASE(ragdoll_of_a_model_with_no_animator_is_drawn_falling) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40).body(BodyType::Static));
  GameEntity statue = engine.create("Statue", Desc("models/knight/knight.glb").at(0, 0.5f, 0).size(0.8f));
  const Entity id = statue.id();
  if (engine.has<Animator>(id))
    engine.removeComponent<Animator>(id);
  const auto drawn = [&engine, id]() {
    return engine.getSystemManager().getSystem<AnimationSystem>().getJointMatrices(id);
  };
  steps.step(5, [statue]() mutable { CHECK(statue.ragdoll(true)); });
  steps.seconds(2.0f, [&engine, drawn, statue, id]() mutable {
    CHECK(!engine.has<Animator>(id));
    const std::vector<glm::mat4> *joints = drawn();
    const std::vector<glm::mat4> frames = framesOf(engine, id);
    CHECK(joints && !frames.empty());
    if (!joints || frames.empty())
      return;
    const Skeleton &skeleton = engine.getSystemManager()
                                   .getSystem<ResourceSystem>()
                                   .getMesh(engine.get<Model>(id).meshHandle)
                                   .getAnimation()
                                   ->skeleton;
    const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(id));
    for (size_t j = 0; j < skeleton.jointNodes.size(); ++j)
      if (skeleton.jointNodes[j] == ragdolls(engine).description(id)->bones[0].node)
        CHECK_NEAR(glm::vec3((world * (*joints)[j] * glm::inverse(skeleton.inverseBind[j]))[3]),
                   glm::vec3(frames[0][3]), 5e-3f);
    RagdollOptions atOnce;
    atOnce.blendBack = 0.0f;
    CHECK(statue.ragdoll(false, atOnce));
  });
  steps.seconds(0.2f, [&engine, statue]() {
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
    CHECK_NEAR(statue.position().y, 0.0f, 0.05f); // on the floor, not on where its own body was
  });
}

// With hinges, and with a character: the joints hold, and it stands up on the ground, controller and all
TEST_CASE(ragdoll_of_the_tentacle_with_hinges_and_a_character) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(40, 1, 40).body(BodyType::Static));
  engine.create("Wall", Desc("box").at(-1.5f, 2, 0).size(0.5f, 4, 40).body(BodyType::Static));
  GameEntity beast = engine.create("Beast", Desc("models/tentacle/tentacle.glb").at(0, 1.0f, 0).character());
  const Entity id = beast.id();
  steps.step(10, [&engine, beast, id]() mutable {
    const uint32_t mesh = engine.get<Model>(id).meshHandle;
    nlohmann::json file;
    for (const RagdollBoneDescription &bone : ragdolls(engine).descriptionOf(mesh)->bones)
      file["bones"][bone.name]["joint"] = "hinge";
    ragdolls(engine).setOverrides(mesh, file);
    RagdollOptions push;
    push.impulse = glm::vec3(-60, 0, 0); // against the wall
    CHECK(beast.ragdoll(true, push));
    int hinges = 0;
    for (const RagdollBoneDescription &bone : ragdolls(engine).description(id)->bones)
      hinges += bone.joint == JointKind::Hinge ? 1 : 0;
    CHECK(hinges >= 1);
  });
  steps.seconds(5.0f, [&engine, beast, id]() mutable {
    const int physicsId = ragdolls(engine).physicsId(id);
    CHECK(physics(engine).ragdollSane(physicsId, 1000.0f));
    CHECK(physics(engine).ragdollLimitExcess(physicsId) < 15.0f);
    CHECK(beast.ragdoll(false));
  });
  steps.seconds(1.5f, [&engine, beast, id]() {
    CHECK_EQ(ragdolls(engine).count(), size_t(0));
    CHECK(beast.onGround());
    CHECK(beast.position().x > -1.25f); // this side of the wall
    CHECK(beast.position().y > 0.3f && beast.position().y < 2.0f);
    ragdolls(engine).reloadOverrides(engine.get<Model>(id).meshHandle);
  });
}
