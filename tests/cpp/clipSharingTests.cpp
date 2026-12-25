// Animation clips shared between models with the same bones: what the conversion does to turns, movements and names,
// and the ways a model gets them (a call, its import file).

#include "components/animator.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/clipSampling.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/modelImport.h"
#include "rendering/resources/skeletonPose.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
const glm::vec3 kX(1, 0, 0), kY(0, 1, 0), kZ(0, 0, 1);

glm::quat turn(float degrees, const glm::vec3 &axis) { return glm::angleAxis(glm::radians(degrees), axis); }

// A chain of bones, each the child of the one before
MeshAnimation skeletonOf(const std::vector<SkeletonNode> &nodes) {
  MeshAnimation animation;
  animation.skeleton.nodes = nodes;
  for (size_t i = 0; i < nodes.size(); ++i) {
    animation.skeleton.nodes[i].parent = static_cast<int>(i) - 1;
    animation.skeleton.order.push_back(static_cast<int>(i));
  }
  return animation;
}

SkeletonNode bone(const std::string &name, const glm::vec3 &place, const glm::quat &rotation = glm::quat(1, 0, 0, 0)) {
  SkeletonNode node;
  node.name = name;
  node.translation = place;
  node.rotation = rotation;
  return node;
}

glm::vec4 packed(const glm::quat &q) { return {q.x, q.y, q.z, q.w}; }

void addChannel(AnimationClip &clip, int node, AnimationChannel::Path path, std::vector<glm::vec4> values,
                AnimationChannel::Interpolation interpolation = AnimationChannel::Interpolation::Linear) {
  AnimationChannel channel;
  channel.node = node;
  channel.path = path;
  channel.interpolation = interpolation;
  channel.values = std::move(values);
  clip.addChannel(std::move(channel), {0.0f, 1.0f});
}

// Every node's place in the model's space
std::vector<glm::mat4> posed(const MeshAnimation &animation, const std::string &clip, float time) {
  std::vector<NodePose> pose;
  ClipSampling::sample(animation, animation.clips[animation.findClip(clip)], time, pose);
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(animation.skeleton, pose, globals, joints);
  return globals;
}

const MeshAnimation &animationOf(Engine &engine, const GameEntity &entity) {
  const Model &model = engine.get<Model>(entity.id());
  return *engine.getSystemManager().getSystem<ResourceSystem>().getMesh(model.meshHandle).getAnimation();
}

const std::string kWalker = "../tests/fixtures/models/rootwalker.glb";
const std::string kKnight = "models/knight/knight.glb";

std::string copyOf(const std::string &model, const std::string &folder) {
  const std::string copy = testing::tempDir(folder) + "/copy.glb";
  std::filesystem::copy_file(EngineConfig::resolveAsset(model), copy);
  return copy;
}
} // namespace

TEST_CASE(shared_clips_are_the_same_on_the_same_skeleton) {
  const std::shared_ptr<MeshAnimation> knight = Mesh::parseAnimation(EngineConfig::resolveAsset(kKnight));
  CHECK(knight != nullptr);
  if (!knight)
    return;
  MeshAnimation bare = *knight;
  bare.clips.clear();
  const ClipSharing::Result result = ClipSharing::add(bare, *knight);
  CHECK_EQ(result.added, 21);
  CHECK_EQ(result.bones, result.animatedBones);
  for (const AnimationClip &clip : knight->clips) {
    CHECK_EQ(bare.clips[bare.findClip(clip.name)].duration, clip.duration);
    for (const float time : {0.0f, clip.duration * 0.37f, clip.duration * 0.8f}) {
      const std::vector<glm::mat4> expected = posed(*knight, clip.name, time), got = posed(bare, clip.name, time);
      float most = 0.0f;
      for (size_t i = 0; i < expected.size(); ++i)
        for (int c = 0; c < 4; ++c)
          most = std::max(most, glm::length(expected[i][c] - got[i][c]));
      CHECK(most < 1e-4f);
    }
  }
}

// The other skeleton's bones have other axes: each turns the same way in the world all the same
TEST_CASE(shared_clips_turn_the_same_way_whatever_the_axes) {
  MeshAnimation from = skeletonOf({bone("hips", kY), bone("arm", kY), bone("hand", kX)});
  AnimationClip clip;
  clip.name = "Wave";
  addChannel(clip, 0, AnimationChannel::Path::Rotation, {packed(turn(0, kY)), packed(turn(60, kY))});
  addChannel(clip, 1, AnimationChannel::Path::Rotation, {packed(turn(0, kZ)), packed(turn(90, kZ))});
  from.clips.push_back(clip);

  const glm::quat hips = turn(90, kX), arm = turn(-40, kZ);
  // The same places at rest, in axes of their own
  MeshAnimation to = skeletonOf({bone("hips", kY, hips), bone("arm", glm::conjugate(hips) * kY, arm),
                                 bone("hand", glm::conjugate(hips * arm) * kX)});
  CHECK(ClipSharing::add(to, from).matched);
  for (const float time : {0.0f, 0.3f, 0.999f}) {
    const auto expected = posed(from, "Wave", time), got = posed(to, "Wave", time);
    for (int i = 0; i < 3; ++i)
      CHECK_NEAR(glm::vec3(got[i][3]), glm::vec3(expected[i][3]), 1e-3f);
  }
}

TEST_CASE(shared_clips_move_with_the_size_of_the_skeleton) {
  using Interpolation = AnimationChannel::Interpolation;
  MeshAnimation from = skeletonOf({bone("hips", kY), bone("spine", kY)});
  AnimationClip clip;
  clip.name = "Step";
  addChannel(clip, 0, AnimationChannel::Path::Translation, {glm::vec4(0, 1, 0, 0), glm::vec4(0, 1.2f, 1, 0)});
  from.clips.push_back(clip);
  AnimationClip smooth;
  smooth.name = "Smooth"; // in-tangent, value, out-tangent
  addChannel(smooth, 0, AnimationChannel::Path::Translation,
             {glm::vec4(0), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 3, 0), glm::vec4(0, 0, 3, 0), glm::vec4(0, 1, 1, 0),
              glm::vec4(0)},
             Interpolation::CubicSpline);
  from.clips.push_back(smooth);

  MeshAnimation twice = skeletonOf({bone("hips", kY * 2.0f), bone("spine", kY * 2.0f)});
  ClipSharing::add(twice, from);
  CHECK_NEAR(glm::vec3(posed(twice, "Step", 0.5f)[0][3]), glm::vec3(0, 2.2f, 1.0f), 1e-4f);
  CHECK_NEAR(glm::vec3(posed(twice, "Step", 0.5f)[1][3]), glm::vec3(0, 4.2f, 1.0f), 1e-4f); // its own length
  CHECK_NEAR(glm::vec3(posed(twice, "Smooth", 0.3f)[0][3]), glm::vec3(posed(from, "Smooth", 0.3f)[0][3]) * 2.0f, 1e-4f);

  // The same size, in centimetres under a node that makes them metres
  MeshAnimation centimetres =
      skeletonOf({bone("Armature", glm::vec3(0)), bone("hips", kY * 100.0f), bone("spine", kY * 100.0f)});
  centimetres.skeleton.nodes[0].scale = glm::vec3(0.01f);
  ClipSharing::add(centimetres, from);
  CHECK_NEAR(glm::vec3(posed(centimetres, "Step", 0.5f)[2][3]), glm::vec3(posed(from, "Step", 0.5f)[1][3]), 1e-4f);
}

TEST_CASE(shared_clips_match_names_and_keep_the_models_own) {
  MeshAnimation from = skeletonOf({bone("mixamorig:Hips", kY), bone("UpperArm_L", kY), bone("tail", kY)});
  for (const char *name : {"Idle", "Attack"}) {
    AnimationClip clip;
    clip.name = name;
    for (int node = 0; node < 3; ++node)
      addChannel(clip, node, AnimationChannel::Path::Rotation, {packed(turn(0, kZ)), packed(turn(90, kZ))});
    from.clips.push_back(clip);
  }
  AnimationClip wag;
  wag.name = "Wag"; // of a bone the other does not have
  addChannel(wag, 2, AnimationChannel::Path::Rotation, {packed(turn(0, kZ)), packed(turn(90, kZ))});
  from.clips.push_back(wag);

  MeshAnimation to = skeletonOf({bone("hips", kY), bone("upperarm.l", kY)});
  AnimationClip idle;
  idle.name = "Idle";
  idle.duration = 7.0f;
  to.clips.push_back(idle);
  const ClipSharing::Result result = ClipSharing::add(to, from);
  CHECK_EQ(result.bones, 2);
  CHECK_EQ(result.animatedBones, 3);
  CHECK_EQ(result.added, 1);
  CHECK_EQ(to.clips.size(), size_t(2));
  CHECK_EQ(to.clips[to.findClip("Idle")].duration, 7.0f);
  CHECK_EQ(to.clips[to.findClip("Attack")].channels.size(), size_t(2));

  MeshAnimation other = skeletonOf({bone("wheel", kY)});
  CHECK(!ClipSharing::add(other, from).matched);
  CHECK(other.clips.empty());
}

TEST_CASE(shared_clips_added_to_a_model_play) {
  GameEntity walker = engine.create("Walker", Desc(copyOf(kWalker, "clips_call")));
  const size_t own = walker.clips().size();
  CHECK(!walker.addClips("models/no_such_model.glb"));
  CHECK(!walker.addClips("models/tree/pine.glb")); // not animated
  CHECK(walker.addClips(kKnight)); // its bone "Root" is the knight's "root": enough to play them, with a warning
  CHECK(walker.clips().size() > own);
  CHECK(!engine.create("Box", Desc("box")).addClips(kKnight));

  // The knight without clips of its own gets them from the other knight, at once and for every entity of the model
  const std::string bare = testing::tempDir("clips_bare") + "/bare.glb";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), bare);
  GameEntity hero = engine.create("Hero", Desc(bare)), twin = engine.create("Twin", Desc(bare));
  engine.getSystemManager()
      .getSystem<ResourceSystem>()
      .getMesh(engine.get<Model>(hero.id()).meshHandle)
      .editAnimation()
      ->clips.clear();
  CHECK(hero.clips().empty());
  CHECK(hero.addClips(kKnight));
  CHECK_EQ(twin.clips().size(), size_t(21));
  CHECK(hero.addClips(kKnight)); // again: nothing new
  CHECK_EQ(hero.clips().size(), size_t(21));
  hero.play("Running_A", 0.0f);
  steps.step(20, [=, &engine] {
    const std::vector<glm::mat4> *globals =
        engine.getSystemManager().getSystem<AnimationSystem>().getNodeGlobals(hero.id());
    CHECK(globals != nullptr);
    float moved = 0.0f;
    if (globals)
      for (size_t i = 0; i < globals->size(); ++i)
        moved = std::max(
            moved, glm::distance(glm::vec3((*globals)[i][3]), glm::vec3(animationOf(engine, hero).restGlobals[i][3])));
    CHECK(moved > 0.05f);
  });
}

// The bones' parents rest turned, and the values are of every kind
TEST_CASE(shared_clips_convert_places_splines_and_scales_between_axes) {
  using Interpolation = AnimationChannel::Interpolation;
  MeshAnimation from = skeletonOf({bone("hips", kY), bone("arm", kY), bone("hand", kX)});
  AnimationClip clip;
  clip.name = "All";
  addChannel(clip, 1, AnimationChannel::Path::Translation, {glm::vec4(0, 1, 0, 0), glm::vec4(0.5f, 1.2f, -0.3f, 0)});
  addChannel(clip, 1, AnimationChannel::Path::Rotation,
             {glm::vec4(0), packed(turn(0, kZ)), glm::vec4(0, 0, 0.8f, 0), glm::vec4(0.3f, 0, 0, 0),
              packed(turn(80, kZ)), glm::vec4(0)},
             Interpolation::CubicSpline);
  from.clips.push_back(clip);
  const glm::quat hips = turn(90, kX), arm = turn(-40, kZ);
  MeshAnimation to = skeletonOf({bone("hips", kY, hips), bone("arm", glm::conjugate(hips) * kY, arm),
                                 bone("hand", glm::conjugate(hips * arm) * kX)});
  ClipSharing::add(to, from);
  for (const float time : {0.0f, 0.3f, 0.7f}) {
    const auto expected = posed(from, "All", time), got = posed(to, "All", time);
    for (int i = 0; i < 3; ++i)
      CHECK_NEAR(glm::vec3(got[i][3]), glm::vec3(expected[i][3]), 1e-3f);
  }

  // A scale is relative to the one at rest
  MeshAnimation small = skeletonOf({bone("hips", kY)}), large = skeletonOf({bone("hips", kY)});
  large.skeleton.nodes[0].scale = glm::vec3(3.0f);
  AnimationClip grow;
  grow.name = "Grow";
  addChannel(grow, 0, AnimationChannel::Path::Scale, {glm::vec4(1, 1, 1, 0), glm::vec4(2, 1, 1, 0)});
  small.clips.push_back(grow);
  ClipSharing::add(large, small);
  CHECK_NEAR(glm::length(glm::vec3(posed(large, "Grow", 0.5f)[0][0])), 4.5f, 1e-4f);
  CHECK_NEAR(glm::length(glm::vec3(posed(large, "Grow", 0.5f)[0][1])), 3.0f, 1e-4f);
}

// Root motion found its bone and channels before the clips came: it finds them again
TEST_CASE(shared_clips_added_during_root_motion_move_the_character) {
  GameEntity walker = engine.create("Walker", Desc(copyOf(kWalker, "clips_root")));
  AnimationClip still;
  still.name = "Still";
  still.duration = 1.0f;
  addChannel(still, 2, AnimationChannel::Path::Rotation, {packed(turn(0, kZ)), packed(turn(20, kZ))});
  auto &clips = engine.getSystemManager()
                    .getSystem<ResourceSystem>()
                    .getMesh(engine.get<Model>(walker.id()).meshHandle)
                    .editAnimation()
                    ->clips;
  clips.assign(1, still);
  RootMotion motion;
  motion.enabled = true;
  walker.play("Still", 0.0f, true, motion);
  steps.step(10, [=]() mutable {
    CHECK_NEAR(walker.position(), glm::vec3(0), 1e-4f);
    CHECK(walker.addClips(kWalker));
    walker.play("Walk", 0.0f, true, motion);
  });
  steps.seconds(0.5f, [=] {
    CHECK_NEAR(walker.position().z, 1.0f, 0.15f); // 2 units a second
    CHECK_NEAR(walker.position().x, 0.0f, 1e-3f);
  });
}

TEST_CASE(shared_clips_named_in_the_import_file) {
  const std::string model = copyOf(kWalker, "clips_import"), import = model + ".import.json";
  const std::string pack = copyOf(kWalker, "clips_pack");
  // A file with materials keeps them
  std::ofstream(import) << R"({ "materials": [{ "index": 0, "name": "Body", "file": "materials/none.json" }] })";
  CHECK(setModelAnimation(model, pack, true));
  CHECK(setModelAnimation(model, "models/no_such_model.glb", true));
  CHECK(setModelAnimation(model, pack, true)); // once
  CHECK_EQ(readModelAnimations(model).size(), size_t(2));
  CHECK_EQ(readModelImport(model).size(), size_t(1));
  CHECK(setModelAnimation(model, "models/no_such_model.glb", false));
  CHECK_EQ(readModelAnimations(model).size(), size_t(1));

  const MeshData data = Mesh::parse(model);
  CHECK(data.animation && data.animation->sharedFrom.size() == 1);

  std::ofstream(import) << "{ not json";
  CHECK(!setModelAnimation(model, pack, true));                             // not written over
  CHECK(Mesh::parse(model).loaded || !Mesh::parse(model).vertices.empty()); // and the model loads without it
}
