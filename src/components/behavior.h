#pragma once
// A behavior tree that decides what the entity does (see systems/ai/behaviorTree.h and docs/ai.md): the file, and this
// entity's own values for the ones the tree reads by name ("$speed"). Where the tree is, and what it remembers, live in
// the BehaviorSystem and are not saved.

#include "components/script.h"
#include <map>
#include <string>

struct Behavior {
  std::string path; // relative to the assets folder: "ai/guard.behavior.json"
  bool enabled = true;
  // What its memory starts with
  std::map<std::string, ScriptValue> values;

  Behavior() = default;
  explicit Behavior(std::string file) : path(std::move(file)) {}
};
