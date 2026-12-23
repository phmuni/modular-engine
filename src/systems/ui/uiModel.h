#pragma once
// A data model a game builds from values: the RmlUi data binding (`{{ score }}`, data-if, data-class-*, data-for,
// data-event-click) over a tree of numbers, booleans, strings, arrays and records, written from code. Lua's ui.model is
// this class (see scripting/lua/bindUi.cpp); C++ games make one with engine.ui().model(...).
//
// Writing a value marks the variable it sits in as changed, and the documents that show it update at the next UI
// update. The names a document uses must be declared when the model is made: the top level of the initial record is
// the set of variables, and its events (the handlers the document calls: data-event-click="buy(item.id)") are bound at
// the same time. Below the top level the shape is free: fields and array elements come and go.
//
// RmlUi reads `data-model` when a document loads, so the model has to exist before the documents that use it are
// loaded (GameUI::load warns when a document names a model that is not there).

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Rml {
class Context;
}

// A value in a data model: nothing, a boolean, a number, a string, an array of values or a record of named ones
struct ModelValue {
  enum class Kind { Nil, Bool, Number, String, Array, Record };
  Kind kind = Kind::Nil;
  bool boolean = false;
  double number = 0.0;
  std::string text;
  std::vector<ModelValue> items; // an array's elements, or a record's values
  std::vector<std::string> keys; // a record's names, one per item (empty for an array)

  static ModelValue ofBool(bool value);
  static ModelValue ofNumber(double value);
  static ModelValue ofString(std::string value);
  static ModelValue array();
  static ModelValue record();

  // A record's value by name, null if there is none (or this is not a record)
  const ModelValue *field(const std::string &name) const;
  ModelValue *field(const std::string &name);
  bool isContainer() const { return kind == Kind::Array || kind == Kind::Record; }
};

// A step of a path into the tree: a record's field by name, or an array's element by position (from 1, as in Lua)
struct ModelKey {
  std::string name;
  int index = 0; // > 0: an array position; 0: use `name`
  static ModelKey field(std::string name) { return {std::move(name), 0}; }
  static ModelKey at(int index) { return {{}, index}; }
};
using ModelPath = std::vector<ModelKey>;

class UiModel {
public:
  // What a document's event calls, with the arguments written in the document
  using EventHandler = std::function<void(const std::vector<ModelValue> &)>;
  using Events = std::map<std::string, EventHandler>;

  ~UiModel();
  UiModel(const UiModel &) = delete;
  UiModel &operator=(const UiModel &) = delete;

  const std::string &name() const;
  // The value at the path (null when there is none); good until the next write
  const ModelValue *find(const ModelPath &path) const;
  // Writes the value at the path and marks its variable as changed. A record field is made if it is not there (nil
  // removes it), an array element is replaced, appended at size + 1, or removed by writing nil to the last one. A new
  // top-level name is added as a variable, but a document that loaded before it cannot use it. False, with a warning,
  // when the path leads nowhere (a missing parent, a position past the end).
  bool set(const ModelPath &path, ModelValue value);
  // The array's length, 0 for anything else
  size_t length(const ModelPath &path) const;
  // Marks the top-level variable of the path as changed, for edits made through find()
  void markChanged(const ModelPath &path);

private:
  friend class GameUI;
  UiModel(Rml::Context &context, std::string name);
  // Fills the model: the record's fields become variables (replacing the values of those that are there) and `events`
  // the handlers of the events; false if RmlUi would not make the model
  bool build(const ModelValue &initial, Events events);
  // RmlUi's model is gone: writes still change the values, and nothing reaches the documents
  void retire();
  // Whether an event handler of some model is running: RmlUi must not lose a model inside its own event
  static bool dispatching();
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
