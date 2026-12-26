#include "systems/animation/pairSystem.h"

#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/characterController.h"
#include "components/transform.h"
#include "systems/animation/animationSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <utility>

namespace {
constexpr float kSettle = 0.1f; // seconds after the blend for physics to get it there, which steps at its own pace
constexpr float kNear = 0.01f;
constexpr float kApart = 1.5f; // farther than this from its place (a wall, a teleport) they are no longer together

glm::vec3 turned(const glm::vec3 &v, float yaw) {
  return glm::angleAxis(glm::radians(yaw), glm::vec3(0.0f, 1.0f, 0.0f)) * v;
}

// The turn from one yaw to another, the short way
float turnBetween(float from, float to) { return std::remainder(to - from, 360.0f); }
} // namespace

Entity PairSystem::modelOf(Entity entity) const { return m_ragdolls.animatedModelOf(entity); }

bool PairSystem::makeSide(Entity entity, const std::string &state, const std::string &clip, Side &side,
                          std::string &mistake) const {
  side = {entity, modelOf(entity), entity, state, state.empty() ? clip : std::string(), 0.0f};
  // The character it is part of: a script may be on the model
  for (Entity up = entity; up != -1;) {
    if (m_components.has<CharacterController>(up)) {
      side.body = up;
      break;
    }
    const Parent *parent = m_components.tryGet<Parent>(up);
    up = parent ? parent->entity : -1;
  }
  if (const Parent *parent = m_components.tryGet<Parent>(side.body); parent && parent->entity != -1) {
    mistake = "it is the child of another entity, which is what would have to move";
    return false;
  }
  if (!side.state.empty() && !m_animation.hasState(side.model, side.state)) {
    mistake = "its animation state machine has no state \"" + side.state + "\"";
    return false;
  }
  if (!side.clip.empty() && m_animation.clipDuration(side.model, side.clip) <= 0.0f) {
    mistake = "its model has no clip \"" + side.clip + "\"";
    return false;
  }
  return true;
}

bool PairSystem::start(Entity self, Entity target, const PairOptions &options, std::string &mistake) {
  if (!m_components.has<Transform>(self) || !m_components.has<Transform>(target))
    return false;
  const bool byBone = !options.bone.empty();
  const glm::vec3 offset = options.offset.value_or(glm::vec3(0.0f, 0.0f, byBone ? 0.0f : -1.0f));
  if (!std::isfinite(offset.x + offset.y + offset.z + options.turn + options.blend)) {
    mistake = "the offset, the turn and the blend must be finite numbers";
    return false;
  }
  Side own, other;
  if (!makeSide(self, options.state, options.clip, own, mistake) ||
      !makeSide(target, options.targetState, options.targetClip, other, mistake))
    return false;
  if (own.body == other.body) {
    mistake = "it is the same character";
    return false;
  }
  if (!isThere(own) || !isThere(other) || partner(own.body) != -1 || partner(other.body) != -1)
    return false;

  own.yaw = m_components.get<Transform>(own.body).rotation.y;
  other.yaw = m_components.get<Transform>(other.body).rotation.y;
  Pair pair;
  pair.targetFollows = options.bringTarget;
  pair.leader = options.bringTarget ? own : other;
  pair.follower = options.bringTarget ? other : own;
  if (byBone && !m_transforms.hasBone(m_components, pair.leader.model, options.bone)) {
    mistake = "the one who stays has no bone \"" + options.bone + "\"";
    return false;
  }
  pair.bone.entity = pair.leader.model;
  pair.bone.bone = options.bone;
  pair.offset = offset;
  pair.raised = byBone || offset.y != 0.0f;
  pair.turn = options.turn;
  pair.hold = options.hold;
  pair.blendLeft = std::max(options.blend, 0.0f);
  pair.leaderAt = m_components.get<Transform>(pair.leader.body).position;
  m_physics.setCompanions(own.body, other.body, true);
  m_pairs.push_back(std::move(pair));
  return true;
}

void PairSystem::stop(Entity entity) {
  for (size_t i = 0; i < m_pairs.size(); ++i)
    for (const Side *side : {&m_pairs[i].leader, &m_pairs[i].follower})
      if (side->entity == entity || side->body == entity || side->model == entity) {
        end(i, true);
        return;
      }
}

Entity PairSystem::partner(Entity entity) const {
  if (entity == -1)
    return -1;
  const auto is = [entity](const Side &side) {
    return side.entity == entity || side.body == entity || side.model == entity;
  };
  for (const Pair &pair : m_pairs) {
    if (is(pair.leader))
      return pair.follower.entity;
    if (is(pair.follower))
      return pair.leader.entity;
  }
  return -1;
}

bool PairSystem::isThere(const Side &side) const {
  return m_components.has<Transform>(side.entity) && m_components.has<Transform>(side.body) &&
         !m_ragdolls.isRagdoll(side.body);
}

bool PairSystem::isOver(const Side &side) const {
  if (side.state.empty() && side.clip.empty())
    return false;
  const Animator *animator = m_components.tryGet<Animator>(side.model);
  const AnimationStateMachine *machine = m_components.tryGet<AnimationStateMachine>(side.model);
  if (!animator || !animator->playing)
    return true;
  if (!side.state.empty())
    return !machine || machine->state != side.state || machine->manual;
  return animator->clip != side.clip || (machine && !machine->manual);
}

glm::vec3 PairSystem::aboveFeet(Entity body) const {
  const CharacterController *character = m_components.tryGet<CharacterController>(body);
  const glm::vec3 scale = m_components.get<Transform>(body).scale;
  return {0.0f, character ? characterCapsule(*character, scale).height * 0.5f : 0.0f, 0.0f};
}

void PairSystem::place(Pair &pair, float &yaw, glm::vec3 &away) const {
  yaw = pair.targetFollows ? pair.leader.yaw + pair.turn : pair.leader.yaw - pair.turn;
  if (!pair.bone.bone.empty()) {
    const glm::vec3 held = m_transforms.anchorMatrix(m_components, pair.bone) * glm::vec4(pair.offset, 1.0f);
    away = held - m_components.get<Transform>(pair.leader.body).position;
    return;
  }
  away = pair.targetFollows ? turned(pair.offset, pair.leader.yaw) : -turned(pair.offset, yaw);
  if (pair.raised) // the offset is between their feet
    away += aboveFeet(pair.follower.body) - aboveFeet(pair.leader.body);
}

void PairSystem::restore(float deltaTime) {
  if (deltaTime <= 0.0f)
    return;
  for (const Pair &pair : m_pairs)
    for (const Side *side : {&pair.leader, &pair.follower})
      if (Transform *transform = m_components.tryGet<Transform>(side->body))
        transform->rotation.y = side->yaw;
}

void PairSystem::update(float deltaTime) {
  if (deltaTime <= 0.0f)
    return;
  for (size_t i = 0; i < m_pairs.size();) {
    Pair &pair = m_pairs[i];
    if (!isThere(pair.leader) || !isThere(pair.follower) ||
        (!pair.bone.bone.empty() && !m_transforms.hasBone(m_components, pair.leader.model, pair.bone.bone))) {
      end(i, true);
      continue;
    }
    Transform &leader = m_components.get<Transform>(pair.leader.body);
    Transform &follower = m_components.get<Transform>(pair.follower.body);
    pair.leader.yaw = leader.rotation.y; // with what its root motion turned it by
    float yaw = 0.0f;
    glm::vec3 away(0.0f);
    place(pair, yaw, away);
    glm::vec3 left = leader.position + away - follower.position;
    if (!pair.raised)
      left.y = 0.0f;
    const bool arrived =
        pair.begun && (pair.blendLeft <= -kSettle || (pair.blendLeft <= 0.0f && glm::length(left) < kNear));
    if (glm::distance(leader.position, pair.leaderAt) > kApart ||
        (arrived && pair.hold && glm::length(left) > kApart)) {
      end(i, true);
      continue;
    }
    pair.leaderAt = leader.position;
    const float height = leader.position.y + away.y;
    const float rise = pair.lastDelta > 0.0f ? (height - pair.height) / pair.lastDelta : 0.0f;
    pair.height = height;
    pair.lastDelta = deltaTime;

    // Only root motion moves them, and of who is held in its place not even that
    const bool held = pair.hold || !arrived;
    for (const Side *side : {&pair.leader, &pair.follower})
      if (CharacterController *character = m_components.tryGet<CharacterController>(side->body)) {
        if (!m_animation.rootMotionActive(side->body) || (held && side == &pair.follower))
          character->move = glm::vec3(0.0f);
        character->jump = 0.0f;
      }
    if (held) {
      pair.begun = true;
      const float share = std::min(deltaTime / std::max(pair.blendLeft, deltaTime), 1.0f);
      follower.rotation.y = pair.follower.yaw + turnBetween(pair.follower.yaw, yaw) * share;
      if (m_components.has<CharacterController>(pair.follower.body))
        m_physics.setCharacterFollow(
            pair.follower.body,
            PhysicsSystem::CharacterFollow{pair.leader.body, away, std::max(pair.blendLeft, 0.0f), pair.raised, rise});
      else
        follower.position += left * share;
    } else {
      m_physics.setCharacterFollow(pair.follower.body, std::nullopt);
    }
    pair.follower.yaw = follower.rotation.y;
    pair.blendLeft = std::max(pair.blendLeft - deltaTime, -kSettle);
    ++i;
  }
}

void PairSystem::endFinished() {
  for (size_t i = 0; i < m_pairs.size();) {
    const Pair &pair = m_pairs[i];
    const bool there = isThere(pair.leader) && isThere(pair.follower);
    if (there && !isOver(pair.leader) && !isOver(pair.follower))
      ++i;
    else
      end(i, !there);
  }
}

void PairSystem::letGo(const Pair &pair) {
  m_physics.setCharacterFollow(pair.follower.body, std::nullopt);
  m_physics.setCompanions(pair.leader.body, pair.follower.body, false);
}

void PairSystem::end(size_t index, bool broken) {
  const Pair pair = std::move(m_pairs[index]);
  m_pairs.erase(m_pairs.begin() + static_cast<std::ptrdiff_t>(index));
  letGo(pair);
  m_ended.push_back({pair.leader.entity, pair.follower.entity, broken});
  m_ended.push_back({pair.follower.entity, pair.leader.entity, broken});
}

void PairSystem::reset() {
  for (const Pair &pair : m_pairs)
    letGo(pair);
  m_pairs.clear();
  m_ended.clear();
}

std::vector<PairSystem::Ended> PairSystem::takeEnded() { return std::exchange(m_ended, {}); }
