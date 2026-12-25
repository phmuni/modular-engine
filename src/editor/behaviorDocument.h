#pragma once
// The document the editor's Behavior Tree window works on: a .behavior.json (systems/ai/behaviorTree.h) as JSON, with
// its nodes numbered from the root, parents before their children, as BehaviorProblem and BehaviorSystem number them.
// Every edit goes through here, in memory until save(). A tree on its way to being right (a sequence with no children
// yet) is allowed: problems() says what is missing. No ImGui, so tests can reach it.

#include "systems/ai/behaviorTree.h"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class BehaviorDocument {
public:
  using Json = nlohmann::ordered_json; // the fields stay in the order the file has them
  struct State {
    Json data;
    int selected = -1;
    bool operator==(const State &other) const { return data == other.data; } // what an undo step is about
  };
  struct Node {
    int parent = -1;
    int index = 0; // among the parent's children
    std::vector<int> children;
    const BehaviorType *type = nullptr; // null for one the engine does not know
  };

  // False, with the document open before left as it is, if the file is not a behavior tree; `error` says why
  bool open(const std::string &asset, std::string &error);
  void close() { *this = BehaviorDocument(); }
  bool isOpen() const { return !m_asset.empty(); }
  const std::string &asset() const { return m_asset; }
  bool save(std::string &error);
  bool dirty() const { return isOpen() && m_state.data != m_saved; }
  // Whether another program wrote the file since it was read or saved here
  bool changedOnDisk() const;

  nlohmann::json data() const { return m_state.data; }
  const State &state() const { return m_state; }
  void restore(const State &state);
  unsigned revision() const { return m_revision; } // changes with every edit

  const std::vector<Node> &nodes() const { return m_nodes; }
  bool has(int node) const { return node >= 0 && node < static_cast<int>(m_nodes.size()); }
  const Json &json(int node) const;
  const std::vector<BehaviorProblem> &problems() const { return m_problems; }
  int selected() const { return m_state.selected; }
  void select(int node) { m_state.selected = has(node) ? node : -1; }

  // A field, as the file says it or else as its type begins
  nlohmann::json field(int node, const std::string &name) const;
  // One that is what the type begins with is left out of the file; so is an empty note
  bool setField(int node, const std::string &name, const nlohmann::json &value);

  // What the characters without a value of their own read as "$name"; null takes one out
  Json values() const { return m_state.data.value("values", Json::object()); }
  bool setValue(const std::string &name, const nlohmann::json &value);

  bool canHold(int node, int more = 1) const; // more children
  bool isUnder(int node, int ancestor) const; // or the same
  // Before the parent's child `index` (past the last: at the end); the new node is then the one selected
  bool insert(int parent, int index, const Json &node);
  bool add(int parent, int index, const std::string &type) { return insert(parent, index, {{"type", type}}); }
  // With what is under it. The root cannot go: change its type, or remove what is under it.
  bool remove(int node);
  // Its children take its place
  bool unwrap(int node);
  bool canUnwrap(int node) const;
  bool duplicate(int node);
  bool move(int node, int parent, int index);
  // Puts it under a new node of that type, in its place
  bool wrap(int node, const std::string &type);
  // Keeps its children, and the fields that both types have
  bool changeType(int node, const std::string &type);
  bool canChangeType(int node, const BehaviorType &type) const;

private:
  std::string m_asset;
  State m_state;
  Json m_saved;
  long long m_time = 0; // when the file was written, as last seen here
  std::vector<Node> m_nodes;
  std::vector<BehaviorProblem> m_problems;
  unsigned m_revision = 0;

  Json &at(int node);
  Json::array_t *childrenOf(int node, bool create);
  void changed(const Json *selected); // numbers the nodes again; `selected`: the one selected from now on
  void number(const Json &node, int parent, int index, const Json *selected);
};
