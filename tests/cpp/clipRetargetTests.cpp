// Animation clips carried between different humanoid rigs (rendering/resources/clipSharing.h). The knight is made into
// another rig, bone by bone, whose clips move it as before; carried back to the knight, they must move it as its own
// do.

#include "describe.h"
#include "editor/sharedClips.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/clipSampling.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/modelImport.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "testing.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const glm::vec3 kX(1, 0, 0), kY(0, 1, 0), kZ(0, 0, 1);
glm::quat turn(float degrees, const glm::vec3 &axis) { return glm::angleAxis(glm::radians(degrees), axis); }

std::shared_ptr<MeshAnimation> knight() { return Mesh::parseAnimation(EngineConfig::resolveAsset(kKnight)); }

int node(const MeshAnimation &animation, const std::string &name) { return findSkeletonNode(animation.skeleton, name); }

std::vector<glm::mat4> posed(const MeshAnimation &animation, const std::string &clip, float time) {
  std::vector<NodePose> pose;
  ClipSampling::sample(animation, animation.clips[animation.findClip(clip)], time, pose);
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(animation.skeleton, pose, globals, joints);
  return globals;
}

int addNode(Skeleton &skeleton, const std::string &name, int parent) {
  SkeletonNode added;
  added.name = name;
  added.parent = parent;
  skeleton.nodes.push_back(added);
  return static_cast<int>(skeleton.nodes.size()) - 1;
}

// Parents before children, after the tree changed
void reorder(Skeleton &skeleton) {
  skeleton.order.clear();
  std::vector<bool> done(skeleton.nodes.size(), false);
  while (skeleton.order.size() < skeleton.nodes.size())
    for (size_t i = 0; i < skeleton.nodes.size(); ++i)
      if (!done[i] && (skeleton.nodes[i].parent < 0 || done[skeleton.nodes[i].parent])) {
        done[i] = true;
        skeleton.order.push_back(static_cast<int>(i));
      }
}

const std::map<std::string, std::string> kMixamo = {{"root", "Reference"},
                                                    {"hips", "mixamorig:Hips"},
                                                    {"spine", "mixamorig:Spine"},
                                                    {"chest", "mixamorig:Spine2"},
                                                    {"head", "mixamorig:Head"},
                                                    {"upperarm.l", "mixamorig:LeftArm"},
                                                    {"lowerarm.l", "mixamorig:LeftForeArm"},
                                                    {"wrist.l", "mixamorig:LeftHand"},
                                                    {"hand.l", "mixamorig:LeftHandMiddle1"},
                                                    {"upperarm.r", "mixamorig:RightArm"},
                                                    {"lowerarm.r", "mixamorig:RightForeArm"},
                                                    {"wrist.r", "mixamorig:RightHand"},
                                                    {"hand.r", "mixamorig:RightHandMiddle1"},
                                                    {"upperleg.l", "mixamorig:LeftUpLeg"},
                                                    {"lowerleg.l", "mixamorig:LeftLeg"},
                                                    {"foot.l", "mixamorig:LeftFoot"},
                                                    {"toes.l", "mixamorig:LeftToeBase"},
                                                    {"upperleg.r", "mixamorig:RightUpLeg"},
                                                    {"lowerleg.r", "mixamorig:RightLeg"},
                                                    {"foot.r", "mixamorig:RightFoot"},
                                                    {"toes.r", "mixamorig:RightToeBase"}};

struct Disguise {
  bool names = true, split = false, posture = false;
  glm::quat stands{1.0f, 0.0f, 0.0f, 0.0f};
  float size = 1.0f;
};

// The knight as another rig. A clip's values are the bones' own, not their distance from rest, so its clips move the
// new one just as they moved the knight, in the place and size the node above it all gives.
MeshAnimation disguised(const MeshAnimation &source, const Disguise &how) {
  MeshAnimation other;
  other.skeleton = source.skeleton;
  other.clips = source.clips;
  Skeleton &skeleton = other.skeleton;
  if (how.names)
    for (SkeletonNode &bone : skeleton.nodes) {
      const auto name = kMixamo.find(bone.name);
      bone.name = name != kMixamo.end() ? name->second : "x" + bone.name + "x"; // what the rig has besides: no match
    }
  if (how.posture) // the arms down by 50 degrees, as in an A
    for (const char *arm : {"upperarm.l", "upperarm.r"}) {
      const int i = node(source, arm);
      const float down = std::string(arm).back() == 'l' ? -50.0f : 50.0f;
      skeleton.nodes[i].rotation = turn(down, kZ) * skeleton.nodes[i].rotation; // the chest is not turned at rest
    }
  if (how.split) { // a third bone in the back, which takes half of what the chest turns
    const int chest = node(source, "chest"),
              middle = addNode(skeleton, "mixamorig:Spine1", skeleton.nodes[chest].parent);
    skeleton.nodes[middle].translation = skeleton.nodes[chest].translation;
    skeleton.nodes[chest].translation = glm::vec3(0.0f);
    skeleton.nodes[chest].parent = middle;
    const glm::quat none(1.0f, 0.0f, 0.0f, 0.0f);
    const auto half = [&](const glm::vec4 &v) { return glm::slerp(none, glm::quat(v.w, v.x, v.y, v.z), 0.5f); };
    const auto packed = [](const glm::quat &q) { return glm::vec4(q.x, q.y, q.z, q.w); };
    using Path = AnimationChannel::Path;
    for (AnimationClip &clip : other.clips) {
      AnimationClip made;
      made.name = clip.name;
      for (ConstantChannel constant : clip.constants) {
        if (constant.node == chest && constant.path != Path::Scale) {
          ConstantChannel first = constant;
          first.node = middle;
          if (constant.path == Path::Rotation)
            first.value = constant.value = packed(half(constant.value));
          else
            constant.value = glm::vec4(0.0f);
          made.constants.push_back(first);
        }
        made.constants.push_back(constant);
      }
      for (const AnimationTrack &track : clip.tracks)
        for (size_t c = track.firstChannel; c < track.firstChannel + track.channelCount; ++c) {
          AnimationChannel channel = clip.channels[c];
          if (channel.node == chest && channel.path == Path::Rotation) {
            for (glm::vec4 &value : channel.values)
              value = packed(half(value));
            AnimationChannel first = channel;
            first.node = middle;
            made.addChannel(first, track.times);
          } else if (channel.node == chest && channel.path == Path::Translation) {
            channel.node = middle;
          }
          made.addChannel(channel, track.times);
        }
      made.duration = clip.duration;
      clip = made;
    }
  }
  const int above = addNode(skeleton, "Scene", -1);
  for (size_t i = 0; i + 1 < skeleton.nodes.size(); ++i)
    if (skeleton.nodes[i].parent < 0)
      skeleton.nodes[i].parent = above;
  skeleton.nodes[above].rotation = how.stands;
  skeleton.nodes[above].scale = glm::vec3(how.size);
  reorder(skeleton);
  return other;
}

// How far any part of the body is from where the knight's own clips put it, at most, over some of them
float worst(const MeshAnimation &expected, const MeshAnimation &got, std::string *where = nullptr, bool slots = false) {
  std::vector<std::string> parts = {"hips",   "chest",      "head",   "lowerarm.l", "wrist.l", "hand.l", "wrist.r",
                                    "hand.r", "lowerleg.l", "foot.l", "toes.l",     "foot.r",  "toes.r"};
  if (slots) // what the hands hold, which only a rig with the same names has
    parts.insert(parts.end(), {"handslot.l", "handslot.r"});
  float most = 0.0f;
  for (const char *clip :
       {"Idle", "Running_A", "1H_Melee_Attack_Slice_Diagonal", "Block", "Dodge_Forward", "Death_A"}) {
    if (got.findClip(clip) < 0)
      return 1e6f;
    const float length = expected.clips[expected.findClip(clip)].duration;
    for (const float part : {0.0f, 0.21f, 0.5f, 0.83f}) {
      const auto a = posed(expected, clip, length * part), b = posed(got, clip, length * part);
      for (const std::string &name : parts) {
        const int i = node(expected, name);
        const float off = glm::distance(glm::vec3(a[i][3]), glm::vec3(b[i][3]));
        if (off > most) {
          most = off;
          if (where)
            *where = std::string(clip) + " " + name;
        }
      }
    }
  }
  return most;
}

MeshAnimation bareOf(const MeshAnimation &animation) {
  MeshAnimation bare = animation;
  bare.clips.clear();
  return bare;
}
} // namespace

TEST_CASE(retarget_finds_bones_by_their_part_in_the_body) {
  const auto original = knight();
  MeshAnimation bare = bareOf(*original);
  const ClipSharing::Result result = ClipSharing::add(bare, disguised(*original, {}));
  CHECK(result.matched);
  CHECK(result.posed);
  CHECK_EQ(result.added, 21);
  std::map<std::string, ClipSharing::Bone> found;
  for (const ClipSharing::Bone &bone : result.matches)
    found[bone.source] = bone;
  CHECK_EQ(found["mixamorig:LeftUpLeg"].target, std::string("upperleg.l"));
  CHECK(found["mixamorig:LeftUpLeg"].match == ClipSharing::Match::Role);
  CHECK_EQ(found["mixamorig:RightForeArm"].target, std::string("lowerarm.r"));
  CHECK_EQ(found["mixamorig:LeftHand"].target, std::string("wrist.l")); // where the forearm ends, not further out
  CHECK_EQ(found["mixamorig:Spine2"].target, std::string("chest"));
  CHECK(found["mixamorig:Hips"].match == ClipSharing::Match::Name);
}

TEST_CASE(retarget_between_rigs_moves_the_body_as_its_own_clips_do) {
  const auto original = knight();
  Disguise split, posture, turned, big, all;
  split.split = true;
  posture.posture = true;
  turned.stands = turn(90, kY);
  big.size = 100.0f; // centimetres
  all.split = all.posture = true;
  all.stands = turn(-90, kX); // z up
  all.size = 0.01f;
  const std::pair<const char *, Disguise> rigs[] = {{"names", {}},      {"split", split}, {"posture", posture},
                                                    {"turned", turned}, {"big", big},     {"all", all}};
  for (const auto &[name, how] : rigs) {
    MeshAnimation bare = bareOf(*original);
    const ClipSharing::Result result = ClipSharing::add(bare, disguised(*original, how));
    CHECK(result.posed);
    std::string where;
    const float off = worst(*original, bare, &where);
    if (off > 0.01f) // of a body about 1.8 high
      LOG_E("retarget from %s: %.4f at %s", name, off, where.c_str());
    CHECK(off < 0.01f);
  }
}

// The names of one rig are not enough when it rests in another posture
TEST_CASE(retarget_mends_the_posture_of_the_same_names) {
  const auto original = knight();
  Disguise how;
  how.names = false;
  how.posture = true;
  MeshAnimation bare = bareOf(*original);
  const ClipSharing::Result result = ClipSharing::add(bare, disguised(*original, how));
  CHECK(result.posed);
  std::string where;
  const float off = worst(*original, bare, &where, true);
  if (off > 0.01f)
    LOG_E("same names: %.4f at %s", off, where.c_str());
  CHECK(off < 0.01f);
  // And the knight itself is still carried over key by key
  MeshAnimation same = bareOf(*original);
  CHECK(!ClipSharing::add(same, *original).posed);
}

// Longer legs and arms: the steps grow with the legs, the feet stay on the ground
TEST_CASE(retarget_keeps_the_feet_on_the_ground_of_other_proportions) {
  const auto original = knight();
  MeshAnimation tall = bareOf(*original);
  for (const char *bone : {"lowerleg.l", "lowerleg.r", "foot.l", "foot.r"})
    tall.skeleton.nodes[node(tall, bone)].translation *= 2.0f;
  const float legs = 0.23f + 0.15f; // about: how much longer each leg is
  tall.skeleton.nodes[node(tall, "hips")].translation.y += legs;
  tall.restPose.clear();
  CHECK(ClipSharing::add(tall, disguised(*original, {})).posed);
  float lowest = 1e6f, lowestOwn = 1e6f;
  const float length = original->clips[original->findClip("Walking_A")].duration;
  for (int k = 0; k < 20; ++k) {
    const float time = length * static_cast<float>(k) / 20.0f;
    const auto a = posed(*original, "Walking_A", time), b = posed(tall, "Walking_A", time);
    for (const char *foot : {"foot.l", "foot.r"}) {
      lowestOwn = std::min(lowestOwn, a[node(*original, foot)][3].y);
      lowest = std::min(lowest, b[node(tall, foot)][3].y);
    }
  }
  CHECK_NEAR(lowest, lowestOwn, 0.06f);
}

// The names of other programs: Maya's HumanIK puts the character's before each, 3ds Max the biped's, Unreal has its own
TEST_CASE(retarget_knows_the_names_of_other_programs) {
  const auto original = knight();
  for (const char *prefix : {"Character1_", "biped"}) {
    MeshAnimation other = disguised(*original, {});
    for (SkeletonNode &bone : other.skeleton.nodes) {
      const bool body = bone.name.rfind("mixamorig:", 0) == 0;
      std::string name = body ? bone.name.substr(10) : bone.name;
      if (std::string(prefix) == "Character1_") {
        name = prefix + name;
      } else {
        static const std::map<std::string, std::string> names = {{"Hips", "Pelvis"},
                                                                 {"Spine2", "Spine2"},
                                                                 {"LeftArm", "L UpperArm"},
                                                                 {"LeftForeArm", "L Forearm"},
                                                                 {"LeftHand", "L Hand"},
                                                                 {"RightArm", "R UpperArm"},
                                                                 {"RightForeArm", "R Forearm"},
                                                                 {"RightHand", "R Hand"},
                                                                 {"LeftUpLeg", "L Thigh"},
                                                                 {"LeftLeg", "L Calf"},
                                                                 {"LeftFoot", "L Foot"},
                                                                 {"LeftToeBase", "L Toe0"},
                                                                 {"RightUpLeg", "R Thigh"},
                                                                 {"RightLeg", "R Calf"},
                                                                 {"RightFoot", "R Foot"},
                                                                 {"RightToeBase", "R Toe0"}};
        const auto found = names.find(name);
        name = "Bip001 " + (found != names.end() ? found->second : name);
      }
      bone.name = name;
    }
    CHECK(!rigPrefix(other.skeleton).empty());
    MeshAnimation bare = bareOf(*original);
    CHECK(ClipSharing::add(bare, other).posed);
    CHECK(worst(*original, bare) < 0.01f);
  }
  CHECK(rigPrefix(original->skeleton).empty());
}

TEST_CASE(retarget_follows_the_map_it_is_given) {
  const auto original = knight();
  MeshAnimation odd = disguised(*original, {});
  odd.skeleton.nodes[node(odd, "mixamorig:LeftArm")].name = "BoneA"; // says nothing
  odd.skeleton.nodes[node(odd, "mixamorig:LeftForeArm")].name = "BoneB";
  MeshAnimation without = bareOf(*original), with = bareOf(*original);
  ClipSharing::add(without, odd);
  CHECK(worst(*original, without) > 0.05f);
  ClipSharing::Options options;
  options.bones = {{"BoneA", "upperarm.l"}, {"boneb", "LowerArm_L"}, {"no such bone", "head"}};
  const ClipSharing::Result result = ClipSharing::add(with, odd, options);
  CHECK(worst(*original, with) < 0.01f);
  int asked = 0;
  for (const ClipSharing::Bone &bone : result.matches)
    asked += bone.match == ClipSharing::Match::Map;
  CHECK_EQ(asked, 2);

  options.bones = {{"mixamorig:Head", ""}}; // left out: it follows the chest
  MeshAnimation headless = bareOf(*original);
  for (const ClipSharing::Bone &bone : ClipSharing::add(headless, disguised(*original, {}), options).matches)
    if (bone.source == "mixamorig:Head")
      CHECK(bone.target.empty());
}

// Jumps stay jumps, a clip that stands still becomes constants, a clip without keys breaks nothing
TEST_CASE(retarget_keeps_jumps_and_still_clips) {
  const auto original = knight();
  MeshAnimation other = disguised(*original, {});
  other.clips.clear();
  const int arm = node(other, "mixamorig:LeftArm");
  const auto rotation = [&](float degrees) {
    const glm::quat q = turn(degrees, kZ) * other.skeleton.nodes[arm].rotation;
    return glm::vec4(q.x, q.y, q.z, q.w);
  };
  const auto clipOf = [&](const char *name, std::vector<glm::vec4> values, std::vector<float> times) {
    AnimationClip clip;
    clip.name = name;
    AnimationChannel channel;
    channel.node = arm;
    channel.path = AnimationChannel::Path::Rotation;
    channel.interpolation = AnimationChannel::Interpolation::Step;
    channel.values = std::move(values);
    clip.addChannel(channel, std::move(times));
    other.clips.push_back(clip);
  };
  clipOf("Jump", {rotation(0), rotation(60)}, {0.0f, 1.0f});
  clipOf("Still", {rotation(40), rotation(40)}, {0.0f, 1.0f});
  AnimationClip empty;
  empty.name = "Empty";
  other.clips.push_back(empty);
  MeshAnimation bare = bareOf(*original);
  ClipSharing::add(bare, other);
  const int wrist = node(bare, "wrist.l");
  const auto at = [&](float time) { return glm::vec3(posed(bare, "Jump", time)[wrist][3]); };
  CHECK_NEAR(at(0.99f), at(0.0f), 1e-4f);
  CHECK(glm::distance(at(1.0f), at(0.99f)) > 0.2f);
  const AnimationClip &still = bare.clips[bare.findClip("Still")];
  CHECK(still.channels.empty());
  CHECK(!still.constants.empty());
}

// Two files whose clips are both called what the exporter calls every clip
TEST_CASE(retarget_names_clips_after_their_files) {
  const std::string folder = testing::tempDir("retarget_names");
  const auto write = [&](const std::string &file, const std::string &clip) {
    std::ofstream(folder + "/" + file)
        << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"hips","translation":[0,1,0]}],)"
        << R"("buffers":[{"byteLength":32,"uri":"data:application/octet-stream;base64,AAAAAAAAgD8AAAAAAACAPwAAAAAAAAAAAAAAQAAAAAA="}],)"
        << R"("bufferViews":[{"buffer":0,"byteLength":8},{"buffer":0,"byteOffset":8,"byteLength":24}],)"
        << R"("accessors":[{"bufferView":0,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},)"
        << R"({"bufferView":1,"componentType":5126,"count":2,"type":"VEC3"}],)"
        << R"("animations":[{"name":")" << clip << R"(","samplers":[{"input":0,"output":1}],)"
        << R"("channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}]})";
    return folder + "/" + file;
  };
  const std::string run = write("Run.gltf", "Armature|mixamo.com|Layer0"), jump = write("Jump.gltf", "mixamo.com"),
                    hop = write("Hop.gltf", "Take 001"), own = write("Own.gltf", "Wave");
  MeshAnimation bare = bareOf(*knight());
  CHECK(ClipSharing::addFrom(bare, run));
  CHECK(ClipSharing::addFrom(bare, jump));
  CHECK(bare.findClip("Run") >= 0);
  CHECK(bare.findClip("Jump") >= 0);
  ClipSharing::Options options;
  options.name = "Little hop";
  CHECK(ClipSharing::addFrom(bare, hop, options));
  CHECK(bare.findClip("Little hop") >= 0);
  CHECK(ClipSharing::addFrom(bare, own));
  CHECK(bare.findClip("Wave") >= 0);

  // Again with other options: in its place
  const int place = bare.findClip("Little hop");
  const size_t count = bare.clips.size();
  options.name = "Hop";
  CHECK(ClipSharing::addFrom(bare, hop, options));
  CHECK_EQ(bare.clips.size(), count);
  CHECK_EQ(bare.findClip("Hop"), place);
  CHECK_EQ(bare.sharedFrom.size(), size_t(4));
  // Under a name another clip has: refused, and it can still be named afterwards
  options.name = "Run";
  CHECK(!ClipSharing::addFrom(bare, hop, options));
  CHECK_EQ(bare.findClip("Hop"), place);
  options.name = "Skip";
  CHECK(ClipSharing::addFrom(bare, hop, options));
  CHECK_EQ(bare.findClip("Skip"), place);
  CHECK_EQ(bare.clips.size(), count);
  options.name = "Hop";
  CHECK(ClipSharing::addFrom(bare, hop, options));
  // A map that leaves nothing changes nothing
  options.bones = {{"hips", ""}};
  CHECK(!ClipSharing::addFrom(bare, hop, options));
  CHECK_EQ(bare.findClip("Hop"), place);
}

TEST_CASE(retarget_options_are_kept_in_the_import_file) {
  const std::string model = testing::tempDir("retarget_import") + "/copy.glb", import = model + ".import.json";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), model);
  std::ofstream(import) << R"({ "animations": ["a.glb", 7, {"name": "No file"}, {"file": "b.glb", "name": "Run",)"
                        << R"( "bones": {"X": "head", "Y": null, "Z": 3}}, "c.glb"] })";
  std::vector<ModelAnimation> read = readModelAnimations(model);
  CHECK_EQ(read.size(), size_t(3));
  if (read.size() != 3)
    return;
  CHECK_EQ(read[1].file, std::string("b.glb"));
  CHECK_EQ(read[1].options.name, std::string("Run"));
  CHECK_EQ(read[1].options.bones.size(), size_t(2));
  CHECK_EQ(read[1].options.bones["X"], std::string("head"));
  CHECK_EQ(read[1].options.bones["Y"], std::string());

  // As the editor's table changes them
  ClipSharing::Options options = withBone(read[1].options, "Y", "chest", false);
  options = withBone(options, "X", "", true);
  CHECK(setModelAnimation(model, "b.glb", true, options));
  read = readModelAnimations(model);
  CHECK_EQ(read[1].file, std::string("b.glb")); // in its place
  CHECK_EQ(read[1].options.bones.size(), size_t(1));
  CHECK_EQ(read[1].options.bones["Y"], std::string("chest"));
  CHECK_EQ(read[1].options.name, std::string("Run"));
  CHECK(setModelAnimation(model, "b.glb", false));
  CHECK_EQ(readModelAnimations(model).size(), size_t(2));
}

TEST_CASE(retarget_shared_from_the_editor_is_noted_beside_the_model) {
  const std::string folder = testing::tempDir("retarget_editor");
  const std::string model = folder + "/hero.glb", pack = folder + "/pack.glb";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), model);
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), pack);
  GameEntity hero = engine.create("Hero", Desc(model));
  CHECK(!shareClips(engine, hero.id(), model, folder + "/none.glb"));
  CHECK(!std::filesystem::exists(model + ".import.json"));
  CHECK(shareClips(engine, hero.id(), model, pack));
  CHECK_EQ(readModelAnimations(model).size(), size_t(1));
  // Corrected, then dropped again: the correction stays
  ClipSharing::Options options;
  options.bones = {{"HEAD", ""}};
  CHECK(shareClips(engine, hero.id(), model, pack, &options));
  CHECK(shareClips(engine, hero.id(), model, pack));
  const std::vector<ModelAnimation> kept = readModelAnimations(model);
  CHECK(kept.size() == 1 && kept[0].options.bones == options.bones);
}

TEST_CASE(retarget_shared_file_is_taken_out_again) {
  const std::string folder = testing::tempDir("retarget_remove");
  const std::string model = folder + "/hero.glb", pack = folder + "/pack.glb", other = folder + "/other.glb";
  const std::string walker = "../tests/fixtures/models/rootwalker.glb";
  std::filesystem::copy_file(EngineConfig::resolveAsset(walker), model);
  std::filesystem::copy_file(EngineConfig::resolveAsset(walker), other);
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), pack);
  std::ofstream(model + ".import.json") << R"({ "materials": [], "animations": [")" << other << R"("] })";
  GameEntity hero = engine.create("Hero", Desc(model));
  const std::vector<std::string> own = hero.clips();
  CHECK(!own.empty());
  CHECK(shareClips(engine, hero.id(), model, pack));
  CHECK(hero.clips().size() > own.size());
  hero.play("Running_A", 0.0f);
  steps.step(5, [=, &engine]() mutable {
    CHECK(unshareClips(engine, hero.id(), model, pack));
    CHECK(hero.clips() == own); // while it plays: the entity goes on without it
    const std::vector<ModelAnimation> left = readModelAnimations(model);
    CHECK(left.size() == 1 && left[0].file == other);               // the others stay
    CHECK(!engine.editing().removeAnimationClips(hero.id(), pack)); // gone already
  });
  steps.step(30, [=]() mutable { hero.play(own.front()); });
  steps.step(5, [=, &engine]() mutable { // and it can come back
    CHECK(shareClips(engine, hero.id(), model, pack));
    CHECK(hero.clips().size() > own.size());
  });
}

TEST_CASE(retarget_file_taken_out_leaves_its_names_to_the_others) {
  const std::string folder = testing::tempDir("retarget_names_left");
  const std::string first = folder + "/first.glb", second = folder + "/second.glb";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), first);
  std::filesystem::copy_file(EngineConfig::resolveAsset(kKnight), second);
  const std::shared_ptr<MeshAnimation> model = knight();
  const size_t count = model->clips.size();
  model->clips.clear();
  CHECK(ClipSharing::addFrom(*model, first));
  CHECK(ClipSharing::addFrom(*model, second)); // every name of its is taken
  CHECK_EQ(model->clips.size(), count);
  CHECK(ClipSharing::removeFrom(*model, first));
  CHECK_EQ(model->clips.size(), count); // the second's
  CHECK_EQ(model->sharedFrom.size(), size_t(1));
  CHECK_EQ(model->sharedFrom[0].clips.size(), count);
  CHECK(ClipSharing::removeFrom(*model, second));
  CHECK(model->clips.empty());
}

// The editor's table goes by exact names, whatever a hand wrote; a bone chosen for one is no other's
TEST_CASE(retarget_map_is_known_by_exact_names) {
  const auto original = knight();
  MeshAnimation bare = bareOf(*original);
  ClipSharing::Options options;
  options.bones = {{"leftarm", "UpperArm_L"}, {"nothing", "head"}};
  const ClipSharing::Result result = ClipSharing::add(bare, disguised(*original, {}), options);
  const std::map<std::string, std::string> exact = {{"mixamorig:LeftArm", "upperarm.l"}, {"nothing", "head"}};
  CHECK(result.asked == exact);
  const ClipSharing::Options changed = withBone({"", result.asked}, "mixamorig:RightArm", "upperarm.l", false);
  CHECK_EQ(changed.bones.count("mixamorig:LeftArm"), size_t(0));
  CHECK_EQ(changed.bones.at("mixamorig:RightArm"), std::string("upperarm.l"));
}

// Another character of the family, with longer bones: as many keys as there were, each turned as it was
TEST_CASE(retarget_leaves_one_family_key_by_key) {
  const auto original = knight();
  MeshAnimation cousin = bareOf(*original);
  for (SkeletonNode &bone : cousin.skeleton.nodes)
    bone.translation *= 1.2f;
  cousin.restPose.clear();
  CHECK(!ClipSharing::add(cousin, *original).posed);
  float most = 0.0f;
  for (const AnimationClip &clip : original->clips) {
    const AnimationClip &got = cousin.clips[cousin.findClip(clip.name)];
    CHECK_EQ(got.channels.size(), clip.channels.size());
    for (size_t c = 0; c < clip.channels.size() && c < got.channels.size(); ++c)
      if (clip.channels[c].path == AnimationChannel::Path::Rotation) {
        CHECK_EQ(got.channels[c].values.size(), clip.channels[c].values.size());
        for (size_t k = 0; k < clip.channels[c].values.size() && k < got.channels[c].values.size(); ++k)
          most = std::max(most, glm::length(got.channels[c].values[k] - clip.channels[c].values[k]));
      }
  }
  CHECK_NEAR(most, 0.0f, 1e-6f); // made unit quaternions once more: the last bit
}
