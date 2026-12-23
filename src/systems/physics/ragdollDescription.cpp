#include "systems/physics/ragdollDescription.h"

#include "foundation/logger.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"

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

struct Candidate {
  int node;
  int parentNode; // the node of the bone it hangs from (-1: the root)
  int endNode;    // where its capsule ends: the next bone's joint (-1: use the model's size)
  Role role;
};

} // namespace

namespace {
// The value below which `share` of `values` lie (values reordered)
float percentile(std::vector<float> &values, float share) {
  const size_t at =
      std::min(values.size() - 1, static_cast<size_t>(share * static_cast<float>(values.size() - 1) + 0.5f));
  std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
  return values[at];
}

constexpr size_t kMinFitPoints = 8;   // fewer vertices on a bone: its ragdoll capsule stands for it
constexpr float kRadiusShare = 0.95f; // the radius holds this share of the bone's vertices (a lone spike stays out)
constexpr float kLengthTrim = 0.01f;  // and its length all but this share at each end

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
      // Along the bone and across it; the axis moved to the middle of the vertices around it (a chest is in front of
      // the spine)
      std::vector<float> along(mine.size()), across(mine.size());
      glm::vec3 center(0.0f);
      for (size_t k = 0; k < mine.size(); ++k) {
        const glm::vec3 d = mine[k] - origin;
        along[k] = glm::dot(d, axis);
        center += d - axis * along[k];
      }
      center /= static_cast<float>(mine.size());
      for (size_t k = 0; k < mine.size(); ++k)
        across[k] = glm::length(mine[k] - origin - axis * along[k] - center);
      const float radius = std::max(percentile(across, kRadiusShare), 1e-4f);
      const float low = percentile(along, kLengthTrim), high = percentile(along, 1.0f - kLengthTrim);
      bone.hurtRadius = radius;
      bone.hurtStart = low + radius;
      bone.hurtEnd = high - radius;
      if (bone.hurtStart > bone.hurtEnd) // shorter than it is thick: a ball in the middle
        bone.hurtStart = bone.hurtEnd = (low + high) * 0.5f;
      bone.hurtOffset = glm::inverse(turn) * center;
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
} // namespace

RagdollDescription describeRagdoll(const Skeleton &skeleton, const glm::vec3 &boundsMin, const glm::vec3 &boundsMax,
                                   const nlohmann::json *overrides, const std::vector<BodyPoint> *body) {
  try {
    return describeUnchecked(skeleton, boundsMin, boundsMax, overrides, body);
  } catch (const nlohmann::json::exception &error) {
    // A value of the wrong type in the overrides file (an edit by hand): no ragdoll, said why, not the engine stopped
    RagdollDescription description;
    description.error = std::string("the ragdoll file has a value of the wrong type: ") + error.what();
    return description;
  }
}
