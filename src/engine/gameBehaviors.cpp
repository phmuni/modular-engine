#include "engine/gameBehaviors.h"
#include "components/animationStateMachine.h"
#include "components/behavior.h"
#include "components/script.h"
#include "engine/engine.h"
#include "foundation/logger.h"
#include "scripting/scriptSystem.h"
#include "systems/ai/behaviorSystem.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kLookAgain = 0.25f; // seconds before a name that nothing had is looked for again
}

bool GameBehaviors::valid(Entity entity) const { return m_engine.entity(entity).valid(); }

// Its script comes first: a tree may ask what onStart prepares
bool GameBehaviors::ready(Entity entity) const {
  const Script *script = m_engine.tryGet<Script>(entity);
  return !script || script->path.empty() || m_engine.scripts().hasStarted(entity);
}

glm::vec3 GameBehaviors::position(Entity entity) const { return m_engine.entity(entity).position(); }

Entity GameBehaviors::find(Entity self, const std::string &name) const {
  if (name.empty())
    return -1;
  const glm::vec3 from = position(self);
  Entity nearest = -1;
  float distance = 0.0f;
  for (const GameEntity &entity : m_engine.findTagged(name)) {
    if (entity.id() == self)
      continue;
    const float away = glm::distance(entity.position(), from);
    if (nearest == -1 || away < distance) {
      nearest = entity.id();
      distance = away;
    }
  }
  if (nearest != -1)
    return nearest;
  const auto known = m_named.find(name);
  if (known != m_named.end()) {
    const GameEntity entity = m_engine.entity(known->second);
    if (entity.valid() && entity.name() == name)
      return known->second;
    m_named.erase(known);
  }
  const float now = m_engine.time().elapsed();
  const auto missing = m_missing.find(name);
  if (missing != m_missing.end() && now >= missing->second && now - missing->second < kLookAgain)
    return -1;
  const GameEntity entity = m_engine.find(name);
  if (!entity.valid()) {
    m_missing[name] = now;
    return -1;
  }
  m_named[name] = entity.id();
  return entity.id();
}

bool GameBehaviors::canSee(Entity self, Entity target, float range, float angle, float eyeHeight) const {
  SightOptions options;
  options.range = range;
  options.angle = angle;
  options.eyeHeight = eyeHeight;
  return m_engine.entity(self).canSee(m_engine.entity(target), options);
}

bool GameBehaviors::moveTo(Entity self, const glm::vec3 &point) {
  return m_engine.has<NavAgent>(self) && m_engine.entity(self).moveTo(point);
}

void GameBehaviors::stopMoving(Entity self) { m_engine.entity(self).stopMoving(); }

std::string GameBehaviors::agentState(Entity self) const { return m_engine.entity(self).agentState(); }

float GameBehaviors::agentSpeed(Entity self) const {
  const NavAgent *agent = m_engine.tryGet<NavAgent>(self);
  return agent ? agent->maxSpeed : -1.0f;
}

void GameBehaviors::setAgentSpeed(Entity self, float speed) {
  if (m_engine.has<NavAgent>(self))
    m_engine.entity(self).setAgentSpeed(speed);
}

float GameBehaviors::turnTowards(Entity self, const glm::vec3 &point, float degrees) {
  GameEntity entity = m_engine.entity(self);
  const glm::vec3 way = point - entity.position();
  if (glm::length(glm::vec2(way.x, way.z)) < 1e-4f)
    return 0.0f;
  glm::vec3 rotation = entity.rotation();
  const float yaw = glm::degrees(std::atan2(-way.x, -way.z));
  const float left = std::remainder(yaw - rotation.y, 360.0f);
  const float step = std::clamp(left, -degrees, degrees);
  rotation.y += step;
  entity.setRotation(rotation);
  return std::abs(left - step);
}

GameEntity GameBehaviors::animated(Entity self) const {
  std::vector<GameEntity> waiting = {m_engine.entity(self)};
  for (size_t i = 0; i < waiting.size(); ++i) {
    if (m_engine.has<AnimationStateMachine>(waiting[i].id()))
      return waiting[i];
    const std::vector<GameEntity> children = waiting[i].children();
    waiting.insert(waiting.end(), children.begin(), children.end());
  }
  return {};
}

bool GameBehaviors::trigger(Entity self, const std::string &name) {
  GameEntity entity = animated(self);
  if (!entity.valid())
    return false;
  entity.trigger(name);
  return true;
}

std::string GameBehaviors::animationState(Entity self, const std::string &layer) const {
  const GameEntity entity = animated(self);
  return entity.valid() ? entity.animationLayerState(layer) : std::string();
}

BehaviorStatus GameBehaviors::action(Entity self, BehaviorCall &call) {
  if (const std::optional<BehaviorStatus> answer = m_engine.scripts().runAction(self, call))
    return *answer;
  if (!valid(self)) // the script's action destroyed it
    return BehaviorStatus::Failure;
  const auto found = m_actions.find(call.name);
  if (found == m_actions.end()) {
    warnMissing(self, "action", call.name);
    return BehaviorStatus::Failure;
  }
  const Action action = found->second; // it may register others
  GameEntity entity = m_engine.entity(self);
  return action(entity, call);
}

bool GameBehaviors::condition(Entity self, const std::string &name, const std::string &with) {
  if (const std::optional<bool> answer = m_engine.scripts().checkCondition(self, name, with))
    return *answer;
  const auto found = m_conditions.find(name);
  if (found == m_conditions.end()) {
    warnMissing(self, "condition", name);
    return false;
  }
  const Condition condition = found->second;
  GameEntity entity = m_engine.entity(self);
  return condition(entity, with);
}

void GameBehaviors::warnMissing(Entity self, const char *kind, const std::string &name) {
  const Script *script = m_engine.tryGet<Script>(self);
  const std::string where = script && !script->path.empty() ? script->path : std::string("its script (it has none)");
  if (m_warned.insert(where + ":" + name).second)
    LOG_W("[Behavior] %s: there is no %s \"%s\": write function behavior.%s(self, with) in %s, or register it in C++",
          m_engine.entity(self).describe().c_str(), kind, name.c_str(), name.c_str(), where.c_str());
}

void GameBehaviors::warn(Entity self, const std::string &message) {
  LOG_W("[Behavior] %s: %s", m_engine.entity(self).describe().c_str(), message.c_str());
}

// --- The entity's own calls ------------------------------------------------------------------------------------------

void GameEntity::setBehavior(const std::string &path) {
  if (!valid())
    return;
  auto &behaviors = m_engine->behaviorSystem();
  if (Behavior *behavior = m_engine->tryGet<Behavior>(m_id)) {
    if (behavior->path == path)
      return;
    behaviors.stop(m_id); // now, so what the caller does next is not undone by it
    if (!path.empty()) {
      if (Behavior *still = m_engine->tryGet<Behavior>(m_id))
        still->path = path;
      return;
    }
    m_engine->removeComponent<Behavior>(m_id);
    return;
  }
  if (!path.empty())
    m_engine->getComponentManager().addInPlace<Behavior>(m_id).path = path;
}

std::string GameEntity::behavior() const {
  const Behavior *behavior = m_engine ? m_engine->tryGet<Behavior>(m_id) : nullptr;
  return behavior ? behavior->path : std::string();
}

void GameEntity::enableBehavior(bool enabled) {
  Behavior *behavior = m_engine ? m_engine->tryGet<Behavior>(m_id) : nullptr;
  if (!behavior || behavior->enabled == enabled)
    return;
  behavior->enabled = enabled;
  if (!enabled)
    m_engine->behaviorSystem().stop(m_id);
}

bool GameEntity::behaviorEnabled() const {
  const Behavior *behavior = m_engine ? m_engine->tryGet<Behavior>(m_id) : nullptr;
  return behavior && behavior->enabled;
}

BehaviorValue GameEntity::memory(const std::string &name) const {
  const BehaviorValue *found = m_engine ? m_engine->behaviorSystem().memory(m_id, name) : nullptr;
  return found ? *found : BehaviorValue();
}

bool GameEntity::setMemory(const std::string &name, const BehaviorValue &value) {
  if (!valid())
    return false;
  if (m_engine->behaviorSystem().setMemory(m_id, name, value))
    return true;
  LOG_W("[Entity] %s cannot remember \"%s\": %s", describe().c_str(), name.c_str(),
        m_engine->has<Behavior>(m_id) ? "the number is not finite" : "it has no Behavior");
  return false;
}
