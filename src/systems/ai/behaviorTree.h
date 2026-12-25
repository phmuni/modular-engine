#pragma once
// Behavior trees: what a character does, decided every frame from the root of a tree of nodes (see docs/ai.md).
//
// A file (assets/ai/guard.behavior.json) holds the nodes:
//   {"format": "keep-behavior", "root": {"type": "selector", "children": [
//     {"type": "sequence", "children": [{"type": "see", "target": "player"}, {"type": "move", "target": "player"}]},
//     {"type": "patrol", "points": "$patrol"}]}}
// Each node works (Success), does not (Failure) or is still at it (Running). behaviorTypes() is the one list of the
// nodes there are, with their fields: reading, checking, the editor and the summaries all come from it.
//
// A field that reads "$name" is the entity's own value of that name (its memory), so one tree serves many characters.
// "values" in the file, beside the root ({"reach": 2}), are the ones it has until the entity has its own.

#include "foundation/ecs/entityManager.h"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <variant>
#include <vector>

enum class BehaviorStatus { Failure, Success, Running };

// An entity kept in a memory (a type of its own: Entity is a number)
struct BehaviorEntity {
  Entity id = -1;
  bool operator==(const BehaviorEntity &other) const { return id == other.id; }
};
// What a memory holds; std::monostate: nothing
using BehaviorValue = std::variant<std::monostate, bool, float, std::string, glm::vec3, BehaviorEntity>;
using BehaviorMemory = std::map<std::string, BehaviorValue>;

// A boolean, a number, a string or three numbers; anything else is nothing
BehaviorValue behaviorValue(const nlohmann::json &value);
std::string describeBehaviorValue(const BehaviorValue &value);

enum class BehaviorNodeType {
  Selector,
  Sequence,
  Parallel,
  Random,
  Invert,
  Succeed,
  Repeat,
  Cooldown,
  Limit,
  Chance,
  See,
  Near,
  Check,
  Condition,
  Action,
  Wait,
  Move,
  Patrol,
  Face,
  Trigger,
  Set,
  Tree
};
enum class BehaviorCategory { Flow, Modifier, Check, Action };

struct BehaviorField {
  enum class Kind { Number, Text, Flag, Choice, Target, File, Value };
  const char *name; // in the file
  const char *label;
  Kind kind;
  nlohmann::json initial; // what it is when the file does not say
  const char *tip;
  bool required = false; // it cannot be left empty
  std::vector<const char *> choices;
};

struct BehaviorType {
  BehaviorNodeType type;
  const char *id; // in the file
  const char *label;
  BehaviorCategory category;
  int minChildren;
  int maxChildren; // -1: any number
  const char *description;
  std::vector<BehaviorField> fields;
};

const std::vector<BehaviorType> &behaviorTypes();
const BehaviorType *findBehaviorType(const std::string &id);
// What a node of the file does, in a few words, from its fields: "player, within 12"
std::string describeBehaviorNode(const nlohmann::json &node);

struct BehaviorProblem {
  int node; // counted from the root, parents before their children, as they are written
  std::string text;
};

struct BehaviorNode {
  const BehaviorType *type = nullptr;
  std::vector<nlohmann::json> values; // one per field of its type
  std::vector<int> children;
  float weight = 1.0f;  // in a `random`
  int file = 0;         // BehaviorTree::files
  int number = 0;       // its number in that file (BehaviorProblem::node)
  bool instant = false; // only checks: it never takes time or changes anything
  bool gated = false;   // it begins with a check, so whether it could begin now can be asked without beginning it

  const nlohmann::json &value(const char *field) const;
};

struct BehaviorTree {
  static constexpr int kMaxDepth = 64;
  static constexpr int kMaxNodes = 4096;

  std::vector<BehaviorNode> nodes; // the root first; the trees that `tree` nodes run are in it too
  std::vector<std::string> files;  // the tree's own first, then the ones its `tree` nodes run
  BehaviorMemory values;           // what an entity that has no value of its own reads; its own file's come first

  // Everything wrong with the contents of one file, in the order of the nodes
  static std::vector<BehaviorProblem> check(const nlohmann::json &data);
  // The contents of another file, null (with the reason in `error`) when it cannot be read
  using Loader = std::function<const nlohmann::json *(const std::string &path, std::string &error)>;
  // False, with the reason, when it or a tree it runs has problems. `files` is filled in either way.
  static bool parse(const std::string &path, const nlohmann::json &data, const Loader &load, BehaviorTree &tree,
                    std::string &error);
  // The memories its fields read ("$reach"), each once, with what an entity without its own reads: what one can set
  std::vector<std::pair<std::string, BehaviorValue>> references() const;
  // Whether they differ in nothing but values, so one can take the other's place while it runs
  bool sameShape(const BehaviorTree &other) const;
};

// A call of a game's action
struct BehaviorCall {
  std::string name;
  std::string with;       // the node's text for it
  float time = 0.0f;      // seconds since it began: 0 in the first call
  float deltaTime = 0.0f; // of the frame
  bool stopped = false;   // the last call: something more important interrupted it (what it returns does not matter)
  int routine = 0;        // the script coroutine that runs it, for the host
};

// What a running tree asks of the game: the engine implements it on GameEntity, and tests with a table
class BehaviorHost {
public:
  virtual ~BehaviorHost() = default;
  virtual bool valid(Entity entity) const = 0;
  // Whether its tree may begin: what it asks for is there
  virtual bool ready(Entity) const { return true; }
  virtual glm::vec3 position(Entity entity) const = 0;
  // The nearest entity with that tag, or else the one of that name; -1: none
  virtual Entity find(Entity self, const std::string &name) const = 0;
  virtual bool canSee(Entity self, Entity target, float range, float angle, float eyeHeight) const = 0;
  virtual bool moveTo(Entity self, const glm::vec3 &point) = 0;
  virtual void stopMoving(Entity self) = 0;
  virtual std::string agentState(Entity self) const = 0;
  virtual float agentSpeed(Entity self) const = 0;
  virtual void setAgentSpeed(Entity self, float speed) = 0;
  // Turns it on the ground towards the point, by at most that many degrees; returns the degrees that are left
  virtual float turnTowards(Entity self, const glm::vec3 &point, float degrees) = 0;
  // The state machine of the entity or of its model; false when there is none
  virtual bool trigger(Entity self, const std::string &name) = 0;
  virtual std::string animationState(Entity self, const std::string &layer) const = 0;
  virtual BehaviorStatus action(Entity self, BehaviorCall &call) = 0;
  virtual bool condition(Entity self, const std::string &name, const std::string &with) = 0;
  virtual void warn(Entity self, const std::string &message) = 0;
};

// One entity's way through a tree
class BehaviorRun {
public:
  struct NodeState {
    BehaviorStatus status = BehaviorStatus::Failure; // of its last turn
    bool running = false;
    uint32_t turn = 0; // the last one it had (0: none)
    double ended = -1.0;
    // While it runs
    int child = 0;
    int count = 0;
    double began = 0.0;
    double next = 0.0; // when it does its next thing
    glm::vec3 point{0.0f};
    float number = 0.0f;
    std::string text;
    std::vector<uint8_t> done;
    BehaviorCall call;
    // Kept from one run to the next
    double readyAt = 0.0;
    double lastSeen = -1.0e9;
    double looked = -1.0e9;
    bool sees = false;
    int place = -1; // of a patrol
    double retryAt = 0.0;
    bool warned = false;
  };

  BehaviorRun(Entity entity, std::shared_ptr<const BehaviorTree> tree, BehaviorMemory &memory);
  // One turn, from the root. A root that ended begins again on the next.
  void tick(float deltaTime, BehaviorHost &host);
  // Ends what is running, telling the actions. Called from inside a turn (an action's own script), it takes effect as
  // that turn ends.
  void stop(BehaviorHost &host);
  // Gives it another version of the tree: what runs goes on when only values changed, else it starts over
  void setTree(std::shared_ptr<const BehaviorTree> tree, BehaviorHost &host);
  bool isTicking() const { return m_ticking; }
  double time() const { return m_time; }
  uint32_t turn() const { return m_turn; }
  const BehaviorTree &tree() const { return *m_tree; }
  const std::vector<NodeState> &states() const { return m_states; }

private:
  BehaviorStatus tickNode(int node);
  void begin(int node);
  BehaviorStatus update(int node);
  void halt(int node);
  BehaviorStatus updateSelector(int node);
  BehaviorStatus updateSequence(int node);
  BehaviorStatus updateParallel(int node);
  BehaviorStatus updateRandom(int node);
  BehaviorStatus updateMove(int node, const glm::vec3 &goal, float within, bool nearest);
  BehaviorStatus updatePatrol(int node);
  BehaviorStatus updateTrigger(int node);
  BehaviorStatus updateSee(int node);
  BehaviorStatus updateAction(int node);
  bool checkMemory(int node);
  // Whether a gated node's first checks pass now, so it would get as far as doing something
  bool couldBegin(int node);
  // Whether something under it runs that asked not to be interrupted (`finish`)
  bool isCommitted(int node) const;
  void endMove(int node);

  float number(int node, const char *field);
  std::string text(int node, const char *field) const;
  // The name of a memory, which may be written with its $ or without
  std::string memoryName(int node, const char *field) const;
  bool flag(int node, const char *field) const;
  BehaviorValue value(int node, const char *field) const;
  const BehaviorValue *recall(const std::string &name) const;
  // Where the target is, and its entity (-1 for a point); false when there is none
  bool resolveTarget(int node, const char *field, glm::vec3 &point, Entity &entity) const;
  void warnOnce(int node, const std::string &message);
  const BehaviorNode &at(int node) const { return m_tree->nodes[node]; }

  Entity m_entity;
  std::shared_ptr<const BehaviorTree> m_tree;
  BehaviorMemory &m_memory;
  std::vector<NodeState> m_states;
  BehaviorHost *m_host = nullptr; // during a turn
  double m_time = 0.0;
  float m_deltaTime = 0.0f;
  uint32_t m_turn = 0;
  bool m_ticking = false;
  bool m_stopRequested = false;
  int m_speedsSet = 0; // the nodes that run and gave the agent a speed
  float m_ownSpeed = 0.0f;
};
