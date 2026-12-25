#pragma once
// What behavior trees do to the game (the BehaviorHost of the BehaviorSystem): GameEntity's own methods, and the
// actions and conditions of the entities' scripts and of C++ (Engine::registerAction, registerCondition).

#include "engine/gameEntity.h"
#include "systems/ai/behaviorTree.h"
#include <functional>
#include <set>
#include <string>
#include <unordered_map>

class GameBehaviors : public BehaviorHost {
public:
  using Action = std::function<BehaviorStatus(GameEntity &, const BehaviorCall &)>;
  using Condition = std::function<bool(GameEntity &, const std::string &with)>;

  explicit GameBehaviors(Engine &engine) : m_engine(engine) {}
  void addAction(const std::string &name, Action action) { m_actions[name] = std::move(action); }
  void addCondition(const std::string &name, Condition condition) { m_conditions[name] = std::move(condition); }

  bool valid(Entity entity) const override;
  bool ready(Entity entity) const override;
  glm::vec3 position(Entity entity) const override;
  Entity find(Entity self, const std::string &name) const override;
  bool canSee(Entity self, Entity target, float range, float angle, float eyeHeight) const override;
  bool moveTo(Entity self, const glm::vec3 &point) override;
  void stopMoving(Entity self) override;
  std::string agentState(Entity self) const override;
  float agentSpeed(Entity self) const override;
  void setAgentSpeed(Entity self, float speed) override;
  float turnTowards(Entity self, const glm::vec3 &point, float degrees) override;
  bool trigger(Entity self, const std::string &name) override;
  std::string animationState(Entity self, const std::string &layer) const override;
  BehaviorStatus action(Entity self, BehaviorCall &call) override;
  bool condition(Entity self, const std::string &name, const std::string &with) override;
  void warn(Entity self, const std::string &message) override;

private:
  // The entity, or the first one below it, with a state machine: a character's model is often a child of it
  GameEntity animated(Entity self) const;
  void warnMissing(Entity self, const char *kind, const std::string &name);

  Engine &m_engine;
  std::unordered_map<std::string, Action> m_actions;
  std::unordered_map<std::string, Condition> m_conditions;
  // The entities found by name: a name is looked for in the whole scene, and a tree asks every frame
  mutable std::unordered_map<std::string, Entity> m_named;
  mutable std::unordered_map<std::string, float> m_missing; // the names that nothing had, and when
  std::set<std::string> m_warned;
};
