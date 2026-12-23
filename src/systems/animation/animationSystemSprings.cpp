// Spring bones on the animated pose: secondary motion for capes, hair, ropes, tails and banners.
// Uses the UniVRM 0.x Verlet model in world space, running in AnimationSystem::pose after look-at and pose overrides
// and before the joint matrices are built, across worker threads.

#include "components/transform.h"
#include "foundation/logger.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace {
constexpr float kFixedStep = 1.0f / 60.0f;
constexpr int kMaxSubsteps = 4;
constexpr float kResetDeltaTime = 0.25f;
constexpr float kTeleportDistance2 = 4.0f; // 2 m squared

glm::mat4 localMatrix(const NodePose &pose) {
  const glm::quat &q = pose.rotation;
  const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
  const float xz = q.x * q.z, xy = q.x * q.y, yz = q.y * q.z;
  const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
  glm::mat4 m;
  m[0] = glm::vec4(1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy), 0.0f) * pose.scale.x;
  m[1] = glm::vec4(2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx), 0.0f) * pose.scale.y;
  m[2] = glm::vec4(2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy), 0.0f) * pose.scale.z;
  m[3] = glm::vec4(pose.translation, 1.0f);
  return m;
}

void computeGlobals(const Skeleton &skeleton, const std::vector<NodePose> &pose, std::vector<glm::mat4> &globals) {
  globals.resize(skeleton.nodes.size());
  for (int node : skeleton.order) {
    const glm::mat4 local = localMatrix(pose[node]);
    const int parent = skeleton.nodes[node].parent;
    globals[node] = parent >= 0 ? SkeletonPose::detail::affineProduct(globals[parent], local) : local;
  }
}

bool isFiniteVec3(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool isFiniteQuat(const glm::quat &q) {
  return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
}

bool sameFloat(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }

bool sameVec3(const glm::vec3 &a, const glm::vec3 &b) {
  return sameFloat(a.x, b.x) && sameFloat(a.y, b.y) && sameFloat(a.z, b.z);
}

bool sameChain(const SpringChain &a, const SpringChain &b) {
  return a.root == b.root && sameFloat(a.stiffness, b.stiffness) && sameFloat(a.drag, b.drag) &&
         sameVec3(a.gravity, b.gravity) && sameFloat(a.radius, b.radius) && a.enabled == b.enabled;
}

bool sameCollider(const SpringCollider &a, const SpringCollider &b) {
  return a.bone == b.bone && sameVec3(a.offset, b.offset) && sameVec3(a.tail, b.tail) && sameFloat(a.radius, b.radius);
}

bool sameChains(const std::vector<SpringChain> &a, const std::vector<SpringChain> &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (!sameChain(a[i], b[i]))
      return false;
  return true;
}

bool sameColliders(const std::vector<SpringCollider> &a, const std::vector<SpringCollider> &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (!sameCollider(a[i], b[i]))
      return false;
  return true;
}

// Converts a world-space delta rotation into parentWorld's local space, including mirrored (det < 0) parents
glm::quat localDeltaRotation(const glm::mat4 &parentWorld, const glm::quat &deltaWorld) {
  glm::mat3 basis(parentWorld);
  for (int c = 0; c < 3; ++c) {
    const float length = glm::length(basis[c]);
    if (length > 1e-8f)
      basis[c] /= length;
  }
  if (glm::determinant(basis) < 0.0f) {
    const glm::mat3 deltaLocal = glm::transpose(basis) * glm::mat3_cast(deltaWorld) * basis;
    return glm::normalize(glm::quat_cast(deltaLocal));
  }
  const glm::quat parentRot = glm::normalize(glm::quat_cast(basis));
  return glm::normalize(glm::inverse(parentRot) * deltaWorld * parentRot);
}

// Smallest rotation that carries unit vector `from` onto unit vector `to`
glm::quat rotationBetween(const glm::vec3 &from, const glm::vec3 &to) {
  const float d = glm::dot(from, to);
  if (d >= 1.0f - 1e-6f)
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  if (d <= -1.0f + 1e-6f) {
    glm::vec3 axis = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), from);
    if (glm::dot(axis, axis) < 1e-6f)
      axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), from);
    return glm::angleAxis(glm::pi<float>(), glm::normalize(axis));
  }
  const glm::vec3 c = glm::cross(from, to);
  return glm::normalize(glm::quat(1.0f + d, c.x, c.y, c.z));
}

// Computes the bone's world-space head, unit direction and length from its animated world transform
bool animatedTailOf(int child, const glm::mat4 &nodeWorld, const glm::mat4 &parentWorld,
                    const std::vector<NodePose> &animPose, glm::vec3 &outHead, glm::vec3 &outDir, float &outLength) {
  outHead = glm::vec3(nodeWorld[3]);
  if (child >= 0) {
    const glm::vec3 tail = glm::vec3(nodeWorld * glm::vec4(animPose[child].translation, 1.0f));
    const glm::vec3 diff = tail - outHead;
    outLength = glm::length(diff);
    if (outLength > 1e-5f) {
      outDir = diff / outLength;
      return true;
    }
  }
  const glm::vec3 parentPos = glm::vec3(parentWorld[3]);
  const glm::vec3 diff = outHead - parentPos;
  outLength = glm::length(diff);
  if (outLength > 1e-5f) {
    outDir = diff / outLength;
    return true;
  }
  return false;
}
} // namespace

void AnimationSystem::resetSpringBones(Entity entity) {
  auto it = m_springStates.find(entity);
  if (it != m_springStates.end())
    it->second.needsReset = true;
  auto posed = m_posed.find(entity);
  if (posed != m_posed.end())
    posed->second.due = 0.0f;
}

void AnimationSystem::prepareSpringBones(SpringState &state, const SpringBones &component,
                                         const MeshAnimation &animation, uint32_t meshHandle) {
  const Skeleton &skeleton = animation.skeleton;
  const size_t nodeCount = skeleton.nodes.size();

  if (state.animation == &animation && state.meshHandle == meshHandle && state.nodeCount == nodeCount &&
      sameChains(state.cachedChains, component.chains) && sameColliders(state.cachedColliders, component.colliders))
    return;

  auto applyChainParams = [](SpringState::Chain &resolved, const SpringChain &chain) {
    resolved.stiffness = std::isfinite(chain.stiffness) ? std::max(chain.stiffness, 0.0f) : 1.0f;
    resolved.drag = std::isfinite(chain.drag) ? std::clamp(chain.drag, 0.0f, 1.0f) : 0.4f;
    resolved.gravity = isFiniteVec3(chain.gravity) ? chain.gravity : glm::vec3(0.0f, -1.0f, 0.0f);
    resolved.radius = std::isfinite(chain.radius) ? std::max(chain.radius, 0.0f) : 0.02f;
  };
  auto applyColliderParams = [&](SpringState::Collider &resolved, const SpringCollider &col) {
    auto finiteVec3 = [&](const glm::vec3 &v, const char *field) -> glm::vec3 {
      if (isFiniteVec3(v))
        return v;
      if (state.warnedMissing.insert(std::string("#nonfinite:") + col.bone + ":" + field).second)
        LOG_W("[Animation] springBones: collider on \"%s\" has non-finite %s; using (0, 0, 0)", col.bone.c_str(),
              field);
      return glm::vec3(0.0f);
    };
    resolved.offset = finiteVec3(col.offset, "offset");
    resolved.tail = finiteVec3(col.tail, "tail");
    resolved.radius = std::isfinite(col.radius) ? std::max(col.radius, 0.0f) : 0.1f;
  };

  bool topologyChanged = state.animation != &animation || state.meshHandle != meshHandle ||
                         state.nodeCount != nodeCount || state.cachedChains.size() != component.chains.size() ||
                         state.cachedColliders.size() != component.colliders.size();
  if (!topologyChanged) {
    for (size_t i = 0; i < component.chains.size(); ++i)
      if (state.cachedChains[i].root != component.chains[i].root ||
          state.cachedChains[i].enabled != component.chains[i].enabled) {
        topologyChanged = true;
        break;
      }
  }
  if (!topologyChanged) {
    for (size_t i = 0; i < component.colliders.size(); ++i)
      if (state.cachedColliders[i].bone != component.colliders[i].bone) {
        topologyChanged = true;
        break;
      }
  }

  if (!topologyChanged) {
    for (SpringState::Chain &chain : state.chains)
      if (chain.sourceIndex < component.chains.size())
        applyChainParams(chain, component.chains[chain.sourceIndex]);
    for (SpringState::Collider &col : state.colliders)
      if (col.sourceIndex < component.colliders.size())
        applyColliderParams(col, component.colliders[col.sourceIndex]);
    state.cachedChains = component.chains;
    state.cachedColliders = component.colliders;
    return;
  }

  state.animation = &animation;
  state.meshHandle = meshHandle;
  state.nodeCount = nodeCount;
  state.cachedChains = component.chains;
  state.cachedColliders = component.colliders;
  state.needsReset = true;
  state.chains.clear();
  state.colliders.clear();

  auto warnMissing = [&](const std::string &name) {
    if (state.warnedMissing.insert(name).second)
      LOG_W("[Animation] springBones: bone \"%s\" is not in the skeleton", name.c_str());
  };

  std::vector<uint8_t> isJoint(nodeCount, 0);
  for (int jointNode : skeleton.jointNodes)
    if (jointNode >= 0 && static_cast<size_t>(jointNode) < nodeCount)
      isJoint[jointNode] = 1;

  // Prefer the first child joint with a non-zero rest offset; fall back to any child node (e.g. a rigid Tip)
  auto firstChildOf = [&](int node) -> int {
    int fallback = -1;
    for (size_t i = 0; i < nodeCount; ++i) {
      if (skeleton.nodes[i].parent != node)
        continue;
      if (glm::length(skeleton.nodes[i].translation) <= 1e-5f)
        continue;
      if (isJoint[i])
        return static_cast<int>(i);
      if (fallback < 0)
        fallback = static_cast<int>(i);
    }
    return fallback;
  };

  // A node swings with the chain of the nearest root above it, so a chain whose root lies inside another chain takes
  // over its own branch (with its own settings) and nothing is simulated twice. Chains go parents first: an inner one
  // hangs from where the outer one has just moved its root.
  std::vector<int> orderIndex(nodeCount, 0);
  for (size_t i = 0; i < skeleton.order.size(); ++i)
    orderIndex[skeleton.order[i]] = static_cast<int>(i);
  std::vector<SpringState::Chain> resolvedChains;
  for (size_t idx = 0; idx < component.chains.size(); ++idx) {
    const SpringChain &chain = component.chains[idx];
    if (!chain.enabled || chain.root.empty())
      continue;
    const int rootNode = findSkeletonNode(skeleton, chain.root);
    if (rootNode < 0) {
      warnMissing(chain.root);
      continue;
    }
    SpringState::Chain resolved;
    resolved.sourceIndex = idx;
    resolved.root = rootNode;
    applyChainParams(resolved, chain);
    resolvedChains.push_back(std::move(resolved));
  }
  std::stable_sort(resolvedChains.begin(), resolvedChains.end(),
                   [&](const SpringState::Chain &a, const SpringState::Chain &b) {
                     return orderIndex[a.root] < orderIndex[b.root];
                   });

  std::vector<int> chainAtRoot(nodeCount, -1);
  for (size_t i = 0; i < resolvedChains.size(); ++i) {
    int &at = chainAtRoot[resolvedChains[i].root];
    if (at < 0)
      at = static_cast<int>(i);
    else if (state.warnedMissing.insert("#twice:" + skeleton.nodes[resolvedChains[i].root].name).second)
      LOG_W("[Animation] springBones: two chains hang from \"%s\"; the first one is used",
            skeleton.nodes[resolvedChains[i].root].name.c_str());
  }
  std::vector<int> owner(nodeCount, -1);
  for (int node : skeleton.order) {
    const int parent = skeleton.nodes[node].parent;
    if (parent < 0)
      continue;
    owner[node] = chainAtRoot[parent] >= 0 ? chainAtRoot[parent] : owner[parent];
    if (owner[node] >= 0) {
      SpringState::Node entry;
      entry.node = node;
      entry.child = firstChildOf(node);
      resolvedChains[owner[node]].nodes.push_back(entry);
    }
  }
  for (size_t i = 0; i < resolvedChains.size(); ++i) {
    SpringState::Chain &chain = resolvedChains[i];
    if (chainAtRoot[chain.root] != static_cast<int>(i) || chain.nodes.empty())
      continue;
    chain.rootSimulated = owner[chain.root] >= 0;
    state.chains.push_back(std::move(chain));
  }

  for (size_t idx = 0; idx < component.colliders.size(); ++idx) {
    const SpringCollider &col = component.colliders[idx];
    if (col.bone.empty())
      continue;
    const int boneNode = findSkeletonNode(skeleton, col.bone);
    if (boneNode < 0) {
      warnMissing(col.bone);
      continue;
    }
    SpringState::Collider resolved;
    resolved.sourceIndex = idx;
    resolved.bone = boneNode;
    applyColliderParams(resolved, col);
    state.colliders.push_back(resolved);
  }
}

void AnimationSystem::applySpringBones(const PoseJob &job, std::vector<NodePose> &pose, PoseScratch &scratch) const {
  const Skeleton &skeleton = job.animation->skeleton;
  SpringState &state = *job.springs;
  if (state.chains.empty())
    return;

  computeGlobals(skeleton, pose, scratch.globals);

  const glm::mat4 &world = job.world;
  const glm::vec3 entityPos(world[3]);
  const float entityScale = std::max(
      {glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])), 1e-4f});

  const glm::vec3 moved = entityPos - state.lastEntityPos;
  const bool teleported = state.initialized && glm::dot(moved, moved) > kTeleportDistance2;
  const bool reset = !state.initialized || state.needsReset || job.deltaTime > kResetDeltaTime || teleported;

  auto isRagdollOwned = [&](int node) -> bool {
    return job.external && job.external->weight >= 0.999f && node >= 0 &&
           static_cast<size_t>(node) < job.external->active.size() && job.external->active[node] != 0;
  };

  if (reset) {
    state.lastEntityPos = entityPos;
    state.accumulator = 0.0f;
    state.initialized = true;
    state.needsReset = false;
    for (SpringState::Chain &chain : state.chains) {
      for (SpringState::Node &node : chain.nodes) {
        if (node.node < 0 || static_cast<size_t>(node.node) >= pose.size())
          continue;
        const int child = (node.child >= 0 && static_cast<size_t>(node.child) < pose.size()) ? node.child : -1;
        const int parent = skeleton.nodes[node.node].parent;
        const glm::mat4 nodeWorld = SkeletonPose::detail::affineProduct(world, scratch.globals[node.node]);
        const glm::mat4 parentWorld =
            parent >= 0 ? SkeletonPose::detail::affineProduct(world, scratch.globals[parent]) : world;
        glm::vec3 head, dir;
        float length = 0.0f;
        if (animatedTailOf(child, nodeWorld, parentWorld, pose, head, dir, length))
          node.current = node.previous = head + dir * length;
        else
          node.current = node.previous = head;
        node.simulatedRotation = pose[node.node].rotation;
      }
    }
    return;
  }

  if (job.deltaTime > 0.0f) {
    state.lastEntityPos = entityPos;
    state.accumulator += job.deltaTime;
    int substeps = static_cast<int>((state.accumulator + 1e-5f) / kFixedStep);
    if (substeps > kMaxSubsteps) {
      substeps = kMaxSubsteps;
      state.accumulator = 0.0f;
    } else {
      state.accumulator = std::max(0.0f, state.accumulator - static_cast<float>(substeps) * kFixedStep);
    }

    if (substeps > 0) {
      scratch.springColliders.clear();
      scratch.springColliders.reserve(state.colliders.size());
      for (const SpringState::Collider &col : state.colliders) {
        if (col.bone < 0 || static_cast<size_t>(col.bone) >= scratch.globals.size())
          continue;
        const glm::mat4 boneWorld = SkeletonPose::detail::affineProduct(world, scratch.globals[col.bone]);
        scratch.springColliders.push_back({glm::vec3(boneWorld * glm::vec4(col.offset, 1.0f)),
                                           glm::vec3(boneWorld * glm::vec4(col.tail, 1.0f)), col.radius * entityScale});
      }

      // World-space transforms of simulated nodes (scratch.animated reused as worldSimGlobals)
      std::vector<glm::mat4> &worldSim = scratch.animated;
      worldSim.resize(skeleton.nodes.size());

      for (int step = 0; step < substeps; ++step) {
        for (SpringState::Chain &chain : state.chains) {
          if (chain.root < 0 || static_cast<size_t>(chain.root) >= scratch.globals.size())
            continue;
          // An inner chain's root was just placed by the outer chain this step; any other root hangs as animated
          if (!chain.rootSimulated)
            worldSim[chain.root] = SkeletonPose::detail::affineProduct(world, scratch.globals[chain.root]);
          const float chainRadius = chain.radius * entityScale;

          for (SpringState::Node &node : chain.nodes) {
            if (node.node < 0 || static_cast<size_t>(node.node) >= pose.size())
              continue;
            const int child = (node.child >= 0 && static_cast<size_t>(node.child) < pose.size()) ? node.child : -1;
            const int parent = skeleton.nodes[node.node].parent;
            const glm::mat4 &parentWorld = parent >= 0 ? worldSim[parent] : world;
            const glm::mat4 animNodeWorld =
                SkeletonPose::detail::affineProduct(parentWorld, localMatrix(pose[node.node]));

            glm::vec3 head, animDir;
            float boneLength = 0.0f;
            const bool validBone = animatedTailOf(child, animNodeWorld, parentWorld, pose, head, animDir, boneLength);

            if (!validBone || isRagdollOwned(node.node)) {
              node.simulatedRotation = pose[node.node].rotation;
              node.current = node.previous = validBone ? head + animDir * boneLength : head;
              worldSim[node.node] = animNodeWorld;
              continue;
            }

            if (!isFiniteVec3(node.current) || !isFiniteVec3(node.previous))
              node.current = node.previous = head + animDir * boneLength;

            glm::vec3 next = node.current + (node.current - node.previous) * (1.0f - chain.drag) +
                             animDir * (chain.stiffness * kFixedStep) + chain.gravity * kFixedStep;
            glm::vec3 toNext = next - head;
            float len2 = glm::dot(toNext, toNext);
            next = head + (len2 > 1e-10f ? toNext / std::sqrt(len2) : animDir) * boneLength;

            for (const PoseScratch::WorldCollider &col : scratch.springColliders) {
              const glm::vec3 ab = col.b - col.a;
              const float abLen2 = glm::dot(ab, ab);
              const float t = abLen2 > 1e-10f ? std::clamp(glm::dot(next - col.a, ab) / abLen2, 0.0f, 1.0f) : 0.0f;
              const glm::vec3 closest = col.a + ab * t;
              const glm::vec3 delta = next - closest;
              const float dist2 = glm::dot(delta, delta);
              const float minDist = col.radius + chainRadius;
              if (dist2 < minDist * minDist) {
                const glm::vec3 normal = dist2 > 1e-10f ? delta / std::sqrt(dist2) : animDir;
                next = closest + normal * minDist;
                toNext = next - head;
                len2 = glm::dot(toNext, toNext);
                next = head + (len2 > 1e-10f ? toNext / std::sqrt(len2) : animDir) * boneLength;
              }
            }

            if (!isFiniteVec3(next)) {
              node.current = node.previous = head + animDir * boneLength;
              node.simulatedRotation = pose[node.node].rotation;
              worldSim[node.node] = animNodeWorld;
              continue;
            }

            node.previous = node.current;
            node.current = next;

            const glm::vec3 simVec = node.current - head;
            const float simLen2 = glm::dot(simVec, simVec);
            const glm::vec3 simDir = simLen2 > 1e-10f ? simVec / std::sqrt(simLen2) : animDir;
            const glm::quat deltaWorld = rotationBetween(animDir, simDir);
            const glm::quat deltaLocal = localDeltaRotation(parentWorld, deltaWorld);
            const glm::quat simLocal = glm::normalize(deltaLocal * pose[node.node].rotation);

            if (!isFiniteQuat(simLocal)) {
              node.current = node.previous = head + animDir * boneLength;
              node.simulatedRotation = pose[node.node].rotation;
              worldSim[node.node] = animNodeWorld;
              continue;
            }

            node.simulatedRotation = simLocal;
            NodePose simPose = pose[node.node];
            simPose.rotation = simLocal;
            worldSim[node.node] = SkeletonPose::detail::affineProduct(parentWorld, localMatrix(simPose));
          }
        }
      }
    }
  }

  // Apply the simulated local rotations (also when deltaTime == 0, so pausing holds the pose)
  if (job.springWeight > 0.0f) {
    for (const SpringState::Chain &chain : state.chains) {
      for (const SpringState::Node &node : chain.nodes) {
        if (node.node < 0 || static_cast<size_t>(node.node) >= pose.size() || isRagdollOwned(node.node))
          continue;
        if (job.springWeight >= 0.999f)
          pose[node.node].rotation = node.simulatedRotation;
        else
          pose[node.node].rotation = glm::slerp(pose[node.node].rotation, node.simulatedRotation, job.springWeight);
      }
    }
  }
}

void AnimationSystem::springBoneDebug(Entity entity, std::vector<SpringDebugSegment> &segments,
                                      std::vector<SpringDebugCollider> &colliders) const {
  segments.clear();
  colliders.clear();
  const auto stateIt = m_springStates.find(entity);
  if (stateIt == m_springStates.end())
    return;
  const SpringState &state = stateIt->second;
  if (!state.animation)
    return;
  const std::vector<glm::mat4> *globals = getNodeGlobals(entity);
  const Transform *transform = m_componentManager.tryGet<Transform>(entity);
  if (!globals || !transform || globals->size() != state.animation->skeleton.nodes.size())
    return;

  const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
  const float entityScale = std::max(
      {glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])), 1e-4f});

  for (const SpringState::Chain &chain : state.chains) {
    for (const SpringState::Node &node : chain.nodes) {
      const glm::mat4 nodeWorld = SkeletonPose::detail::affineProduct(world, (*globals)[node.node]);
      const glm::vec3 head(nodeWorld[3]);
      glm::vec3 tail = node.current;
      if (!state.initialized) {
        if (node.child >= 0) {
          const glm::mat4 childWorld = SkeletonPose::detail::affineProduct(world, (*globals)[node.child]);
          tail = glm::vec3(childWorld[3]);
        } else {
          const int parent = state.animation->skeleton.nodes[node.node].parent;
          const glm::vec3 parentPos = parent >= 0
                                          ? glm::vec3(SkeletonPose::detail::affineProduct(world, (*globals)[parent])[3])
                                          : glm::vec3(world[3]);
          tail = head + (head - parentPos);
        }
      }
      segments.push_back({head, tail});
    }
  }

  for (const SpringState::Collider &col : state.colliders) {
    const glm::mat4 boneWorld = SkeletonPose::detail::affineProduct(world, (*globals)[col.bone]);
    colliders.push_back({glm::vec3(boneWorld * glm::vec4(col.offset, 1.0f)),
                         glm::vec3(boneWorld * glm::vec4(col.tail, 1.0f)), col.radius * entityScale});
  }
}
