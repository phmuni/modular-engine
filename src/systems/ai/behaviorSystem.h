#pragma once
// Runs the behavior trees of the entities with a Behavior (see behaviorTree.h): one turn a frame each, after the
// scripts. It keeps the files read, each entity's place in its tree and its memory; what a tree does to the game goes
// through the BehaviorHost it is given.

#include "components/behavior.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "systems/ai/behaviorTree.h"
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class BehaviorSystem : public BaseSystem {
public:
  BehaviorSystem(ComponentManager &components, std::unique_ptr<BehaviorHost> host);

  void update(float deltaTime);
  // Reads the files that changed on the disk again, a couple of times a second; also while the editor holds the game
  void reloadChanged(float deltaTime);
  // The tree of a file, read if it was not; null when it never loaded (the log says why)
  std::shared_ptr<const BehaviorTree> tree(const std::string &path);
  // Forgets every entity's place and memory, telling no one: the entities were replaced wholesale
  void reset() { m_minds.clear(); }
  // Ends what the entity's tree is doing (its actions are told); it begins again from the root on its next turn
  void stop(Entity entity);

  // What the entity remembers; null for nothing, or an entity that has no Behavior
  const BehaviorValue *memory(Entity entity, const std::string &name);
  // False for an entity without a Behavior, and for a number that is not finite
  bool setMemory(Entity entity, const std::string &name, BehaviorValue value);
  // Everything it remembers, for the editor
  const BehaviorMemory *memories(Entity entity) const;

  // The contents of a file that is open in the editor, from then on in place of what is on the disk. False (and the
  // trees that run keep the version they have) when it has problems.
  bool setSource(const std::string &path, const nlohmann::json &data);
  // Back to what is on the disk, whatever setSource gave. When that has problems, no version of before goes on.
  void reload(const std::string &path);

  // Where an entity is in one file, by the numbers of its nodes (BehaviorProblem::node), for the editor
  struct NodeView {
    bool running = false;
    BehaviorStatus status = BehaviorStatus::Failure;
    double ago = -1.0; // seconds since its last turn; -1: it had none
  };
  // Empty when its tree does not run that file
  std::vector<NodeView> view(Entity entity, const std::string &path) const;
  // The entities whose tree runs that file, itself or as a part of theirs
  std::vector<Entity> running(const std::string &path) const;

private:
  struct Source {
    nlohmann::json data;
    std::string error; // why it could not be read
    bool exists = false;
    std::filesystem::file_time_type modified{};
  };
  struct Cached {
    std::shared_ptr<const BehaviorTree> tree; // the last version without problems
    std::vector<std::string> files;           // what it is made of
  };
  // An entity's place and memory. Shared: an action may destroy the entity whose turn it is.
  struct Mind {
    BehaviorMemory memory;
    std::map<std::string, ScriptValue> given; // the component's values, as last put in the memory
    std::string path;
    std::unique_ptr<BehaviorRun> run;
  };

  Source &source(const std::string &path);
  void readSource(const std::string &path, Source &source);
  void build(const std::string &path, Cached &cached);
  // Builds again the trees made of any of those files
  void rebuild(const std::vector<std::string> &changed);
  Mind *mind(Entity entity);
  static void applyValues(const Behavior &behavior, Mind &mind);

  ComponentManager &m_components;
  std::unique_ptr<BehaviorHost> m_host;
  std::unordered_map<std::string, Source> m_sources;
  std::unordered_map<std::string, Cached> m_trees;
  std::unordered_map<Entity, std::shared_ptr<Mind>> m_minds;
  float m_nextCheck = 0.0f;
};
