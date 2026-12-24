#include "rendering/resources/clipSampling.h"

#include "rendering/resources/skeletonPose.h"
#include <algorithm>
#include <cmath>

namespace {
glm::quat toQuat(const glm::vec4 &v) { return glm::normalize(glm::quat(v.w, v.x, v.y, v.z)); }

// Writes a clip's constant channels over a pose
void layConstants(const AnimationClip &clip, std::vector<NodePose> &pose) {
  for (const ConstantChannel &constant : clip.constants) {
    if (constant.node < 0 || constant.node >= static_cast<int>(pose.size()))
      continue;
    NodePose &node = pose[constant.node];
    if (constant.path == AnimationChannel::Path::Rotation)
      node.rotation = glm::quat(constant.value.w, constant.value.x, constant.value.y, constant.value.z);
    else if (constant.path == AnimationChannel::Path::Translation)
      node.translation = glm::vec3(constant.value);
    else
      node.scale = glm::vec3(constant.value);
  }
}
} // namespace

void ClipSampling::locate(const std::vector<float> &times, float t, size_t &key, float &blend, float &interval) {
  if (!(t > times.front()) || times.size() == 1) { // (a t that is not a number too: no key is past it)
    key = 0;
    blend = 0.0f;
    interval = 0.0f;
    return;
  }
  if (t >= times.back()) {
    key = times.size() - 1;
    blend = 0.0f;
    interval = 0.0f;
    return;
  }
  key = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), t) - times.begin()) - 1;
  interval = times[key + 1] - times[key];
  blend = interval > 0.0f ? (t - times[key]) / interval : 0.0f;
}

glm::vec4 ClipSampling::hermite(const glm::vec4 &p0, const glm::vec4 &m0, const glm::vec4 &p1, const glm::vec4 &m1,
                                float t) {
  const float t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * p1 + (t3 - t2) * m1;
}

const std::vector<NodePose> &ClipSampling::clipBase(const MeshAnimation &animation, const AnimationClip &clip) {
  if (animation.clipBases.size() != animation.clips.size())
    animation.clipBases.resize(animation.clips.size());
  std::vector<NodePose> &base = animation.clipBases[static_cast<size_t>(&clip - animation.clips.data())];
  if (base.size() != animation.skeleton.nodes.size()) {
    base = animation.restPose.size() == animation.skeleton.nodes.size() ? animation.restPose
                                                                        : SkeletonPose::rest(animation.skeleton);
    layConstants(clip, base);
  }
  return base;
}

void ClipSampling::sample(const MeshAnimation &animation, const AnimationClip &clip, float time,
                          std::vector<NodePose> &pose, const uint8_t *active) {
  // The clip's base (the rest pose with its constant channels) is copied over what is there, with no new buffer; the
  // channels that change are then written over it
  if (static_cast<size_t>(&clip - animation.clips.data()) < animation.clips.size()) {
    pose = ClipSampling::clipBase(animation, clip);
  } else {
    pose = SkeletonPose::rest(animation.skeleton);
    layConstants(clip, pose);
  }
  const int nodeCount = static_cast<int>(pose.size());
  for (const AnimationTrack &track : clip.tracks) {
    // Where `time` falls is the same for every channel of the track, so it is looked for once, when one is wanted
    bool located = false;
    size_t key = 0, next = 0;
    float blend = 0.0f, interval = 0.0f;
    for (size_t c = track.firstChannel; c < track.firstChannel + track.channelCount; ++c) {
      const AnimationChannel &channel = clip.channels[c];
      if (channel.node < 0 || channel.node >= nodeCount || (active && !active[channel.node]))
        continue;
      if (!located) {
        locate(track.times, time, key, blend, interval);
        next = std::min(key + 1, track.times.size() - 1);
        located = true;
      }
      NodePose &node = pose[channel.node];
      const bool isRotation = channel.path == AnimationChannel::Path::Rotation;
      glm::vec4 value;
      switch (channel.interpolation) {
      case AnimationChannel::Interpolation::Step:
        value = channel.values[key];
        if (isRotation) {
          node.rotation = glm::quat(value.w, value.x, value.y, value.z); // unit since it was added
          continue;
        }
        break;
      case AnimationChannel::Interpolation::Linear:
        if (isRotation) {
          const glm::vec4 &a = channel.values[key];
          if (blend == 0.0f) {
            node.rotation = glm::quat(a.w, a.x, a.y, a.z);
            continue;
          }
          const glm::vec4 &b = channel.values[next];
          const glm::vec3 arc = channel.arcs[key];
          glm::vec4 r;
          if (arc.x == 0.0f) {
            r = glm::normalize(glm::mix(a, b, blend));
          } else {
            // sin((1-t)w) / sin(w) = cos(tw) - cot(w) sin(tw): one sine and one cosine of the same angle
            const float angle = blend * arc.x;
            const float sine = std::sin(angle), cosine = std::cos(angle);
            r = a * (cosine - arc.z * sine) + b * (sine * arc.y);
          }
          node.rotation = glm::quat(r.w, r.x, r.y, r.z);
          continue;
        }
        value = glm::mix(channel.values[key], channel.values[next], blend);
        break;
      case AnimationChannel::Interpolation::CubicSpline: {
        // Three values per key: in-tangent, value, out-tangent; tangents scale with the time between keys
        const glm::vec4 &p0 = channel.values[key * 3 + 1], &m0 = channel.values[key * 3 + 2];
        const glm::vec4 &p1 = channel.values[next * 3 + 1], &m1 = channel.values[next * 3];
        value = key == next ? p0 : hermite(p0, m0 * interval, p1, m1 * interval, blend);
        if (isRotation) {
          node.rotation = toQuat(value);
          continue;
        }
        break;
      }
      }
      if (channel.path == AnimationChannel::Path::Translation)
        node.translation = glm::vec3(value);
      else
        node.scale = glm::vec3(value);
    }
  }
}
