// Converting animation clips from one skeleton to another: key by key between rigs of one family, pose by pose between
// different ones.

#include "rendering/resources/clipSharing.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
// A bone's name without its spelling and what the rig puts before it (`rig`: rigPrefix)
std::string plainName(const std::string &name, const std::string &rig) {
  const size_t prefix = name.find_last_of(":|");
  size_t start = prefix == std::string::npos ? 0 : prefix + 1;
  if (start == 0 && !rig.empty() && name.rfind(rig, 0) == 0)
    start = rig.size();
  std::string plain;
  for (size_t i = start; i < name.size(); ++i)
    if (const auto c = static_cast<unsigned char>(name[i]); std::isalnum(c) || c >= 0x80)
      plain += static_cast<char>(std::tolower(c));
  return plain;
}

// For each node of `from`, the node of `to` with its name, or -1. The same name first, then the same but for its
// spelling.
std::vector<int> matchNodes(const Skeleton &from, const Skeleton &to) {
  std::vector<int> matches(from.nodes.size(), -1);
  std::vector<bool> taken(to.nodes.size(), false);
  const std::string rigFrom = rigPrefix(from), rigTo = rigPrefix(to);
  for (const bool plain : {false, true}) {
    std::unordered_map<std::string, int> byName;
    for (size_t i = 0; i < to.nodes.size(); ++i)
      if (!taken[i])
        byName.emplace(plain ? plainName(to.nodes[i].name, rigTo) : to.nodes[i].name, static_cast<int>(i));
    byName.erase("");
    for (size_t i = 0; i < from.nodes.size(); ++i) {
      if (matches[i] >= 0)
        continue;
      const auto found = byName.find(plain ? plainName(from.nodes[i].name, rigFrom) : from.nodes[i].name);
      if (found == byName.end() || taken[found->second])
        continue;
      matches[i] = found->second;
      taken[found->second] = true;
    }
  }
  return matches;
}

// Where a node is, in the model's space; the scale as one number
struct Place {
  glm::vec3 position{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  float scale = 1.0f;
};

Place placed(const Place &parent, const NodePose &local) {
  return {parent.position + parent.rotation * (local.translation * parent.scale),
          glm::normalize(parent.rotation * local.rotation),
          parent.scale * (std::fabs(local.scale.x) + std::fabs(local.scale.y) + std::fabs(local.scale.z)) / 3.0f};
}

std::vector<Place> placesOf(const Skeleton &skeleton, const std::vector<NodePose> &pose) {
  std::vector<Place> places(skeleton.nodes.size());
  for (int i : skeleton.order) {
    const int parent = skeleton.nodes[i].parent;
    places[i] = placed(parent >= 0 ? places[parent] : Place{}, pose[i]);
  }
  return places;
}

std::vector<Place> restPlaces(const Skeleton &skeleton) { return placesOf(skeleton, SkeletonPose::rest(skeleton)); }

// What a rounding error alone makes of no turn is no turn: a clip for the same skeleton stays as it was, to the bit
glm::quat clean(const glm::quat &q) { return std::fabs(q.w) > 0.9999999f ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f) : q; }

// How the values of one node's channels change
struct Conversion {
  int node = -1;                                                           // in the target; -1: it has none
  glm::quat before{1.0f, 0.0f, 0.0f, 0.0f}, after{1.0f, 0.0f, 0.0f, 0.0f}; // a turn q becomes before * q * after
  glm::vec3 restFrom{0.0f}, restTo{0.0f}; // a place: restTo + before * (p - restFrom) * size
  float size = 1.0f;
  glm::vec3 scale{1.0f};

  // A cubic spline's tangents (`tangent`) are differences: they have no rest to be measured from
  glm::vec4 operator()(const glm::vec4 &value, AnimationChannel::Path path, bool tangent) const {
    if (path == AnimationChannel::Path::Rotation) {
      const glm::quat turn = before * glm::quat(value.w, value.x, value.y, value.z) * after;
      return {turn.x, turn.y, turn.z, turn.w};
    }
    const glm::vec3 v(value);
    if (path == AnimationChannel::Path::Scale)
      return glm::vec4(v * scale, value.w);
    if (tangent)
      return glm::vec4(before * v * size, value.w);
    if (restFrom == restTo && size == 1.0f && before.w == 1.0f)
      return value;
    return glm::vec4(restTo + before * (v - restFrom) * size, value.w);
  }
};

// How much larger the target is: its bones' lengths together against the source's
float sizeRatio(const Skeleton &from, const Skeleton &to, const std::vector<int> &matches,
                const std::vector<Place> &restFrom, const std::vector<Place> &restTo) {
  float lengthFrom = 0.0f, lengthTo = 0.0f;
  for (size_t i = 0; i < matches.size(); ++i) {
    if (matches[i] < 0)
      continue;
    const int parentFrom = from.nodes[i].parent, parentTo = to.nodes[matches[i]].parent;
    lengthFrom +=
        glm::distance(restFrom[i].position, parentFrom >= 0 ? restFrom[parentFrom].position : glm::vec3(0.0f));
    lengthTo += glm::distance(restTo[matches[i]].position, parentTo >= 0 ? restTo[parentTo].position : glm::vec3(0.0f));
  }
  return lengthFrom > 1e-6f && lengthTo > 1e-6f ? lengthTo / lengthFrom : 1.0f;
}

std::vector<Conversion> conversions(const Skeleton &from, const Skeleton &to, const std::vector<int> &matches) {
  const std::vector<Place> restFrom = restPlaces(from), restTo = restPlaces(to);
  const float larger = sizeRatio(from, to, matches, restFrom, restTo);

  std::vector<Conversion> result(matches.size());
  for (size_t i = 0; i < matches.size(); ++i) {
    if (matches[i] < 0)
      continue;
    const SkeletonNode &a = from.nodes[i], &b = to.nodes[matches[i]];
    const Place parentFrom = a.parent >= 0 ? restFrom[a.parent] : Place{};
    const Place parentTo = b.parent >= 0 ? restTo[b.parent] : Place{};
    Conversion &c = result[i];
    c.node = matches[i];
    // The turn away from rest is the same one in the model's space, whatever the axes the bones have
    c.before = clean(glm::normalize(glm::conjugate(parentTo.rotation) * parentFrom.rotation));
    c.after = clean(glm::normalize(glm::conjugate(restFrom[i].rotation) * restTo[matches[i]].rotation));
    c.restFrom = a.translation;
    c.restTo = b.translation;
    c.size = parentTo.scale > 1e-6f ? larger * parentFrom.scale / parentTo.scale : larger;
    for (int k = 0; k < 3; ++k)
      c.scale[k] = std::fabs(a.scale[k]) > 1e-6f ? b.scale[k] / a.scale[k] : 1.0f;
  }
  return result;
}

AnimationClip convert(const AnimationClip &clip, const std::vector<Conversion> &nodes) {
  using Interpolation = AnimationChannel::Interpolation;
  AnimationClip result;
  result.name = clip.name;
  for (const ConstantChannel &constant : clip.constants)
    if (const Conversion &node = nodes[constant.node]; node.node >= 0)
      result.constants.push_back({node.node, constant.path, node(constant.value, constant.path, false)});
  for (const AnimationTrack &track : clip.tracks)
    for (size_t c = track.firstChannel; c < track.firstChannel + track.channelCount; ++c) {
      const Conversion &node = nodes[clip.channels[c].node];
      if (node.node < 0)
        continue;
      AnimationChannel channel = clip.channels[c];
      channel.node = node.node;
      channel.arcs.clear();
      const bool cubic = channel.interpolation == Interpolation::CubicSpline;
      for (size_t k = 0; k < channel.values.size(); ++k)
        channel.values[k] = node(channel.values[k], channel.path, cubic && k % 3 != 1);
      result.addChannel(std::move(channel), track.times);
    }
  result.duration = clip.duration; // also when what gave it its length was left out
  return result;
}

// --- Different rigs ---------------------------------------------------------------------------------------------

using Slots = std::array<int *, 23>;
// The bones of a humanoid, in the same places for any rig
Slots slotsOf(HumanoidRig &rig) {
  Slots slots{&rig.hips, &rig.spine, &rig.chest, &rig.neck, &rig.head};
  size_t at = 5;
  for (int side = 0; side < 2; ++side) {
    HumanoidRig::Arm &arm = rig.arms[side];
    HumanoidRig::Leg &leg = rig.legs[side];
    for (int *slot :
         {&arm.shoulder, &arm.upper, &arm.lower, &arm.wrist, &arm.hand, &leg.hip, &leg.knee, &leg.foot, &leg.toes})
      if (at < slots.size())
        slots[at++] = slot;
  }
  return slots;
}

// Which bone of the target each of the source's is, and how that was found
struct Matching {
  std::vector<int> nodes;
  std::vector<ClipSharing::Match> how;
  std::vector<bool> taken; // of the target's

  void set(int from, int to, ClipSharing::Match by) {
    if (nodes[from] >= 0)
      taken[nodes[from]] = false;
    nodes[from] = to;
    how[from] = to >= 0 ? by : ClipSharing::Match::None;
    if (to >= 0)
      taken[to] = true;
  }
};

glm::vec3 nearestAxis(const glm::vec3 &v) {
  int most = 0;
  for (int k = 1; k < 3; ++k)
    if (std::fabs(v[k]) > std::fabs(v[most]))
      most = k;
  glm::vec3 axis(0.0f);
  axis[most] = v[most] < 0.0f ? -1.0f : 1.0f;
  // A model stands along its axes; one that does not (a rest pose that leans) is left as it is
  return glm::dot(axis, glm::normalize(v)) > 0.9f ? axis : glm::normalize(v);
}

// Which way a humanoid stands and faces: columns left, up and forward. False when its bones do not say.
bool standing(const HumanoidRig &rig, const std::vector<Place> &rest, glm::mat3 &frame) {
  const int left = rig.legs[0].hip >= 0 ? rig.legs[0].hip : rig.arms[0].upper;
  const int right = rig.legs[1].hip >= 0 ? rig.legs[1].hip : rig.arms[1].upper;
  if (rig.hips < 0 || rig.head < 0 || left < 0 || right < 0)
    return false;
  const glm::vec3 side = rest[left].position - rest[right].position;
  const glm::vec3 height = rest[rig.head].position - rest[rig.hips].position;
  if (glm::length(side) < 1e-6f || glm::length(height) < 1e-6f)
    return false;
  const glm::vec3 up = nearestAxis(height);
  const glm::vec3 across = side - up * glm::dot(side, up);
  if (glm::length(across) < 1e-6f)
    return false;
  const glm::vec3 x = nearestAxis(across);
  frame = glm::mat3(x, up, glm::cross(x, up));
  return true;
}

// How high the hips are over the feet, or 0
float hipHeight(const HumanoidRig &rig, const std::vector<Place> &rest, const glm::vec3 &up) {
  if (rig.hips < 0 || rig.legs[0].foot < 0 || rig.legs[1].foot < 0)
    return 0.0f;
  const glm::vec3 feet = (rest[rig.legs[0].foot].position + rest[rig.legs[1].foot].position) * 0.5f;
  return std::max(glm::dot(rest[rig.hips].position - feet, up), 0.0f);
}

glm::quat between(const glm::vec3 &from, const glm::vec3 &to) {
  const float cosine = glm::dot(from, to);
  if (cosine > 0.9999999f)
    return {1.0f, 0.0f, 0.0f, 0.0f};
  if (cosine < -0.9999f) {
    const glm::vec3 other = std::fabs(from.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    return glm::angleAxis(3.14159265f, glm::normalize(glm::cross(from, other)));
  }
  const glm::vec3 axis = glm::cross(from, to);
  return glm::normalize(glm::quat(1.0f + cosine, axis.x, axis.y, axis.z));
}

struct Retarget {
  const Skeleton &from, &to;
  std::vector<Place> restFrom, restTo;
  Matching match;
  std::vector<int> sourceOf;      // by the target's node, -1: none
  std::vector<glm::quat> posture; // by the target's node: from the posture it rests in to the source's, in model space
  std::vector<bool> travels;      // by the target's node: the hips and what is above them
  glm::quat facing{1.0f, 0.0f, 0.0f, 0.0f}; // from the source's way of standing to the target's
  float larger = 1.0f;
  std::map<std::string, std::string> asked; // the options' bones, by their exact names
  bool different = false;                   // the names alone, key by key, would not do
};

bool descends(const Skeleton &skeleton, int node, int ancestor) {
  for (int n = skeleton.nodes[node].parent; n >= 0; n = skeleton.nodes[n].parent)
    if (n == ancestor)
      return true;
  return false;
}

Retarget plan(const Skeleton &from, const Skeleton &to, const std::vector<bool> &moved,
              const ClipSharing::Options &options) {
  using ClipSharing::Match;
  Retarget r{from, to, restPlaces(from), restPlaces(to), {}, {}, {}, {}};
  Matching &match = r.match;
  match.nodes = matchNodes(from, to);
  match.taken.assign(to.nodes.size(), false);
  for (int node : match.nodes)
    if (node >= 0)
      match.taken[node] = true;
  for (int node : match.nodes)
    match.how.push_back(node >= 0 ? Match::Name : Match::None);

  // What was asked for, over what the names say
  std::vector<bool> asked(from.nodes.size(), false);
  const std::string prefixFrom = rigPrefix(from), prefixTo = rigPrefix(to);
  for (const auto &[source, target] : options.bones) {
    int a = findSkeletonNode(from, source), b = target.empty() ? -1 : findSkeletonNode(to, target);
    for (size_t i = 0; i < from.nodes.size() && a < 0; ++i)
      if (plainName(from.nodes[i].name, prefixFrom) == plainName(source, prefixFrom))
        a = static_cast<int>(i);
    for (size_t i = 0; i < to.nodes.size() && b < 0 && !target.empty(); ++i)
      if (plainName(to.nodes[i].name, prefixTo) == plainName(target, prefixTo))
        b = static_cast<int>(i);
    if (a < 0 || (b < 0 && !target.empty())) {
      LOG_W("[Animation] no bone \"%s\" to match \"%s\"", a < 0 ? source.c_str() : target.c_str(),
            a < 0 ? target.c_str() : source.c_str());
      r.asked.emplace(source, target);
      continue;
    }
    for (size_t i = 0; i < match.nodes.size() && b >= 0; ++i)
      if (match.nodes[i] == b)
        match.set(static_cast<int>(i), -1, Match::None);
    match.set(a, b, Match::Map);
    asked[a] = true;
    r.asked[from.nodes[a].name] = b >= 0 ? to.nodes[b].name : std::string();
    r.different = true;
  }

  HumanoidRig rigFrom = detectHumanoid(from), rigTo = detectHumanoid(to);
  const Slots slotsFrom = slotsOf(rigFrom), slotsTo = slotsOf(rigTo);
  const auto pair = [&](int a, int b) {
    if (a < 0 || b < 0 || match.nodes[a] >= 0 || asked[a] || match.taken[b])
      return;
    match.set(a, b, Match::Role);
    r.different = r.different || moved[a];
  };
  // A back of one bone against two: the one turns the lower, and is turned by the upper (where the arms and head hang)
  if (rigFrom.chest != rigFrom.spine)
    pair(rigFrom.chest, rigTo.chest);
  for (size_t s = 0; s < slotsFrom.size(); ++s)
    pair(*slotsFrom[s], *slotsTo[s]);
  // The rig that does not name its bones like any other: its parts are those of what it was matched with
  for (size_t s = 0; s < slotsFrom.size(); ++s) {
    if (*slotsTo[s] < 0 && *slotsFrom[s] >= 0)
      *slotsTo[s] = match.nodes[*slotsFrom[s]];
    else if (*slotsFrom[s] < 0 && *slotsTo[s] >= 0)
      for (size_t i = 0; i < match.nodes.size(); ++i)
        if (match.nodes[i] == *slotsTo[s])
          *slotsFrom[s] = static_cast<int>(i);
  }

  // A bone that turns what hangs from it, and that the target has not
  for (size_t i = 0; i < from.nodes.size() && !r.different; ++i)
    if (moved[i] && match.nodes[i] < 0)
      for (size_t k = 0; k < from.nodes.size() && !r.different; ++k)
        r.different = match.nodes[k] >= 0 && moved[k] && descends(from, static_cast<int>(k), static_cast<int>(i));

  glm::mat3 frameFrom(1.0f), frameTo(1.0f);
  const bool stand = standing(rigFrom, r.restFrom, frameFrom) && standing(rigTo, r.restTo, frameTo);
  if (stand) {
    r.facing = clean(glm::normalize(glm::quat_cast(frameTo * glm::transpose(frameFrom))));
    r.different = r.different || std::fabs(r.facing.w) < 0.999f;
  }

  // Where the arms and legs point at rest. The hand of a rig without a wrist is where the other's wrist is.
  const glm::quat none(1.0f, 0.0f, 0.0f, 0.0f);
  std::vector<glm::quat> own(to.nodes.size(), none);
  std::vector<bool> fixed(to.nodes.size(), false); // has a posture of its own, not that of what it hangs from
  const auto limb = [&](std::array<int, 3> a, std::array<int, 3> b) {
    glm::quat turned = none;
    for (int k = 0; k < 2; ++k) {
      if (a[k] < 0 || b[k] < 0 || a[k + 1] < 0 || b[k + 1] < 0 || match.nodes[a[k]] != b[k])
        return;
      const glm::vec3 alongFrom = r.facing * (r.restFrom[a[k + 1]].position - r.restFrom[a[k]].position);
      const glm::vec3 alongTo = r.restTo[b[k + 1]].position - r.restTo[b[k]].position;
      if (glm::length(alongFrom) < 1e-6f || glm::length(alongTo) < 1e-6f)
        return;
      const glm::vec3 wanted = glm::normalize(alongFrom), rests = glm::normalize(alongTo);
      if (moved[a[k]] && glm::dot(wanted, rests) < 0.9962f) // 5 degrees
        r.different = true;
      turned = glm::normalize(between(turned * rests, wanted) * turned);
      own[b[k]] = turned;
      fixed[b[k]] = true;
    }
  };
  for (int side = 0; side < 2; ++side) {
    const HumanoidRig::Arm &armFrom = rigFrom.arms[side], &armTo = rigTo.arms[side];
    limb({armFrom.upper, armFrom.lower, armFrom.wrist >= 0 ? armFrom.wrist : armFrom.hand},
         {armTo.upper, armTo.lower, armTo.wrist >= 0 ? armTo.wrist : armTo.hand});
    limb({rigFrom.legs[side].hip, rigFrom.legs[side].knee, rigFrom.legs[side].foot},
         {rigTo.legs[side].hip, rigTo.legs[side].knee, rigTo.legs[side].foot});
    if (rigTo.legs[side].foot >= 0) // flat on the ground, whatever the leg does at rest
      fixed[rigTo.legs[side].foot] = true;
  }
  if (!r.different)
    return r;

  for (int side = 0; side < 2; ++side) {
    const HumanoidRig::Arm &armFrom = rigFrom.arms[side], &armTo = rigTo.arms[side];
    if (armFrom.wrist < 0 && armFrom.hand >= 0 && armTo.wrist >= 0 && !asked[armFrom.hand] && !match.taken[armTo.wrist])
      match.set(armFrom.hand, armTo.wrist, Match::Role);
  }
  r.sourceOf.assign(to.nodes.size(), -1);
  for (size_t i = 0; i < match.nodes.size(); ++i)
    if (match.nodes[i] >= 0)
      r.sourceOf[match.nodes[i]] = static_cast<int>(i);
  r.posture = own;
  for (int i : to.order)
    if (!fixed[i] && to.nodes[i].parent >= 0)
      r.posture[i] = r.posture[to.nodes[i].parent];
  r.travels.assign(to.nodes.size(), false);
  if (rigTo.hips >= 0 && r.sourceOf[rigTo.hips] >= 0)
    for (int n = rigTo.hips; n >= 0; n = to.nodes[n].parent)
      r.travels[n] = true;
  const float heightFrom = stand ? hipHeight(rigFrom, r.restFrom, frameFrom[1]) : 0.0f;
  const float heightTo = stand ? hipHeight(rigTo, r.restTo, frameTo[1]) : 0.0f;
  r.larger = heightFrom > 1e-6f && heightTo > 1e-6f ? heightTo / heightFrom
                                                    : sizeRatio(from, to, match.nodes, r.restFrom, r.restTo);
  return r;
}

// The times to pose a clip at: its keys, no further apart than a 30th of a second, and just before a key that jumps
std::vector<float> poseTimes(const AnimationClip &clip) {
  constexpr float kStep = 1.0f / 30.0f, kBefore = 1e-4f;
  std::vector<float> keys{0.0f};
  for (const AnimationTrack &track : clip.tracks) {
    bool jumps = false;
    for (size_t c = track.firstChannel; c < track.firstChannel + track.channelCount; ++c)
      jumps = jumps || clip.channels[c].interpolation == AnimationChannel::Interpolation::Step;
    for (float time : track.times) {
      if (!std::isfinite(time))
        continue;
      keys.push_back(time);
      if (jumps && time > kBefore)
        keys.push_back(time - kBefore);
    }
  }
  std::sort(keys.begin(), keys.end());
  std::vector<float> times;
  const bool fill = keys.back() - keys.front() < 3600.0f; // a broken file's clip of years keeps its keys alone
  for (float key : keys) {
    if (!times.empty() && key - times.back() < 1e-5f)
      continue;
    if (fill && !times.empty()) {
      const float start = times.back();
      const int parts = static_cast<int>(std::ceil((key - start) / kStep - 1e-3f));
      for (int k = 1; k < parts; ++k)
        times.push_back(start + (key - start) * static_cast<float>(k) / static_cast<float>(parts));
    }
    times.push_back(key);
  }
  return times;
}

AnimationClip convertPoses(const MeshAnimation &source, const AnimationClip &clip, const Retarget &r) {
  const std::vector<float> times = poseTimes(clip);
  const std::vector<NodePose> restTo = SkeletonPose::rest(r.to);
  const size_t count = r.to.nodes.size();
  std::vector<std::array<std::vector<glm::vec4>, 3>> values(count); // translation, rotation and scale at each time
  const glm::quat back = glm::conjugate(r.facing);

  std::vector<NodePose> pose, result = restTo;
  std::vector<Place> places(count);
  for (float time : times) {
    AnimationSystem::sample(source, clip, time, pose);
    const std::vector<Place> now = placesOf(r.from, pose);
    for (int i : r.to.order) {
      const int s = r.sourceOf[i], parentTo = r.to.nodes[i].parent;
      const Place parent = parentTo >= 0 ? places[parentTo] : Place{};
      NodePose &local = result[i];
      if (s >= 0) {
        const glm::quat turn = r.facing * now[s].rotation * glm::conjugate(r.restFrom[s].rotation) * back;
        local.rotation = glm::normalize(glm::conjugate(parent.rotation) * turn * r.posture[i] * r.restTo[i].rotation);
        const SkeletonNode &rests = r.from.nodes[s];
        if (r.travels[i]) {
          const glm::vec3 at = r.restTo[i].position + r.facing * (now[s].position - r.restFrom[s].position) * r.larger;
          local.translation = glm::conjugate(parent.rotation) * (at - parent.position) / std::max(parent.scale, 1e-6f);
        } else {
          const Place before = rests.parent >= 0 ? r.restFrom[rests.parent] : Place{};
          const Place after = parentTo >= 0 ? r.restTo[parentTo] : Place{};
          const glm::vec3 moved = r.facing * (before.rotation * (pose[s].translation - rests.translation)) *
                                  (before.scale * r.larger / std::max(after.scale, 1e-6f));
          const glm::quat axes = parentTo >= 0 ? r.posture[parentTo] * after.rotation : after.rotation;
          local.translation = restTo[i].translation + glm::conjugate(axes) * moved;
        }
        for (int k = 0; k < 3; ++k)
          local.scale[k] = std::fabs(rests.scale[k]) > 1e-6f ? restTo[i].scale[k] * pose[s].scale[k] / rests.scale[k]
                                                             : restTo[i].scale[k];
        const glm::quat &q = local.rotation;
        values[i][0].emplace_back(local.translation, 0.0f);
        values[i][1].emplace_back(q.x, q.y, q.z, q.w);
        values[i][2].emplace_back(local.scale, 0.0f);
      }
      places[i] = placed(parent, local);
    }
  }

  AnimationClip converted;
  converted.name = clip.name;
  for (size_t i = 0; i < count; ++i) {
    if (r.sourceOf[i] < 0)
      continue;
    const glm::quat &q = restTo[i].rotation;
    const std::array<glm::vec4, 3> rest{glm::vec4(restTo[i].translation, 0.0f), glm::vec4(q.x, q.y, q.z, q.w),
                                        glm::vec4(restTo[i].scale, 0.0f)};
    for (size_t p = 0; p < 3; ++p) {
      std::vector<glm::vec4> &all = values[i][p];
      const bool turns = p == 1;
      // Rounding alone makes no channel: what stays at rest has none, what stays in one place a constant
      const float close = turns ? 1e-5f : 1e-5f * std::max(glm::length(rest[p]), 1e-3f);
      const auto stays = [&](const glm::vec4 &at) {
        for (const glm::vec4 &value : all)
          if (glm::length(value - at) > close && !(turns && glm::length(value + at) <= close))
            return false;
        return true;
      };
      if (stays(rest[p]))
        continue;
      if (stays(all.front()))
        std::fill(all.begin(), all.end(), glm::vec4(all.front()));
      AnimationChannel channel;
      channel.node = static_cast<int>(i);
      channel.path = turns    ? AnimationChannel::Path::Rotation
                     : p == 0 ? AnimationChannel::Path::Translation
                              : AnimationChannel::Path::Scale;
      channel.values = std::move(all);
      converted.addChannel(std::move(channel), times);
    }
  }
  converted.duration = clip.duration;
  return converted;
}

// A name that exporters give every clip
bool nameless(const std::string &name) {
  const std::string plain = [&] {
    std::string text;
    for (char c : name)
      text += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
  }();
  if (plain.find("mixamo.com") != std::string::npos || plain.find("take 001") != std::string::npos)
    return true;
  return plain.empty() || plain == "armatureaction" || plain == "action" ||
         (plain.rfind("animation ", 0) == 0 && plain.find_first_not_of("0123456789", 10) == std::string::npos);
}

// The clips of `source` for `target`; those named in `again` are made anew where they are, the others are added
ClipSharing::Result share(MeshAnimation &target, const MeshAnimation &source, const ClipSharing::Options &options,
                          const std::string &fallbackName, const std::vector<std::string> &again) {
  ClipSharing::Result result;
  std::vector<bool> moved(source.skeleton.nodes.size(), false);
  for (const AnimationClip &clip : source.clips) {
    for (const ConstantChannel &constant : clip.constants)
      moved[constant.node] = true;
    for (const AnimationChannel &channel : clip.channels)
      moved[channel.node] = true;
  }
  const Retarget retarget = plan(source.skeleton, target.skeleton, moved, options);
  // Key by key, only the names count: a part found besides them moves nothing
  const std::vector<int> &matches = retarget.match.nodes;
  for (size_t i = 0; i < moved.size(); ++i) {
    if (!moved[i])
      continue;
    ++result.animatedBones;
    result.bones += matches[i] >= 0;
    result.matches.push_back({source.skeleton.nodes[i].name,
                              matches[i] >= 0 ? target.skeleton.nodes[matches[i]].name : "", retarget.match.how[i]});
  }
  result.matched = result.bones > 0;
  result.posed = retarget.different;
  result.asked = retarget.asked;
  if (!result.matched)
    return result;

  const std::vector<Conversion> nodes =
      retarget.different ? std::vector<Conversion>() : conversions(source.skeleton, target.skeleton, matches);
  if (!options.name.empty() && source.clips.size() != 1)
    LOG_W("[Animation] \"%s\" can name the clip of a file with one, not with %d", options.name.c_str(),
          static_cast<int>(source.clips.size()));
  std::vector<std::pair<int, AnimationClip>> made; // where each goes, -1: after the others
  for (const AnimationClip &clip : source.clips) {
    std::string name = clip.name;
    if (source.clips.size() == 1 && !options.name.empty())
      name = options.name;
    else if (source.clips.size() == 1 && !fallbackName.empty() && nameless(clip.name))
      name = fallbackName;
    int at = target.findClip(name);
    // The only clip of a file that is made anew under another name is still that one
    if (at < 0 && source.clips.size() == 1 && again.size() == 1)
      at = target.findClip(again.front());
    if (at >= 0 && std::find(again.begin(), again.end(), target.clips[at].name) == again.end()) {
      if (source.clips.size() == 1)
        LOG_W("[Animation] the model has a clip called \"%s\" already: give this one another \"name\"", name.c_str());
      continue;
    }
    AnimationClip converted = retarget.different ? convertPoses(source, clip, retarget) : convert(clip, nodes);
    converted.name = name;
    if (at >= 0 || !converted.channels.empty() || !converted.constants.empty())
      made.emplace_back(at, std::move(converted));
  }
  for (auto &[at, clip] : made) {
    result.clips.push_back(clip.name);
    if (at >= 0) {
      target.clips[at] = std::move(clip);
    } else {
      target.clips.push_back(std::move(clip));
      ++result.added;
    }
  }
  if (!made.empty()) { // worked out from the clips there were
    target.firstFrames.clear();
    target.clipBases.clear();
  }
  return result;
}
} // namespace

bool ClipSharing::saysNothing(const std::string &clipName) { return nameless(clipName); }

ClipSharing::Result ClipSharing::add(MeshAnimation &target, const MeshAnimation &source, const Options &options) {
  return share(target, source, options, "", {});
}

bool ClipSharing::addFrom(MeshAnimation &target, const std::string &file, const Options &options) {
  const std::string path = EngineConfig::resolveAsset(file);
  const auto known = std::find_if(target.sharedFrom.begin(), target.sharedFrom.end(),
                                  [&](const Source &shared) { return shared.path == path; });
  if (known != target.sharedFrom.end() && known->options.name == options.name && known->options.bones == options.bones)
    return true;
  const std::shared_ptr<MeshAnimation> source = Mesh::parseAnimation(path);
  if (!source || source->clips.empty()) {
    LOG_W("[Animation] no clips to share in %s", path.c_str());
    return false;
  }
  const std::vector<std::string> before = known != target.sharedFrom.end() ? known->clips : std::vector<std::string>();
  const Result result = share(target, *source, options, std::filesystem::u8path(path).stem().u8string(), before);
  if (!result.matched) {
    LOG_W("[Animation] the clips of %s move no bone this model has", path.c_str());
    return false;
  }
  if (!before.empty() && result.clips.empty())
    return false; // said by share: the new name is another clip's
  Source shared{file, path, options, result.clips, result.matches, result.asked};
  if (known != target.sharedFrom.end())
    *known = std::move(shared);
  else
    target.sharedFrom.push_back(std::move(shared));
  LOG_I("[Animation] %d clips from %s (%d of the %d bones they move%s)", static_cast<int>(result.clips.size()),
        path.c_str(), result.bones, result.animatedBones, result.posed ? ", another rig" : "");
  if (result.bones * 2 < result.animatedBones && !result.posed)
    LOG_W("[Animation] most bones the clips of %s move are not in this model: they will look wrong", path.c_str());
  return true;
}

bool ClipSharing::removeFrom(MeshAnimation &target, const std::string &file) {
  const std::string path = EngineConfig::resolveAsset(file);
  const auto known = std::find_if(target.sharedFrom.begin(), target.sharedFrom.end(),
                                  [&](const Source &shared) { return shared.path == path; });
  if (known == target.sharedFrom.end())
    return false;
  const std::vector<std::string> &gone = known->clips;
  target.clips.erase(std::remove_if(target.clips.begin(), target.clips.end(),
                                    [&](const AnimationClip &clip) {
                                      return std::find(gone.begin(), gone.end(), clip.name) != gone.end();
                                    }),
                     target.clips.end());
  target.sharedFrom.erase(known);
  target.firstFrames.clear(); // worked out from the clips there were
  target.clipBases.clear();
  for (Source &left : target.sharedFrom)
    if (const std::shared_ptr<MeshAnimation> source = Mesh::parseAnimation(left.path)) {
      const Result result =
          share(target, *source, left.options, std::filesystem::u8path(left.path).stem().u8string(), left.clips);
      if (result.matched)
        left.clips = result.clips;
    }
  return true;
}
