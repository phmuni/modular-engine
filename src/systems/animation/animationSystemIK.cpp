// Inverse kinematics on the animated pose: foot IK, look-at and the pose a ragdoll hands over. They run in
// AnimationSystem::pose after the clips and layers, on the local pose, before the joint matrices are made, by several
// threads at once.

#include "components/animator.h"
#include "components/characterController.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/transform.h"
#include "foundation/logger.h"
#include "rendering/resources/skeletonPose.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace {
glm::mat4 localMatrix(const NodePose &pose) {
  return glm::translate(glm::mat4(1.0f), pose.translation) * glm::mat4_cast(pose.rotation) *
         glm::scale(glm::mat4(1.0f), pose.scale);
}

void computeGlobals(const Skeleton &skeleton, const std::vector<NodePose> &pose, std::vector<glm::mat4> &globals) {
  globals.resize(skeleton.nodes.size());
  for (int node : skeleton.order) {
    const glm::mat4 local = localMatrix(pose[node]);
    const int parent = skeleton.nodes[node].parent;
    globals[node] = parent >= 0 ? globals[parent] * local : local;
  }
}

// The rotation of a matrix, with whatever scale it has taken out
glm::quat rotationOf(const glm::mat4 &matrix) {
  glm::mat3 basis(matrix);
  for (int c = 0; c < 3; ++c) {
    const float length = glm::length(basis[c]);
    if (length > 1e-8f)
      basis[c] /= length;
  }
  return glm::normalize(glm::quat_cast(basis));
}

glm::quat worldRotationOf(const std::vector<glm::mat4> &globals, int node) {
  return node >= 0 ? rotationOf(globals[node]) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
}

// Sets a node's local rotation so that its world rotation is `world`, given its parent's
void setWorldRotation(std::vector<NodePose> &pose, int node, const glm::quat &world, const glm::quat &parentWorld) {
  pose[node].rotation = glm::normalize(glm::inverse(parentWorld) * world);
}

// The character a model belongs to: its CharacterController or the nearest up the parents; null without one
const CharacterController *characterOf(ComponentManager &components, Entity entity) {
  for (int hops = 0; entity >= 0 && hops < 64; ++hops) {
    if (const CharacterController *controller = components.tryGet<CharacterController>(entity))
      return controller;
    const Parent *parent = components.tryGet<Parent>(entity);
    entity = parent ? parent->entity : -1;
  }
  return nullptr;
}
} // namespace

// ---- Foot IK ----

const AnimationSystem::FootRig &AnimationSystem::footRigOf(const std::shared_ptr<const AnimationGraph> &graph,
                                                           const MeshAnimation &animation) {
  const auto key = std::make_pair(graph.get(), &animation);
  auto found = m_footRigs.find(key);
  if (found != m_footRigs.end())
    return found->second.rig;
  CachedFootRig cached;
  cached.graph = graph; // holding it keeps its address from being reused while the entry points at it
  const Skeleton &skeleton = animation.skeleton;
  FootRig &rig = cached.rig;
  if (graph->footIK.legs.empty()) {
    const HumanoidRig humanoid = detectHumanoid(skeleton);
    for (const HumanoidRig::Leg &leg : humanoid.legs)
      if (leg.hip >= 0 && leg.knee >= 0 && leg.foot >= 0)
        rig.legs.push_back({leg.hip, leg.knee, leg.foot});
    rig.pelvis = humanoid.hips;
  } else {
    for (const AnimationGraph::FootIK::Leg &leg : graph->footIK.legs) {
      const FootRig::Leg nodes{findSkeletonNode(skeleton, leg.hip), findSkeletonNode(skeleton, leg.knee),
                               findSkeletonNode(skeleton, leg.foot)};
      if (nodes.hip < 0 || nodes.knee < 0 || nodes.foot < 0)
        LOG_W("[Animation] footIK: the leg %s / %s / %s is not in the skeleton", leg.hip.c_str(), leg.knee.c_str(),
              leg.foot.c_str());
      else
        rig.legs.push_back(nodes);
    }
  }
  if (!graph->footIK.pelvis.empty()) {
    rig.pelvis = findSkeletonNode(skeleton, graph->footIK.pelvis);
    if (rig.pelvis < 0)
      LOG_W("[Animation] footIK: the pelvis \"%s\" is not in the skeleton", graph->footIK.pelvis.c_str());
  } else if (rig.pelvis < 0) {
    rig.pelvis = detectHumanoid(skeleton).hips;
  }
  // Only two legs are smoothed (a human's); a rig with other numbers uses the first two it has
  if (rig.legs.size() > 2)
    rig.legs.resize(2);
  rig.valid = !rig.legs.empty() && rig.pelvis >= 0;
  if (!rig.valid)
    LOG_W("[Animation] footIK: no legs found in the skeleton; name them with \"footIK\": { \"legs\": [...] }");
  std::vector<NodePose> rest = SkeletonPose::rest(skeleton);
  std::vector<glm::mat4> globals;
  computeGlobals(skeleton, rest, globals);
  for (const FootRig::Leg &leg : rig.legs)
    rig.ankle = std::max(rig.ankle, globals[leg.foot][3].y);
  return (m_footRigs[key] = std::move(cached)).rig;
}

AnimationSystem::FootIKInfo AnimationSystem::footIKInfo(Entity entity) const {
  const auto it = m_footStates.find(entity);
  return it == m_footStates.end() ? FootIKInfo() : FootIKInfo{it->second.weight, it->second.pelvis};
}

void AnimationSystem::applyFootIK(const PoseJob &job, std::vector<NodePose> &pose, PoseScratch &scratch) const {
  const float deltaTime = job.deltaTime;
  const Entity entity = job.entity;
  const FootRig &rig = *job.footRig;
  const Transform *transform = m_componentManager.tryGet<Transform>(entity);
  const Skeleton &skeleton = job.animation->skeleton;

  // How much it applies: not in the air, nor where the state says no
  const CharacterController *character = characterOf(m_componentManager, entity);
  const bool wanted = job.footAllowed && (!character || character->onGround);
  FootState &state = *job.foot;
  constexpr float kFadeRate = 10.0f;
  if (deltaTime > 0.0f)
    state.weight += ((wanted ? 1.0f : 0.0f) - state.weight) * InverseKinematics::smoothingFactor(kFadeRate, deltaTime);
  if (state.weight < 1e-3f) {
    state.weight = 0.0f;
    state.pelvis = 0.0f;
    state.offset[0] = state.offset[1] = 0.0f;
    return;
  }

  const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
  const glm::mat4 worldInverse = glm::inverse(world);
  const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-4f);
  const glm::vec3 up = glm::normalize(glm::vec3(worldInverse * glm::vec4(0, 1, 0, 0))); // world up in the model's space
  const float maxStep = job.footMaxStep;
  const float ankle = rig.ankle * scale;
  const float baseY = world[3].y;

  std::vector<glm::mat4> &globals = scratch.globals, &animated = scratch.animated;
  computeGlobals(skeleton, pose, globals);
  animated = globals; // before anything moves

  // Where the ground is under the character and under each foot. The animation stands on the highest of them, the one
  // the capsule rests on (not above where it is itself: a capsule hovers a little over the floor); each foot's ground
  // is measured from that.
  const size_t legCount = rig.legs.size();
  float groundHeight[3] = {0.0f, 0.0f, 0.0f};
  glm::vec3 groundNormal[3] = {glm::vec3(0, 1, 0), glm::vec3(0, 1, 0), glm::vec3(0, 1, 0)};
  bool groundFound[3] = {false, false, false}; // under the character, under each foot
  glm::vec3 footWorld[2], origins[kGroundRays] = {glm::vec3(world[3])};
  for (size_t i = 0; i < legCount; ++i)
    origins[i + 1] = footWorld[i] = glm::vec3(world * animated[rig.legs[i].foot][3]);
  for (glm::vec3 &origin : origins)
    origin.y = baseY + ankle + maxStep;
  GroundHit hits[kGroundRays];
  m_groundProbe(origins, legCount + 1, 2.0f * maxStep + ankle + 0.05f, entity, hits);
  for (size_t i = 0; i < legCount + 1; ++i) {
    groundFound[i] = hits[i].found && hits[i].normal.y >= 0.5f;
    groundHeight[i] = hits[i].point.y;
    groundNormal[i] = hits[i].normal;
  }
  float reference = -1e30f;
  for (size_t i = 0; i < legCount + 1; ++i)
    if (groundFound[i])
      reference = std::max(reference, groundHeight[i]);
  reference = reference < -1e29f ? baseY : std::min(reference, baseY + 0.05f);

  float applied[2] = {0.0f, 0.0f}, planted[2] = {0.0f, 0.0f};
  const float follow = InverseKinematics::smoothingFactor(14.0f, deltaTime);
  for (size_t i = 0; i < legCount; ++i) {
    const bool found = groundFound[i + 1];
    const float raw = found ? glm::clamp(groundHeight[i + 1] - reference, -maxStep, maxStep) : 0.0f;
    const glm::vec3 normal = found ? groundNormal[i + 1] : glm::vec3(0, 1, 0);
    if (deltaTime > 0.0f) {
      state.offset[i] += (raw - state.offset[i]) * follow;
      state.normal[i] = glm::normalize(glm::mix(state.normal[i], normal, follow));
    }
    // A foot the animation has lifted off the ground is left to the animation: only planted feet follow the ground
    const float lift = footWorld[i].y - baseY;
    const float t = glm::clamp((lift - (ankle + 0.02f * scale)) / (0.16f * scale), 0.0f, 1.0f);
    planted[i] = 1.0f - t * t * (3.0f - 2.0f * t);
    applied[i] = state.offset[i] * planted[i] * state.weight;
  }

  // The pelvis goes down by what the lowest planted foot needs, so that foot can reach the ground
  float pelvisTarget = 0.0f;
  for (size_t i = 0; i < legCount; ++i)
    pelvisTarget = std::min(pelvisTarget, applied[i]);
  if (deltaTime > 0.0f)
    state.pelvis += (pelvisTarget - state.pelvis) * InverseKinematics::smoothingFactor(10.0f, deltaTime);
  const float pelvis = state.pelvis;

  bool moved = std::abs(pelvis) > 1e-4f;
  for (size_t i = 0; i < legCount; ++i)
    moved = moved || std::abs(applied[i]) > 1e-4f;
  if (!moved)
    return;

  if (std::abs(pelvis) > 1e-4f) {
    const int parent = skeleton.nodes[rig.pelvis].parent;
    const glm::mat3 parentBasis = parent >= 0 ? glm::mat3(globals[parent]) : glm::mat3(1.0f);
    pose[rig.pelvis].translation += glm::inverse(parentBasis) * (up * (pelvis / scale));
    computeGlobals(skeleton, pose, globals);
  }

  for (size_t i = 0; i < legCount; ++i) {
    const FootRig::Leg &leg = rig.legs[i];
    const glm::vec3 hip(globals[leg.hip][3]), knee(globals[leg.knee][3]), foot(globals[leg.foot][3]);
    const glm::vec3 animatedFoot(animated[leg.foot][3]);
    const glm::vec3 target = animatedFoot + up * (applied[i] / scale);
    const float tiltDegrees = 30.0f * planted[i] * state.weight;
    if (glm::length(target - foot) < 1e-4f && tiltDegrees < 0.01f)
      continue;
    // The knee keeps bending the way the animation had it (a straight leg bends forward, +Z, the way glTF faces)
    const glm::vec3 bend =
        (knee - hip) - (foot - hip) * (glm::dot(knee - hip, foot - hip) / glm::dot(foot - hip, foot - hip));
    const InverseKinematics::TwoBoneSolution solution =
        InverseKinematics::solveTwoBone(hip, knee, foot, target, glm::length(bend) > 1e-4f ? bend : glm::vec3(0, 0, 1));

    const glm::quat hipWorld = worldRotationOf(globals, leg.hip);
    const glm::quat kneeWorld = worldRotationOf(globals, leg.knee);
    const glm::quat footWorldRotation = worldRotationOf(globals, leg.foot);
    const glm::quat hipParent = worldRotationOf(globals, skeleton.nodes[leg.hip].parent);
    const glm::quat newHip = solution.root * hipWorld;
    const glm::quat newKnee = solution.mid * solution.root * kneeWorld;
    glm::quat newFoot = solution.mid * solution.root * footWorldRotation;
    // The sole leans to the slope, as far as it may
    const glm::vec3 normal = glm::normalize(glm::vec3(worldInverse * glm::vec4(state.normal[i], 0.0f)));
    newFoot = InverseKinematics::groundTilt(up, normal, tiltDegrees) * newFoot;
    setWorldRotation(pose, leg.hip, newHip, hipParent);
    setWorldRotation(pose, leg.knee, newKnee, newHip);
    setWorldRotation(pose, leg.foot, newFoot, newKnee);
    computeGlobals(skeleton, pose, globals);
  }
}

// ---- Look-at ----

void AnimationSystem::lookAtPoint(Entity entity, const glm::vec3 &point, const LookAtOptions &options) {
  LookAtState &state = m_lookAts[entity];
  if (state.chainFor && (state.options.bones != options.bones))
    state.chainFor = nullptr; // the bones changed: found again
  state.options = options;
  state.targeted = true;
  state.targetEntity = -1;
  state.point = point;
}

void AnimationSystem::lookAtEntity(Entity entity, Entity target, const LookAtOptions &options) {
  lookAtPoint(entity, glm::vec3(0.0f), options);
  m_lookAts[entity].targetEntity = target;
}

void AnimationSystem::clearLookAt(Entity entity) {
  const auto it = m_lookAts.find(entity);
  if (it != m_lookAts.end())
    it->second.targeted = false; // it eases out, then goes
}

bool AnimationSystem::isLookingAt(Entity entity) const {
  const auto it = m_lookAts.find(entity);
  return it != m_lookAts.end() && it->second.targeted;
}

void AnimationSystem::prepareLookAt(LookAtState &state, const MeshAnimation &animation) {
  const Skeleton &skeleton = animation.skeleton;
  if (state.chainFor != &animation) {
    state.chain.clear();
    state.chainFor = &animation;
    if (state.options.bones.empty()) {
      const HumanoidRig humanoid = detectHumanoid(skeleton);
      if (humanoid.chest >= 0 && humanoid.chest != humanoid.head && humanoid.head >= 0)
        state.chain.push_back(humanoid.chest);
      if (humanoid.head >= 0)
        state.chain.push_back(humanoid.head);
    } else {
      for (const std::string &name : state.options.bones) {
        const int node = findSkeletonNode(skeleton, name);
        if (node < 0)
          LOG_W("[Animation] lookAt: the skeleton has no bone \"%s\"", name.c_str());
        else
          state.chain.push_back(node);
      }
    }
    if (!state.chain.empty()) {
      // What the last bone's front is: the model's +Z (glTF) at rest, in the bone's own space
      std::vector<NodePose> rest = SkeletonPose::rest(skeleton);
      std::vector<glm::mat4> globals;
      computeGlobals(skeleton, rest, globals);
      state.tipForward = glm::inverse(rotationOf(globals[state.chain.back()])) * glm::vec3(0, 0, 1);
    }
  }
}

void AnimationSystem::applyLookAt(Entity entity, LookAtState &state, const MeshAnimation &animation, float deltaTime,
                                  std::vector<NodePose> &pose, PoseScratch &scratch) const {
  if (state.chain.empty())
    return;
  const Skeleton &skeleton = animation.skeleton;

  const Transform *transform = m_componentManager.tryGet<Transform>(entity);
  if (!transform)
    return;
  glm::vec3 point = state.point;
  if (state.targetEntity >= 0) {
    if (const Transform *target = m_componentManager.tryGet<Transform>(state.targetEntity))
      point = target->position;
    else
      state.targeted = false; // what it looked at is gone
  }
  point += state.options.offset;
  const glm::mat4 worldInverse = glm::inverse(TransformSystem::calculateModelMatrix(*transform));

  std::vector<glm::mat4> &globals = scratch.globals;
  computeGlobals(skeleton, pose, globals);
  const int tip = state.chain.back();
  glm::quat desired(1.0f, 0.0f, 0.0f, 0.0f);
  if (state.targeted) {
    const glm::vec3 toTarget = glm::vec3(worldInverse * glm::vec4(point, 1.0f)) - glm::vec3(globals[tip][3]);
    const glm::vec3 forward = worldRotationOf(globals, tip) * state.tipForward;
    desired = InverseKinematics::lookAtTurn(forward, toTarget, state.options.weight, state.options.maxAngle);
  }
  if (deltaTime > 0.0f)
    state.applied =
        glm::slerp(state.applied, desired, InverseKinematics::smoothingFactor(state.options.speed, deltaTime));
  if (InverseKinematics::angleOf(state.applied) < 1e-3f)
    return;
  // The turn is shared among the bones; each turns about itself, the ones above having carried it along already
  const float share = 1.0f / static_cast<float>(state.chain.size());
  const glm::quat part = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), state.applied, share);
  for (int node : state.chain) {
    const int parent = skeleton.nodes[node].parent;
    const glm::quat world = part * worldRotationOf(globals, node);
    setWorldRotation(pose, node, world, worldRotationOf(globals, parent));
    computeGlobals(skeleton, pose, globals);
  }
}

// ---- Poses from outside ----

void AnimationSystem::setPoseOverride(Entity entity, const std::vector<glm::mat4> &globals,
                                      const std::vector<uint8_t> &active, float weight) {
  PoseOverride &external = m_overrides[entity];
  external.globals = globals;
  external.active = active;
  external.weight = weight;
}

void AnimationSystem::clearPoseOverride(Entity entity) { m_overrides.erase(entity); }

void AnimationSystem::applyPoseOverride(const PoseOverride &external, const MeshAnimation &animation,
                                        std::vector<NodePose> &pose, PoseScratch &scratch) {
  const Skeleton &skeleton = animation.skeleton;
  const float weight = glm::clamp(external.weight, 0.0f, 1.0f);
  if (weight <= 0.0f || external.globals.size() != skeleton.nodes.size())
    return;
  std::vector<glm::mat4> &globals = scratch.globals;
  globals.resize(skeleton.nodes.size());
  // The nodes in order, so each one's parent is where it ended up: a flagged node takes the world pose it was given,
  // however its parent has turned, and the others hold their local pose and follow
  for (int node : skeleton.order) {
    const int parent = skeleton.nodes[node].parent;
    const glm::mat4 parentGlobal = parent >= 0 ? globals[parent] : glm::mat4(1.0f);
    if (external.active[node]) {
      const glm::mat4 local = glm::inverse(parentGlobal) * external.globals[node];
      NodePose &own = pose[node];
      own.translation = glm::mix(own.translation, glm::vec3(local[3]), weight);
      own.rotation = glm::normalize(glm::slerp(own.rotation, rotationOf(local), weight));
    }
    globals[node] = parentGlobal * localMatrix(pose[node]);
  }
}

const std::vector<glm::mat4> *AnimationSystem::getNodeGlobals(Entity entity) const {
  auto it = m_nodeGlobals.find(entity);
  if (it != m_nodeGlobals.end() && !it->second.empty())
    return &it->second;
  const Model *model = m_componentManager.tryGet<Model>(entity);
  const MeshAnimation *animation = model ? m_resourceSystem.getMesh(model->meshHandle).getAnimation() : nullptr;
  return animation ? &animation->restGlobals : nullptr;
}

bool AnimationSystem::currentGlobals(Entity entity, std::vector<glm::mat4> &globals) const {
  const std::vector<glm::mat4> *current = getNodeGlobals(entity);
  if (!current || current->empty())
    return false;
  globals = *current;
  return true;
}
