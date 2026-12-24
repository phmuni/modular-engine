#include "systems/physics/ragdollDescription.h"

#include "foundation/logger.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/physics/hurtboxShapes.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

namespace {
enum class Role { Hips, Spine, Chest, Head, UpperArm, LowerArm, UpperLeg, LowerLeg, Foot };

struct RoleSettings {
  float radius; // as a share of the model's height
  float mass;   // as a share of the whole
  RagdollBoneDescription::Joint joint;
  float swingNormal, swingPlane, twistMin, twistMax; // degrees
  float flexMin, flexMax;
};

RoleSettings settingsOf(Role role) {
  using J = RagdollBoneDescription::Joint;
  switch (role) {
  case Role::Hips:
    return {0.062f, 0.14f, J::None, 0, 0, 0, 0, 0, 0};
  case Role::Spine:
    return {0.058f, 0.10f, J::SwingTwist, 30, 25, -25, 25, 0, 0};
  case Role::Chest:
    return {0.070f, 0.20f, J::SwingTwist, 30, 25, -25, 25, 0, 0};
  case Role::Head:
    return {0.052f, 0.07f, J::SwingTwist, 50, 40, -50, 50, 0, 0};
  case Role::UpperArm:
    return {0.028f, 0.035f, J::SwingTwist, 80, 70, -50, 50, 0, 0};
  case Role::LowerArm:
    return {0.024f, 0.02f, J::Hinge, 0, 0, 0, 0, -5, 145};
  case Role::UpperLeg:
    return {0.042f, 0.10f, J::SwingTwist, 70, 45, -30, 30, 0, 0};
  case Role::LowerLeg:
    return {0.033f, 0.055f, J::Hinge, 0, 0, 0, 0, -5, 145};
  case Role::Foot:
    return {0.025f, 0.02f, J::SwingTwist, 35, 20, -15, 15, 0, 0};
  }
  return {0.03f, 0.02f, J::SwingTwist, 45, 45, -30, 30, 0, 0};
}

// The joint limits the model's file gives a bone
void readLimits(RagdollBoneDescription &bone, const nlohmann::json &custom) {
  if (custom.contains("swing")) {
    bone.swingNormal = bone.swingPlane = custom.value("swing", 45.0f);
  }
  if (custom.contains("swingNormal") && custom["swingNormal"].is_number())
    bone.swingNormal = custom["swingNormal"].get<float>();
  if (custom.contains("swingPlane") && custom["swingPlane"].is_number())
    bone.swingPlane = custom["swingPlane"].get<float>();
  if (custom.contains("twist") && custom["twist"].is_array() && custom["twist"].size() == 2) {
    bone.twistMin = custom["twist"][0].get<float>();
    bone.twistMax = custom["twist"][1].get<float>();
  }
  if (custom.contains("flex") && custom["flex"].is_array() && custom["flex"].size() == 2) {
    bone.flexMin = custom["flex"][0].get<float>();
    bone.flexMax = custom["flex"][1].get<float>();
  }
}

struct Candidate {
  int node;
  int parentNode; // the node of the bone it hangs from (-1: the root)
  int endNode;    // where its capsule ends: the next bone's joint (-1: use the model's size)
  Role role;
};

} // namespace

namespace {
// Each bone's hurtbox: the ragdoll capsule, or fitted to the body points that belong to it. A skinned vertex belongs
// to the first bone at or above the node that moves it most (a hand's to the forearm); a rigid piece's only when the
// node it hangs from is a bone (a helmet on the head), not a hand slot's sword or shield.
template <typename Position, typename Rotation>
void fitHurtboxes(RagdollDescription &description, const Skeleton &skeleton, const std::vector<BodyPoint> *body,
                  const nlohmann::json *overrides, Position position, Rotation rotation) {
  // The hurt keys are read only when they are numbers: a typo there leaves the defaults (with a warning), not the
  // whole ragdoll refused as a wrong-typed physics value is
  const auto numberOr = [](const nlohmann::json &object, const char *key, float fallback, const std::string &where) {
    const auto it = object.find(key);
    if (it == object.end())
      return fallback;
    if (!it->is_number()) {
      LOG_W("[Ragdoll] %s%s is not a number; ignored", where.c_str(), key);
      return fallback;
    }
    return it->get<float>();
  };
  const float scaleAll = overrides && overrides->is_object() ? numberOr(*overrides, "hurtScale", 1.0f, "") : 1.0f;
  const nlohmann::json empty = nlohmann::json::object();
  const nlohmann::json &bonesJson = overrides && overrides->contains("bones") ? (*overrides)["bones"] : empty;

  std::vector<int> boneOfNode(skeleton.nodes.size(), -1);
  for (size_t i = 0; i < description.bones.size(); ++i)
    if (description.bones[i].node >= 0 && static_cast<size_t>(description.bones[i].node) < boneOfNode.size())
      boneOfNode[static_cast<size_t>(description.bones[i].node)] = static_cast<int>(i);
  std::vector<std::vector<glm::vec3>> points(description.bones.size());
  if (body) {
    // The first bone at or above each node, worked out once per node (parents come first in `order`)
    std::vector<int> boneAbove(skeleton.nodes.size(), -1);
    for (int node : skeleton.order) {
      const size_t n = static_cast<size_t>(node);
      const int parent = skeleton.nodes[n].parent;
      boneAbove[n] = boneOfNode[n] >= 0 ? boneOfNode[n] : parent >= 0 ? boneAbove[static_cast<size_t>(parent)] : -1;
    }
    for (const BodyPoint &point : *body) {
      if (point.node < 0 || static_cast<size_t>(point.node) >= skeleton.nodes.size())
        continue;
      int bone = -1;
      if (!point.rigid) {
        bone = boneAbove[static_cast<size_t>(point.node)];
      } else {
        const int parent = skeleton.nodes[static_cast<size_t>(point.node)].parent;
        bone = boneOfNode[static_cast<size_t>(point.node)] >= 0 ? boneOfNode[static_cast<size_t>(point.node)]
               : parent >= 0                                    ? boneOfNode[static_cast<size_t>(parent)]
                                                                : -1;
      }
      if (bone >= 0)
        points[static_cast<size_t>(bone)].push_back(point.position);
    }
  }

  for (size_t i = 0; i < description.bones.size(); ++i) {
    RagdollBoneDescription &bone = description.bones[i];
    const nlohmann::json &custom =
        bonesJson.contains(bone.name) && bonesJson[bone.name].is_object() ? bonesJson[bone.name] : empty;
    bone.hurtScale = scaleAll * numberOr(custom, "hurtScale", 1.0f, bone.name + ".");
    // The ragdoll capsule, unless the mesh says better
    bone.hurtRadius = bone.radius;
    bone.hurtStart = bone.radius;
    bone.hurtEnd = bone.length - bone.radius;
    bone.hurtOffset = glm::vec3(0.0f);
    bone.hurtFitted = false;
    const std::vector<glm::vec3> &mine = points[i];
    if (mine.size() >= kMinFitPoints) {
      const glm::quat turn = rotation(bone.node);
      const glm::vec3 origin = position(bone.node), axis = glm::normalize(turn * bone.direction);
      const FittedCapsule capsule = fitCapsule(mine, origin, axis);
      bone.hurtRadius = capsule.radius;
      bone.hurtStart = capsule.start;
      bone.hurtEnd = capsule.end;
      bone.hurtOffset = glm::inverse(turn) * capsule.center;
      bone.hurtFitted = true;
    }
    if (const float given = numberOr(custom, "hurtRadius", 0.0f, bone.name + "."); given > 0.0f) {
      // A radius given outright: the ends kept where the fitted ones' caps reached
      const float low = bone.hurtStart - bone.hurtRadius, high = bone.hurtEnd + bone.hurtRadius;
      bone.hurtRadius = given;
      bone.hurtStart = std::min(low + given, (low + high) * 0.5f);
      bone.hurtEnd = std::max(high - given, (low + high) * 0.5f);
    }
    if (bone.hurtScale != 1.0f) {
      // Thicker (or thinner) around the same ends
      const float low = bone.hurtStart - bone.hurtRadius, high = bone.hurtEnd + bone.hurtRadius;
      bone.hurtRadius *= std::max(bone.hurtScale, 0.01f);
      const float middle = (low + high) * 0.5f;
      bone.hurtStart = std::min(low + bone.hurtRadius, middle);
      bone.hurtEnd = std::max(high - bone.hurtRadius, middle);
    }
  }
}

RagdollDescription describeUnchecked(const Skeleton &skeleton, const glm::vec3 &boundsMin, const glm::vec3 &boundsMax,
                                     const nlohmann::json *overrides, const std::vector<BodyPoint> *body) {
  RagdollDescription description;
  const HumanoidRig rig = detectHumanoid(skeleton);
  if (rig.hips < 0 || rig.head < 0 || !rig.hasLegs() || rig.arms[0].upper < 0 || rig.arms[1].upper < 0 ||
      rig.arms[0].lower < 0 || rig.arms[1].lower < 0) {
    description.error = "the skeleton is not a humanoid the ragdoll knows: it needs a hips, a head, two legs (thigh, "
                        "shin, foot) and two arms (upper arm, forearm), found by name";
    return description;
  }
  description.humanoid = true;
  const bool wantFeet = !overrides || overrides->value("feet", true);

  // The bones in the order parents come first, each with where its capsule ends
  std::vector<Candidate> list;
  const int spine = rig.spine >= 0 ? rig.spine : rig.hips;
  list.push_back({rig.hips, -1, spine != rig.hips ? spine : rig.head, Role::Hips});
  int top = rig.hips; // the highest of the trunk's bones below the head
  if (spine != rig.hips) {
    list.push_back({spine, rig.hips, rig.chest != spine && rig.chest >= 0 ? rig.chest : rig.head, Role::Spine});
    top = spine;
  }
  if (rig.chest >= 0 && rig.chest != spine && rig.chest != rig.hips) {
    list.push_back({rig.chest, top, rig.neck >= 0 ? rig.neck : rig.head, Role::Chest});
    top = rig.chest;
  }
  int headParent = top;
  if (rig.neck >= 0 && rig.neck != top) {
    list.push_back({rig.neck, top, rig.head, Role::Spine});
    headParent = rig.neck;
  }
  list.push_back({rig.head, headParent, -1, Role::Head});
  for (int side = 0; side < 2; ++side) {
    const HumanoidRig::Arm &arm = rig.arms[side];
    list.push_back({arm.upper, top, arm.lower, Role::UpperArm});
    list.push_back({arm.lower, arm.upper, arm.hand, Role::LowerArm});
    const HumanoidRig::Leg &leg = rig.legs[side];
    list.push_back({leg.hip, rig.hips, leg.knee, Role::UpperLeg});
    list.push_back({leg.knee, leg.hip, leg.foot, Role::LowerLeg});
    if (wantFeet)
      list.push_back({leg.foot, leg.knee, leg.toes, Role::Foot});
  }

  // The rest pose in the model's space: where each joint is and which way each node faces
  const std::vector<NodePose> rest = SkeletonPose::rest(skeleton);
  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, rest, globals, joints);
  auto position = [&](int node) { return glm::vec3(globals[node][3]); };
  auto rotation = [&](int node) {
    glm::mat3 basis(globals[node]);
    for (int c = 0; c < 3; ++c)
      basis[c] = glm::normalize(basis[c]);
    return glm::normalize(glm::quat_cast(basis));
  };
  const float height = std::max(boundsMax.y - boundsMin.y, 0.1f);
  float totalShare = 0.0f;
  for (const Candidate &c : list)
    totalShare += settingsOf(c.role).mass;
  const float totalMass = overrides ? overrides->value("mass", 70.0f) : 70.0f;
  description.mass = totalMass;
  description.feet = wantFeet;

  auto indexOf = [&](int node) {
    for (size_t i = 0; i < description.bones.size(); ++i)
      if (description.bones[i].node == node)
        return static_cast<int>(i);
    return -1;
  };
  const nlohmann::json empty = nlohmann::json::object();
  const nlohmann::json bonesJson = overrides && overrides->contains("bones") ? (*overrides)["bones"] : empty;

  for (const Candidate &c : list) {
    const std::string &name = skeleton.nodes[c.node].name;
    const nlohmann::json &custom = bonesJson.contains(name) && bonesJson[name].is_object() ? bonesJson[name] : empty;
    if (custom.value("skip", false) && c.role != Role::Hips)
      continue;
    const RoleSettings role = settingsOf(c.role);
    RagdollBoneDescription bone;
    bone.node = c.node;
    bone.name = name;
    bone.parent = c.parentNode >= 0 ? indexOf(c.parentNode) : -1;
    if (c.parentNode >= 0 && bone.parent < 0) // its parent was skipped: it hangs from what that hung from
      for (int n = skeleton.nodes[c.node].parent; n >= 0 && bone.parent < 0; n = skeleton.nodes[n].parent)
        bone.parent = indexOf(n);
    if (c.parentNode >= 0 && bone.parent < 0)
      continue;

    // Along the bone: to where the next one starts, or for the head and the feet's ends, up to the model's size
    glm::vec3 along;
    if (c.endNode >= 0) {
      along = position(c.endNode) - position(c.node);
    } else if (c.role == Role::Head) {
      along = glm::vec3(0.0f, std::max(boundsMax.y - position(c.node).y, 0.15f * height * 0.5f), 0.0f);
      along.y = std::min(along.y, 0.2f * height);
    } else {
      along = glm::vec3(0.0f, 0.0f, 0.045f * height); // a foot with no toes: forward
    }
    bone.length = std::max(glm::length(along), 0.01f * height);
    if (custom.contains("length") && custom["length"].is_number())
      bone.length = std::max(custom["length"].get<float>(), 0.01f * height);
    bone.direction = glm::inverse(rotation(c.node)) * (along / glm::length(along));
    bone.radius = std::min(custom.value("radius", role.radius * height), 0.5f * bone.length);
    bone.radius = std::max(bone.radius, 0.005f * height);
    bone.mass = custom.value("mass", role.mass / totalShare * totalMass);
    bone.joint = bone.parent < 0 ? RagdollBoneDescription::Joint::None : role.joint;
    bone.swingNormal = role.swingNormal;
    bone.swingPlane = role.swingPlane;
    bone.twistMin = role.twistMin;
    bone.twistMax = role.twistMax;
    bone.flexMin = role.flexMin;
    bone.flexMax = role.flexMax;
    readLimits(bone, custom);

    if (bone.joint == RagdollBoneDescription::Joint::Hinge) {
      // The joint bends the limb toward the front of the model: forearms toward +Z, shins toward -Z (a knee), about
      // the axis across the bone's direction at rest and that way. (glTF faces +Z.)
      const glm::vec3 d = rotation(c.node) * bone.direction;
      const glm::vec3 front = c.role == Role::LowerArm ? glm::vec3(0, 0, 1) : glm::vec3(0, 0, -1);
      glm::vec3 axis = glm::cross(d, front);
      axis = glm::length(axis) > 1e-4f ? glm::normalize(axis) : glm::vec3(1, 0, 0);
      bone.hingeAxis = glm::inverse(rotation(c.node)) * axis;
    }
    description.bones.push_back(bone);
  }

  fitHurtboxes(description, skeleton, body, overrides, position, rotation);
  return description;
}

// The shapes with a single root, the one with the most below it: any other (a second skeleton in the file, a rigid
// piece of its own) hangs from that one. Parents still come first.
std::vector<HurtboxShape> withOneRoot(const std::vector<HurtboxShape> &shapes, const std::vector<float> &volumes) {
  std::vector<int> rootOf(shapes.size(), -1);
  std::vector<float> below(shapes.size(), 0.0f);
  for (size_t i = 0; i < shapes.size(); ++i) {
    rootOf[i] = shapes[i].parent < 0 ? static_cast<int>(i) : rootOf[static_cast<size_t>(shapes[i].parent)];
    below[static_cast<size_t>(rootOf[i])] += volumes[i];
  }
  const int root = static_cast<int>(std::max_element(below.begin(), below.end()) - below.begin());
  std::vector<HurtboxShape> ordered;
  std::vector<int> newIndex(shapes.size(), -1);
  for (const bool main : {true, false})
    for (size_t i = 0; i < shapes.size(); ++i)
      if ((rootOf[i] == root) == main) {
        newIndex[i] = static_cast<int>(ordered.size());
        ordered.push_back(shapes[i]);
        const int parent = shapes[i].parent;
        ordered.back().parent = parent >= 0 ? newIndex[static_cast<size_t>(parent)] : main ? -1 : 0;
      }
  return ordered;
}

RagdollDescription describeAnySkeleton(const MeshAnimation &animation, const glm::vec3 &boundsMin,
                                       const glm::vec3 &boundsMax, const nlohmann::json *overrides) {
  constexpr float kThinner =
      0.85f; // than the hurtbox, which is as thick as the mesh: a limp body would catch on itself
  constexpr float kLeastShare = 0.02f; // of the heaviest bone's mass: joints between very unlike bodies are not stable
  constexpr float kSwing = 40.0f, kTwist = 25.0f;   // degrees, of every joint
  constexpr float kFold = 145.0f, kUnfolded = 5.0f; // a hinge folds up to this, and barely past straight
  const Skeleton &skeleton = animation.skeleton;
  const float size = std::max(glm::length(boundsMax - boundsMin), 1e-3f);

  RagdollDescription description;
  description.feet = false;
  description.mass = overrides ? overrides->value("mass", 70.0f) : 70.0f;
  const auto volumeOf = [](float length, float radius) { // of a capsule `length` long, its caps included
    return 3.1415927f * radius * radius * std::max(length - radius * 2.0f / 3.0f, 0.0f);
  };
  std::vector<HurtboxShape> shapes = hurtboxShapes(animation);
  if (shapes.empty()) {
    description.error = "no joint of its skeleton moves enough of the mesh to be a body";
    return description;
  }
  std::vector<float> volumes;
  for (const HurtboxShape &shape : shapes)
    volumes.push_back(volumeOf(glm::length(shape.tip - shape.start) + shape.radius * 2.0f, shape.radius));
  shapes = withOneRoot(shapes, volumes);

  std::vector<glm::mat4> globals, joints;
  SkeletonPose::jointMatrices(skeleton, SkeletonPose::rest(skeleton), globals, joints);
  const auto turnOf = [&](int node) {
    glm::mat3 basis(globals[static_cast<size_t>(node)]);
    for (int c = 0; c < 3; ++c)
      basis[c] = glm::length(basis[c]) > 1e-8f ? glm::normalize(basis[c]) : glm::mat3(1.0f)[c];
    return glm::normalize(glm::quat_cast(basis));
  };
  const nlohmann::json empty = nlohmann::json::object();
  const nlohmann::json bonesJson = overrides && overrides->contains("bones") ? (*overrides)["bones"] : empty;
  const auto customOf = [&](const std::string &name) -> const nlohmann::json & {
    return bonesJson.contains(name) && bonesJson[name].is_object() ? bonesJson[name] : empty;
  };

  std::vector<int> boneOf(shapes.size(), -1); // of each shape, or of the one above when it is skipped
  std::vector<float> shares;
  for (size_t i = 0; i < shapes.size(); ++i) {
    const HurtboxShape &shape = shapes[i];
    const nlohmann::json &custom = customOf(shape.name);
    const int parent = shape.parent >= 0 ? boneOf[static_cast<size_t>(shape.parent)] : -1;
    if (parent >= 0 && custom.value("skip", false)) {
      boneOf[i] = parent;
      continue;
    }
    RagdollBoneDescription bone;
    bone.node = shape.node;
    bone.parent = parent;
    bone.name = shape.name;
    bone.direction = shape.axis;
    bone.offset = shape.start - shape.axis * shape.radius;
    bone.length = std::max(glm::length(shape.tip - shape.start) + shape.radius * 2.0f, 0.005f * size);
    if (custom.contains("length") && custom["length"].is_number())
      bone.length = std::max(custom["length"].get<float>(), 0.005f * size);
    bone.radius =
        std::max(std::min(custom.value("radius", shape.radius * kThinner), 0.5f * bone.length), 0.0025f * size);
    bone.swingNormal = bone.swingPlane = kSwing;
    bone.twistMin = -kTwist;
    bone.twistMax = kTwist;
    if (parent >= 0) {
      const std::string joint = custom.value("joint", "ball");
      bone.joint = joint == "hinge" ? RagdollBoneDescription::Joint::Hinge : RagdollBoneDescription::Joint::SwingTwist;
      if (joint != "hinge" && joint != "ball")
        LOG_W("[Ragdoll] %s.joint is \"%s\", neither \"ball\" nor \"hinge\"; a ball is used", bone.name.c_str(),
              joint.c_str());
      // A hinge folds the way the limb is bent already at rest, as an animal's legs are; a straight one, across the
      // model
      const RagdollBoneDescription &above = description.bones[static_cast<size_t>(parent)];
      const glm::quat turn = turnOf(bone.node);
      const glm::vec3 from = turnOf(above.node) * above.direction, to = turn * bone.direction;
      glm::vec3 axis = glm::cross(from, to);
      const float bent = glm::degrees(std::atan2(glm::length(axis), glm::dot(from, to)));
      if (bent < kUnfolded || bent > 180.0f - kUnfolded) {
        const glm::vec3 side = std::abs(to.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
        axis = side - to * glm::dot(side, to);
      }
      bone.hingeAxis = glm::inverse(turn) * glm::normalize(axis);
      bone.flexMin = -std::max(bent, kUnfolded);
      bone.flexMax = std::max(kFold - bent, kUnfolded);
    }
    readLimits(bone, custom);
    boneOf[i] = static_cast<int>(description.bones.size());
    shares.push_back(volumeOf(bone.length, bone.radius));
    description.bones.push_back(std::move(bone));
  }

  const float heaviest = std::max(*std::max_element(shares.begin(), shares.end()), 1e-12f);
  float total = 0.0f;
  for (float &share : shares)
    total += share = std::max(share / heaviest, kLeastShare);
  for (size_t i = 0; i < description.bones.size(); ++i) {
    RagdollBoneDescription &bone = description.bones[i];
    bone.mass = customOf(bone.name).value("mass", shares[i] / total * description.mass);
  }
  return description;
}

// A value of the wrong type in the overrides file (an edit by hand): no ragdoll, said why, not the engine stopped
template <typename Describe> RagdollDescription described(Describe describe) {
  try {
    return describe();
  } catch (const nlohmann::json::exception &error) {
    RagdollDescription description;
    description.error = std::string("the ragdoll file has a value of the wrong type: ") + error.what();
    return description;
  }
}
} // namespace

RagdollDescription describeRagdoll(const Skeleton &skeleton, const glm::vec3 &boundsMin, const glm::vec3 &boundsMax,
                                   const nlohmann::json *overrides, const std::vector<BodyPoint> *body) {
  return described([&]() { return describeUnchecked(skeleton, boundsMin, boundsMax, overrides, body); });
}

RagdollDescription describeRagdoll(const MeshAnimation &animation, const glm::vec3 &boundsMin,
                                   const glm::vec3 &boundsMax, const nlohmann::json *overrides) {
  return described([&]() {
    RagdollDescription humanoid =
        describeUnchecked(animation.skeleton, boundsMin, boundsMax, overrides, &animation.bodyPoints);
    return humanoid.humanoid ? humanoid : describeAnySkeleton(animation, boundsMin, boundsMax, overrides);
  });
}
