// Converting animation clips from one skeleton to another with the same bones.

#include "rendering/resources/clipSharing.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/mesh.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
std::string plainName(const std::string &name) {
  const size_t prefix = name.find_last_of(":|");
  std::string plain;
  for (size_t i = prefix == std::string::npos ? 0 : prefix + 1; i < name.size(); ++i)
    if (const auto c = static_cast<unsigned char>(name[i]); std::isalnum(c) || c >= 0x80)
      plain += static_cast<char>(std::tolower(c));
  return plain;
}

// For each node of `from`, the node of `to` with its name, or -1. The same name first, then the same but for its spelling.
std::vector<int> matchNodes(const Skeleton &from, const Skeleton &to) {
  std::vector<int> matches(from.nodes.size(), -1);
  std::vector<bool> taken(to.nodes.size(), false);
  for (const bool plain : {false, true}) {
    std::unordered_map<std::string, int> byName;
    for (size_t i = 0; i < to.nodes.size(); ++i)
      if (!taken[i])
        byName.emplace(plain ? plainName(to.nodes[i].name) : to.nodes[i].name, static_cast<int>(i));
    byName.erase("");
    for (size_t i = 0; i < from.nodes.size(); ++i) {
      if (matches[i] >= 0)
        continue;
      const auto found = byName.find(plain ? plainName(from.nodes[i].name) : from.nodes[i].name);
      if (found == byName.end() || taken[found->second])
        continue;
      matches[i] = found->second;
      taken[found->second] = true;
    }
  }
  return matches;
}

// Where a node is at rest, in the model's space; the scale as one number
struct Place {
  glm::vec3 position{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  float scale = 1.0f;
};

std::vector<Place> restPlaces(const Skeleton &skeleton) {
  std::vector<Place> places(skeleton.nodes.size());
  for (int i : skeleton.order) {
    const SkeletonNode &node = skeleton.nodes[i];
    const Place parent = node.parent >= 0 ? places[node.parent] : Place{};
    places[i].position = parent.position + parent.rotation * (node.translation * parent.scale);
    places[i].rotation = glm::normalize(parent.rotation * node.rotation);
    places[i].scale = parent.scale * (std::fabs(node.scale.x) + std::fabs(node.scale.y) + std::fabs(node.scale.z)) / 3.0f;
  }
  return places;
}

// What a rounding error alone makes of no turn is no turn: a clip for the same skeleton stays as it was, to the bit
glm::quat clean(const glm::quat &q) { return std::fabs(q.w) > 0.9999999f ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f) : q; }

// How the values of one node's channels change
struct Conversion {
  int node = -1; // in the target; -1: it has none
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

std::vector<Conversion> conversions(const Skeleton &from, const Skeleton &to, const std::vector<int> &matches) {
  const std::vector<Place> restFrom = restPlaces(from), restTo = restPlaces(to);
  // How much larger the target is: its bones' lengths together against the source's
  float lengthFrom = 0.0f, lengthTo = 0.0f;
  for (size_t i = 0; i < matches.size(); ++i) {
    if (matches[i] < 0)
      continue;
    const int parentFrom = from.nodes[i].parent, parentTo = to.nodes[matches[i]].parent;
    lengthFrom += glm::distance(restFrom[i].position, parentFrom >= 0 ? restFrom[parentFrom].position : glm::vec3(0.0f));
    lengthTo += glm::distance(restTo[matches[i]].position, parentTo >= 0 ? restTo[parentTo].position : glm::vec3(0.0f));
  }
  const float larger = lengthFrom > 1e-6f && lengthTo > 1e-6f ? lengthTo / lengthFrom : 1.0f;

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
} // namespace

ClipSharing::Result ClipSharing::add(MeshAnimation &target, const MeshAnimation &source) {
  Result result;
  const std::vector<int> matches = matchNodes(source.skeleton, target.skeleton);
  const std::vector<Conversion> nodes = conversions(source.skeleton, target.skeleton, matches);
  std::vector<bool> moved(matches.size(), false);
  std::vector<AnimationClip> added;
  for (const AnimationClip &clip : source.clips) {
    for (const ConstantChannel &constant : clip.constants)
      moved[constant.node] = true;
    for (const AnimationChannel &channel : clip.channels)
      moved[channel.node] = true;
    if (target.findClip(clip.name) >= 0)
      continue;
    AnimationClip converted = convert(clip, nodes);
    if (!converted.channels.empty() || !converted.constants.empty())
      added.push_back(std::move(converted));
  }
  for (size_t i = 0; i < moved.size(); ++i) {
    result.animatedBones += moved[i];
    result.bones += moved[i] && matches[i] >= 0;
  }
  result.matched = result.bones > 0;
  result.added = static_cast<int>(added.size());
  for (AnimationClip &clip : added)
    target.clips.push_back(std::move(clip));
  return result;
}

bool ClipSharing::addFrom(MeshAnimation &target, const std::string &file) {
  const std::string path = EngineConfig::resolveAsset(file);
  if (std::find(target.sharedFrom.begin(), target.sharedFrom.end(), path) != target.sharedFrom.end())
    return true;
  const std::shared_ptr<MeshAnimation> source = Mesh::parseAnimation(path);
  if (!source || source->clips.empty()) {
    LOG_W("[Animation] no clips to share in %s", path.c_str());
    return false;
  }
  const Result result = add(target, *source);
  if (!result.matched) {
    LOG_W("[Animation] the clips of %s move no bone this model has", path.c_str());
    return false;
  }
  target.sharedFrom.push_back(path);
  LOG_I("[Animation] %d clips from %s (%d of the %d bones they move)", result.added, path.c_str(), result.bones,
        result.animatedBones);
  if (result.bones * 2 < result.animatedBones)
    LOG_W("[Animation] most bones the clips of %s move are not in this model: they will look wrong", path.c_str());
  return true;
}
