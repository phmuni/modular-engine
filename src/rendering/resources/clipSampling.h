#pragma once
// Reading an animation clip at a time: what the AnimationSystem poses models with, and what converts clips from one
// skeleton to another (clipSharing.h).

#include "rendering/resources/mesh.h"
#include <cstdint>
#include <vector>

namespace ClipSampling {

// The pose of `clip` at `time` (seconds, held at its ends) over the rest pose. With `active` (a flag per node), only
// the nodes flagged are posed; the others hold the clip's constant channels over the rest pose, not what the clip does
// to them.
void sample(const MeshAnimation &animation, const AnimationClip &clip, float time, std::vector<NodePose> &pose,
            const uint8_t *active = nullptr);

// The clip's starting point for sampling (kept in the model): must be there before several threads sample the clip
const std::vector<NodePose> &clipBase(const MeshAnimation &animation, const AnimationClip &clip);

// Where `t` falls between two keys: the earlier key, how far toward the next (0 to 1) and the seconds between them
void locate(const std::vector<float> &times, float t, size_t &key, float &blend, float &interval);

// A cubic spline from p0 to p1, leaving with tangent m0 and arriving with m1, at t (0 to 1)
glm::vec4 hermite(const glm::vec4 &p0, const glm::vec4 &m0, const glm::vec4 &p1, const glm::vec4 &m1, float t);

} // namespace ClipSampling
