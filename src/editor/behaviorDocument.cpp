#include "editor/behaviorDocument.h"
#include "foundation/config.h"
#include "foundation/jsonFile.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <utility>

namespace {
long long writtenAt(const std::string &asset) {
  std::error_code error;
  const auto time = std::filesystem::last_write_time(std::filesystem::u8path(EngineConfig::resolveAsset(asset)), error);
  return error ? 0 : static_cast<long long>(time.time_since_epoch().count());
}

// Whether every node is an object and the tree is no deeper than one may be, so it can be shown and edited
bool canEdit(const BehaviorDocument::Json &node, int depth, int &count) {
  if (!node.is_object() || depth > BehaviorTree::kMaxDepth || ++count > BehaviorTree::kMaxNodes)
    return false;
  const auto children = node.find("children");
  if (children == node.end())
    return true;
  return children->is_array() && std::all_of(children->begin(), children->end(),
                                             [&](const auto &child) { return canEdit(child, depth + 1, count); });
}

constexpr const char *kMoved = "\n"; // marks the node a move takes along: no field is named like it

// Takes out the null that a moved node left, and a list of children that is then empty
bool dropEmptied(BehaviorDocument::Json &node) {
  if (!node.contains("children"))
    return false;
  auto &children = *node["children"].get_ptr<BehaviorDocument::Json::array_t *>();
  for (auto child = children.begin(); child != children.end(); ++child) {
    if (child->is_null()) {
      children.erase(child);
      if (children.empty())
        node.erase("children");
      return true;
    }
    if (dropEmptied(*child))
      return true;
  }
  return false;
}

BehaviorDocument::Json *findMoved(BehaviorDocument::Json &node) {
  if (node.contains(kMoved))
    return &node;
  if (node.contains("children"))
    for (BehaviorDocument::Json &child : node["children"])
      if (BehaviorDocument::Json *found = findMoved(child))
        return found;
  return nullptr;
}

const BehaviorField *findField(const BehaviorType *type, const std::string &name) {
  if (type)
    for (const BehaviorField &field : type->fields)
      if (name == field.name)
        return &field;
  return nullptr;
}
} // namespace

bool BehaviorDocument::open(const std::string &asset, std::string &error) {
  std::ifstream in(std::filesystem::u8path(EngineConfig::resolveAsset(asset)), std::ios::binary);
  if (!in) {
    error = "Cannot open " + asset;
    return false;
  }
  const long long time = writtenAt(asset);
  Json data = Json::parse(in, nullptr, false);
  int count = 0;
  if (data.is_discarded() || !data.is_object() || !data.contains("format") || data["format"] != "keep-behavior" ||
      !data.contains("root") || (data.contains("values") && !data["values"].is_object()) ||
      !canEdit(data["root"], 0, count)) {
    error = asset + " is not a behavior tree";
    return false;
  }
  m_asset = asset;
  m_time = time;
  m_saved = data;
  m_state = {std::move(data), -1};
  changed(nullptr);
  return true;
}

bool BehaviorDocument::save(std::string &error) {
  if (!isOpen())
    return false;
  const std::string text = m_state.data.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
  if (!JsonFile::writeText(EngineConfig::resolveAsset(m_asset), text)) {
    error = "Could not save " + m_asset;
    return false;
  }
  m_saved = m_state.data;
  m_time = writtenAt(m_asset);
  return true;
}

bool BehaviorDocument::changedOnDisk() const { return isOpen() && writtenAt(m_asset) != m_time; }

void BehaviorDocument::restore(const State &state) {
  m_state = state;
  changed(nullptr);
  select(state.selected);
}

// --- Nodes -----------------------------------------------------------------------------------------------------------

void BehaviorDocument::number(const Json &node, int parent, int index, const Json *selected) {
  const int own = static_cast<int>(m_nodes.size());
  const auto type = node.find("type");
  m_nodes.push_back({parent,
                     index,
                     {},
                     type != node.end() && type->is_string() ? findBehaviorType(type->get<std::string>()) : nullptr});
  if (parent >= 0)
    m_nodes[static_cast<size_t>(parent)].children.push_back(own);
  if (&node == selected)
    m_state.selected = own;
  const auto children = node.find("children");
  if (children != node.end())
    for (size_t i = 0; i < children->size(); ++i)
      number((*children)[i], own, static_cast<int>(i), selected);
}

void BehaviorDocument::changed(const Json *selected) {
  m_nodes.clear();
  m_state.selected = -1;
  number(m_state.data["root"], -1, 0, selected);
  m_problems = BehaviorTree::check(m_state.data);
  ++m_revision;
}

BehaviorDocument::Json &BehaviorDocument::at(int node) {
  std::vector<int> way;
  for (int each = node; m_nodes[static_cast<size_t>(each)].parent >= 0;
       each = m_nodes[static_cast<size_t>(each)].parent)
    way.push_back(m_nodes[static_cast<size_t>(each)].index);
  Json *found = &m_state.data["root"];
  for (auto step = way.rbegin(); step != way.rend(); ++step)
    found = &(*found)["children"][static_cast<size_t>(*step)];
  return *found;
}

const BehaviorDocument::Json &BehaviorDocument::json(int node) const {
  return const_cast<BehaviorDocument *>(this)->at(node);
}

BehaviorDocument::Json::array_t *BehaviorDocument::childrenOf(int node, bool create) {
  Json &own = at(node);
  if (!own.contains("children")) {
    if (!create)
      return nullptr;
    own["children"] = Json::array();
  }
  return own["children"].get_ptr<Json::array_t *>();
}

nlohmann::json BehaviorDocument::field(int node, const std::string &name) const {
  if (!has(node))
    return nullptr;
  const Json &own = json(node);
  if (own.contains(name))
    return own[name];
  const BehaviorField *field = findField(m_nodes[static_cast<size_t>(node)].type, name);
  return field ? field->initial : nlohmann::json();
}

bool BehaviorDocument::setField(int node, const std::string &name, const nlohmann::json &value) {
  if (!has(node) || name == "children" || name == "type")
    return false;
  const BehaviorField *field = findField(m_nodes[static_cast<size_t>(node)].type, name);
  const bool leaveOut = field              ? value == field->initial && !field->required
                        : name == "note"   ? value == nlohmann::json("")
                        : name == "weight" ? value == nlohmann::json(1)
                                           : value.is_null();
  Json &own = at(node);
  const Json before = own;
  if (leaveOut) {
    own.erase(name);
  } else if (own.contains(name)) {
    own[name] = value;
  } else {
    // Before the children, which may be long
    Json written = Json::object();
    for (const auto &[key, old] : own.items())
      if (key != "children")
        written[key] = old;
    written[name] = value;
    if (own.contains("children"))
      written["children"] = own["children"];
    own = std::move(written);
  }
  if (own == before)
    return false;
  const int selected = m_state.selected; // the numbers stay as they are
  changed(nullptr);
  select(selected);
  return true;
}

bool BehaviorDocument::setValue(const std::string &name, const nlohmann::json &value) {
  Json own = values();
  if (value.is_null())
    own.erase(name);
  else
    own[name] = value;
  if (name.empty() || own == values())
    return false;
  // Before the root, which is long
  Json written = Json::object();
  for (const auto &[key, old] : m_state.data.items())
    if (key != "values" && key != "root")
      written[key] = old;
  if (!own.empty())
    written["values"] = own;
  written["root"] = m_state.data["root"];
  m_state.data = std::move(written);
  const int selected = m_state.selected;
  changed(nullptr);
  select(selected);
  return true;
}

bool BehaviorDocument::canHold(int node, int more) const {
  if (!has(node))
    return false;
  const Node &own = m_nodes[static_cast<size_t>(node)];
  return own.type &&
         (own.type->maxChildren < 0 || static_cast<int>(own.children.size()) + more <= own.type->maxChildren);
}

bool BehaviorDocument::isUnder(int node, int ancestor) const {
  for (int each = node; has(each); each = m_nodes[static_cast<size_t>(each)].parent)
    if (each == ancestor)
      return true;
  return false;
}

bool BehaviorDocument::insert(int parent, int index, const Json &node) {
  int count = static_cast<int>(m_nodes.size());
  int depth = 1;
  for (int each = parent; has(each); each = m_nodes[static_cast<size_t>(each)].parent)
    ++depth;
  if (!canHold(parent) || !canEdit(node, depth, count) || !node.contains("type"))
    return false;
  auto &children = *childrenOf(parent, true);
  const auto place =
      std::clamp<int>(index < 0 ? static_cast<int>(children.size()) : index, 0, static_cast<int>(children.size()));
  const auto added = children.insert(children.begin() + place, node);
  changed(&*added);
  return true;
}

bool BehaviorDocument::remove(int node) {
  if (!has(node) || m_nodes[static_cast<size_t>(node)].parent < 0)
    return false;
  const Node own = m_nodes[static_cast<size_t>(node)];
  auto &children = *childrenOf(own.parent, false);
  children.erase(children.begin() + own.index);
  // What is selected is then its neighbour, or else the parent
  const Json *next =
      children.empty() ? &at(own.parent) : &children[std::min(static_cast<size_t>(own.index), children.size() - 1)];
  if (children.empty()) {
    at(own.parent).erase("children");
    next = &at(own.parent);
  }
  changed(next);
  return true;
}

bool BehaviorDocument::canUnwrap(int node) const {
  if (!has(node) || m_nodes[static_cast<size_t>(node)].children.empty())
    return false;
  const Node &own = m_nodes[static_cast<size_t>(node)];
  const int count = static_cast<int>(own.children.size());
  return own.parent < 0 ? count == 1 : canHold(own.parent, count - 1);
}

bool BehaviorDocument::unwrap(int node) {
  if (!canUnwrap(node))
    return false;
  const Node own = m_nodes[static_cast<size_t>(node)];
  Json::array_t kept = *childrenOf(node, false);
  if (own.parent < 0) {
    m_state.data["root"] = Json(kept.front());
    changed(&m_state.data["root"]);
    return true;
  }
  auto &children = *childrenOf(own.parent, false);
  children.erase(children.begin() + own.index);
  children.insert(children.begin() + own.index, kept.begin(), kept.end());
  changed(&children[static_cast<size_t>(own.index)]);
  return true;
}

bool BehaviorDocument::duplicate(int node) {
  return has(node) && insert(m_nodes[static_cast<size_t>(node)].parent, m_nodes[static_cast<size_t>(node)].index + 1,
                             Json(json(node)));
}

bool BehaviorDocument::move(int node, int parent, int index) {
  if (!has(node) || !has(parent) || m_nodes[static_cast<size_t>(node)].parent < 0 || isUnder(parent, node))
    return false;
  const Node own = m_nodes[static_cast<size_t>(node)];
  const int last = static_cast<int>(m_nodes[static_cast<size_t>(parent)].children.size());
  int place = index < 0 ? last : std::min(index, last);
  if (own.parent == parent) {
    place -= place > own.index;
    if (place == own.index)
      return false;
  } else if (!canHold(parent)) {
    return false;
  }
  // Null holds its old place while it goes into the new one: taking it out first could shift the way there
  Json moved = std::exchange(at(node), Json());
  moved[kMoved] = true;
  auto &children = *childrenOf(parent, true);
  children.insert(children.begin() + (own.parent == parent && place > own.index ? place + 1 : place), std::move(moved));
  dropEmptied(m_state.data["root"]);
  Json *found = findMoved(m_state.data["root"]);
  found->erase(kMoved);
  changed(found);
  return true;
}

bool BehaviorDocument::wrap(int node, const std::string &type) {
  const BehaviorType *around = findBehaviorType(type);
  if (!has(node) || !around || around->maxChildren == 0)
    return false;
  Json &own = at(node);
  Json wrapped = {{"type", type}, {"children", Json::array({own})}};
  // The chance it had among its siblings is the whole's
  if (own.contains("weight")) {
    wrapped = {{"type", type}, {"weight", own["weight"]}, {"children", Json::array({own})}};
    wrapped["children"][0].erase("weight");
  }
  own = std::move(wrapped);
  changed(&own);
  return true;
}

bool BehaviorDocument::canChangeType(int node, const BehaviorType &type) const {
  if (!has(node) || m_nodes[static_cast<size_t>(node)].type == &type)
    return false;
  const int count = static_cast<int>(m_nodes[static_cast<size_t>(node)].children.size());
  return type.maxChildren < 0 || count <= type.maxChildren;
}

bool BehaviorDocument::changeType(int node, const std::string &type) {
  const BehaviorType *next = findBehaviorType(type);
  if (!next || !canChangeType(node, *next))
    return false;
  Json &own = at(node);
  Json written = {{"type", type}};
  for (const auto &[key, value] : own.items())
    if (key != "type" && (key == "note" || key == "weight" || key == "children" || findField(next, key)))
      written[key] = value;
  own = std::move(written);
  changed(&own);
  return true;
}
