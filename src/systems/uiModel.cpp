// The data model a game builds from values: see uiModel.h.

#include "systems/uiModel.h"

#include "foundation/core/logger.h"
#include <RmlUi/Core.h>
#include <cmath>
#include <set>

ModelValue ModelValue::ofBool(bool value) {
  ModelValue result;
  result.kind = Kind::Bool;
  result.boolean = value;
  return result;
}

ModelValue ModelValue::ofNumber(double value) {
  ModelValue result;
  result.kind = Kind::Number;
  result.number = value;
  return result;
}

ModelValue ModelValue::ofString(std::string value) {
  ModelValue result;
  result.kind = Kind::String;
  result.text = std::move(value);
  return result;
}

ModelValue ModelValue::array() {
  ModelValue result;
  result.kind = Kind::Array;
  return result;
}

ModelValue ModelValue::record() {
  ModelValue result;
  result.kind = Kind::Record;
  return result;
}

const ModelValue *ModelValue::field(const std::string &name) const {
  if (kind != Kind::Record)
    return nullptr;
  for (size_t i = 0; i < keys.size(); ++i)
    if (keys[i] == name)
      return &items[i];
  return nullptr;
}

ModelValue *ModelValue::field(const std::string &name) {
  return const_cast<ModelValue *>(static_cast<const ModelValue *>(this)->field(name));
}

namespace {
// A value as the document sees it. Whole numbers are ints, so `{{ score }}` shows 5 and not 5.0.
Rml::Variant toVariant(const ModelValue &value) {
  switch (value.kind) {
  case ModelValue::Kind::Bool:
    return Rml::Variant(value.boolean);
  case ModelValue::Kind::Number:
    if (std::floor(value.number) == value.number && std::abs(value.number) < 1e9)
      return Rml::Variant(static_cast<int>(value.number));
    return Rml::Variant(value.number);
  case ModelValue::Kind::String:
    return Rml::Variant(value.text);
  case ModelValue::Kind::Array:
    return Rml::Variant(static_cast<int>(value.items.size()));
  case ModelValue::Kind::Record:
    return Rml::Variant(true);
  case ModelValue::Kind::Nil:
    break;
  }
  return Rml::Variant(false);
}

ModelValue fromVariant(const Rml::Variant &variant) {
  switch (variant.GetType()) {
  case Rml::Variant::BOOL:
    return ModelValue::ofBool(variant.Get<bool>());
  case Rml::Variant::STRING:
    return ModelValue::ofString(variant.Get<Rml::String>());
  case Rml::Variant::NONE:
    return {};
  default:
    return ModelValue::ofNumber(variant.Get<double>());
  }
}

// How RmlUi reads a node of the tree, whatever it holds now: a scalar gives its value, an array its elements, a record
// its fields. One definition serves every node, so a field that turns from a number into a list needs no new binding.
class NodeDefinition final : public Rml::VariableDefinition {
public:
  NodeDefinition() : Rml::VariableDefinition(Rml::DataVariableType::Scalar) {} // RmlUi does not consult the type

  bool Get(void *ptr, Rml::Variant &variant) override {
    variant = toVariant(*static_cast<ModelValue *>(ptr));
    return true;
  }

  // A document's own write (an input's data-value) keeps the type the node has
  bool Set(void *ptr, const Rml::Variant &variant) override {
    ModelValue &node = *static_cast<ModelValue *>(ptr);
    switch (node.kind) {
    case ModelValue::Kind::Bool:
      return variant.GetInto(node.boolean);
    case ModelValue::Kind::String:
      return variant.GetInto(node.text);
    case ModelValue::Kind::Number:
      return variant.GetInto(node.number);
    default:
      node = fromVariant(variant);
      return true;
    }
  }

  int Size(void *ptr) override {
    const ModelValue &node = *static_cast<ModelValue *>(ptr);
    return node.kind == ModelValue::Kind::Array ? static_cast<int>(node.items.size()) : 0;
  }

  Rml::DataVariable Child(void *ptr, const Rml::DataAddressEntry &address) override {
    ModelValue &node = *static_cast<ModelValue *>(ptr);
    if (node.kind == ModelValue::Kind::Array) {
      if (address.index >= 0)
        return address.index < static_cast<int>(node.items.size()) ? Rml::DataVariable(this, &node.items[address.index])
                                                                   : Rml::DataVariable();
      if (address.name == "size")
        return Rml::MakeLiteralIntVariable(static_cast<int>(node.items.size()));
    } else if (node.kind == ModelValue::Kind::Record && address.index < 0) {
      if (ModelValue *child = node.field(address.name))
        return Rml::DataVariable(this, child);
    }
    return Rml::DataVariable();
  }
};

NodeDefinition &definition() {
  static NodeDefinition instance;
  return instance;
}

std::vector<ModelValue> argumentsOf(const Rml::VariantList &arguments) {
  std::vector<ModelValue> values;
  values.reserve(arguments.size());
  for (const Rml::Variant &argument : arguments)
    values.push_back(fromVariant(argument));
  return values;
}

std::string describe(const ModelPath &path) {
  std::string text;
  for (const ModelKey &key : path)
    text += (text.empty() ? "" : ".") + (key.index > 0 ? "[" + std::to_string(key.index) + "]" : key.name);
  return text;
}
} // namespace

namespace {
int s_dispatching = 0; // event handlers of models running (the main thread's)
} // namespace

struct UiModel::Impl {
  Rml::Context &context;
  std::string name;
  Rml::DataModelHandle handle;
  std::map<std::string, ModelValue> variables; // the top level; nodes of a map do not move, RmlUi points at them
  std::map<std::string, EventHandler> handlers;
  std::set<std::string> boundEvents;
  bool alive = true; // false once RmlUi's model is gone

  void dirty(const std::string &key) {
    if (alive && handle)
      handle.DirtyVariable(key);
  }

  Impl(Rml::Context &c, std::string n) : context(c), name(std::move(n)) {}

  ModelValue &variable(const std::string &key) {
    auto found = variables.find(key);
    if (found != variables.end())
      return found->second;
    ModelValue &created = variables[key];
    Rml::DataModelConstructor constructor = alive ? context.GetDataModel(name) : Rml::DataModelConstructor();
    if (constructor)
      constructor.BindCustomDataVariable(key, Rml::DataVariable(&definition(), &created));
    return created;
  }

  void bindEvent(const std::string &event) {
    if (!boundEvents.insert(event).second)
      return;
    Rml::DataModelConstructor constructor = context.GetDataModel(name);
    constructor.BindEventCallback(event,
                                  [this, event](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &arguments) {
                                    auto found = handlers.find(event);
                                    if (found == handlers.end() || !found->second)
                                      return;
                                    // A copy: the handler may build the model again (its handlers replaced) while it
                                    // runs
                                    const EventHandler handler = found->second;
                                    struct Depth {
                                      Depth() { ++s_dispatching; }
                                      ~Depth() { --s_dispatching; }
                                    } depth;
                                    handler(argumentsOf(arguments));
                                  });
  }
};

UiModel::UiModel(Rml::Context &context, std::string name) : m_impl(std::make_unique<Impl>(context, std::move(name))) {}
UiModel::~UiModel() = default;

void UiModel::retire() { m_impl->alive = false; }

bool UiModel::dispatching() { return s_dispatching > 0; }

const std::string &UiModel::name() const { return m_impl->name; }

bool UiModel::build(const ModelValue &initial, Events events) {
  Impl &impl = *m_impl;
  if (!impl.handle) {
    Rml::DataModelConstructor constructor = impl.context.CreateDataModel(impl.name);
    if (!constructor)
      return false;
    impl.handle = constructor.GetModelHandle();
  }
  for (size_t i = 0; i < initial.keys.size(); ++i) {
    impl.variable(initial.keys[i]) = initial.items[i];
    impl.dirty(initial.keys[i]);
  }
  impl.handlers.clear();
  for (auto &[event, handler] : events) {
    impl.handlers[event] = std::move(handler);
    impl.bindEvent(event);
  }
  return true;
}

const ModelValue *UiModel::find(const ModelPath &path) const {
  const Impl &impl = *m_impl;
  if (path.empty() || path[0].index != 0)
    return nullptr;
  const auto top = impl.variables.find(path[0].name);
  if (top == impl.variables.end())
    return nullptr;
  const ModelValue *node = &top->second;
  for (size_t i = 1; i < path.size() && node; ++i) {
    const ModelKey &key = path[i];
    if (key.index > 0)
      node = node->kind == ModelValue::Kind::Array && key.index <= static_cast<int>(node->items.size())
                 ? &node->items[key.index - 1]
                 : nullptr;
    else
      node = node->field(key.name);
  }
  return node;
}

size_t UiModel::length(const ModelPath &path) const {
  const ModelValue *node = find(path);
  return node && node->kind == ModelValue::Kind::Array ? node->items.size() : 0;
}

void UiModel::markChanged(const ModelPath &path) {
  if (!path.empty() && path[0].index == 0)
    m_impl->dirty(path[0].name);
}

bool UiModel::set(const ModelPath &path, ModelValue value) {
  Impl &impl = *m_impl;
  if (path.empty() || path[0].index != 0 || path[0].name.empty()) {
    LOG_W("[UiModel] %s: a value is written at a name of the model", impl.name.c_str());
    return false;
  }
  if (path.size() == 1) {
    impl.variable(path[0].name) = std::move(value); // nil keeps the variable, empty
    impl.dirty(path[0].name);
    return true;
  }
  const ModelPath parentPath(path.begin(), path.end() - 1);
  ModelValue *parent = const_cast<ModelValue *>(find(parentPath));
  const ModelKey &key = path.back();
  if (!parent || !parent->isContainer()) {
    LOG_W("[UiModel] %s: there is nothing to write %s into", impl.name.c_str(), describe(path).c_str());
    return false;
  }
  if (parent->kind == ModelValue::Kind::Array) {
    const int size = static_cast<int>(parent->items.size());
    if (key.index < 1 || key.index > size + 1) {
      LOG_W("[UiModel] %s: the position of %s is outside the array (1 to %d, or %d to add)", impl.name.c_str(),
            describe(path).c_str(), size, size + 1);
      return false;
    }
    if (value.kind == ModelValue::Kind::Nil) {
      if (key.index != size) {
        LOG_W("[UiModel] %s: nil removes only the last element of an array (%s)", impl.name.c_str(),
              describe(path).c_str());
        return false;
      }
      parent->items.pop_back();
    } else if (key.index == size + 1) {
      parent->items.push_back(std::move(value));
    } else {
      parent->items[key.index - 1] = std::move(value);
    }
  } else {
    if (key.index > 0) {
      LOG_W("[UiModel] %s: %s is a record, which has fields by name", impl.name.c_str(), describe(parentPath).c_str());
      return false;
    }
    for (size_t i = 0; i < parent->keys.size(); ++i) {
      if (parent->keys[i] != key.name)
        continue;
      if (value.kind == ModelValue::Kind::Nil) {
        parent->keys.erase(parent->keys.begin() + static_cast<long>(i));
        parent->items.erase(parent->items.begin() + static_cast<long>(i));
      } else {
        parent->items[i] = std::move(value);
      }
      impl.dirty(path[0].name);
      return true;
    }
    if (value.kind != ModelValue::Kind::Nil) {
      parent->keys.push_back(key.name);
      parent->items.push_back(std::move(value));
    }
  }
  impl.dirty(path[0].name);
  return true;
}
