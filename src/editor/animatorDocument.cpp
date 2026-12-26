#include "editor/animatorDocument.h"

#include "systems/animation/animationGraph.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>
#include <vector>

using json = nlohmann::ordered_json;

namespace {
constexpr size_t kLineWidth = 110; // what fits on one line (the save layout)
constexpr float kColumnWidth = 240.0f, kRowHeight = 110.0f, kOrigin = 40.0f;

// The one-line form of an object or array: `{ "clip": "Idle", "at": 0 }`, `[1, 2]`. Numbers are written as the
// shortest text that reads back as the same value (nlohmann's dump), so nothing is rounded.
std::string flatText(const json &value) {
  if (value.is_object()) {
    if (value.empty())
      return "{}";
    std::string text = "{ ";
    bool first = true;
    for (auto it = value.begin(); it != value.end(); ++it) {
      text += (first ? "" : ", ") + nlohmann::json(it.key()).dump() + ": " + flatText(it.value());
      first = false;
    }
    return text + " }";
  }
  if (value.is_array()) {
    if (value.empty())
      return "[]";
    std::string text = "[";
    bool first = true;
    for (const json &item : value) {
      text += (first ? "" : ", ") + flatText(item);
      first = false;
    }
    return text + "]";
  }
  return value.dump();
}

// Writes `value`, which starts at `column` of its line: on one line when that fits, otherwise one member or item a
// line, indented two spaces per `depth`
void writeValue(std::string &out, const json &value, size_t column, size_t depth) {
  if ((value.is_object() || value.is_array()) && !value.empty()) {
    const std::string line = flatText(value);
    if (column + line.size() <= kLineWidth) {
      out += line;
      return;
    }
    const std::string pad((depth + 1) * 2, ' ');
    const bool object = value.is_object();
    out += object ? "{\n" : "[\n";
    bool first = true;
    if (object) {
      for (auto it = value.begin(); it != value.end(); ++it) {
        out += (first ? "" : ",\n") + pad;
        const std::string key = nlohmann::json(it.key()).dump() + ": ";
        out += key;
        writeValue(out, it.value(), pad.size() + key.size(), depth + 1);
        first = false;
      }
    } else {
      for (const json &item : value) {
        out += (first ? "" : ",\n") + pad;
        writeValue(out, item, pad.size(), depth + 1);
        first = false;
      }
    }
    out += "\n" + std::string(depth * 2, ' ') + (object ? "}" : "]");
    return;
  }
  out += value.dump();
}

bool hasState(const json &states, const std::string &name) {
  for (const json &state : states)
    if (state.is_object() && state.value("name", std::string()) == name)
      return true;
  return false;
}

// The index of a state by name in a state list, -1 for none
int indexOf(const json &states, const std::string &name) {
  for (size_t i = 0; i < states.size(); ++i)
    if (states[i].is_object() && states[i].value("name", std::string()) == name)
      return static_cast<int>(i);
  return -1;
}

bool validName(const std::string &name) { return !name.empty() && name.find('\n') == std::string::npos; }

// "any" is the transition source that means every state, so no state can take the name
bool validStateName(const std::string &name) { return validName(name) && name != "any"; }

// An event's start on its clip: the moment of a point, the from of a window
float startOf(const json &event) {
  return event.contains("from") ? event.value("from", 0.0f) : event.value("at", 0.0f);
}

float clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }

// Times are stored to a ten-thousandth: a drag writes one per frame, the file keeps them short
double roundTime(double value) { return std::round(std::clamp(value, 0.0, 1.0) * 10000.0) / 10000.0; }

// The event at `index` of a state's list; null, with the reason in `error`, when there is none
json *eventAt(json *state, int index, const std::string &stateName, std::string &error) {
  if (!state) {
    error = "there is no state \"" + stateName + "\"";
    return nullptr;
  }
  if (!state->contains("events") || !(*state)["events"].is_array() || index < 0 ||
      index >= static_cast<int>((*state)["events"].size())) {
    error = "there is no such event in \"" + stateName + "\"";
    return nullptr;
  }
  return &(*state)["events"][static_cast<size_t>(index)];
}

// Orders an events list by start, stably (the events keep their keys); `index` follows the event it points at. False
// when the list was in order already.
bool sortByStart(json &events, int *index) {
  std::vector<size_t> order(events.size());
  for (size_t i = 0; i < order.size(); ++i)
    order[i] = i;
  std::stable_sort(order.begin(), order.end(),
                   [&events](size_t a, size_t b) { return startOf(events[a]) < startOf(events[b]); });
  bool changed = false;
  for (size_t i = 0; i < order.size(); ++i)
    changed = changed || order[i] != i;
  if (!changed)
    return false;
  const int old = index ? *index : -1;
  json sorted = json::array();
  for (size_t i = 0; i < order.size(); ++i) {
    sorted.push_back(events[order[i]]);
    if (index && old == static_cast<int>(order[i]))
      *index = static_cast<int>(i);
  }
  events = sorted;
  return true;
}
} // namespace

namespace animatorTimeline {
float snapStep(float duration) { return duration > 0.0f ? std::min(1.0f, 1.0f / (duration * kFrameRate)) : 0.01f; }

float snapTime(float time, float duration, bool free) {
  if (free)
    return clamp01(time);
  const float step = snapStep(duration);
  return clamp01(std::round(time / step) * step);
}

float timeAt(float x, float left, float width) { return width <= 0.0f ? 0.0f : clamp01((x - left) / width); }

float xAt(float time, float left, float width) { return left + clamp01(time) * width; }
} // namespace animatorTimeline

std::string AnimatorDocument::format(const json &value) {
  std::string out;
  writeValue(out, value, 0, 0);
  return out + "\n";
}

// A change to the document: the revisions move on (a graph change also for the running machines), and the dirty flag
// is the document against the file as it was last opened or saved
void AnimatorDocument::edited(bool graph) {
  ++m_revision;
  if (graph)
    ++m_graphRevision;
  m_dirty = m_doc != m_saved;
}

void AnimatorDocument::touch() { edited(true); }

bool AnimatorDocument::open(const std::string &file, const std::string &asset, std::string &error) {
  std::ifstream in(file);
  if (!in) {
    error = "cannot read " + file;
    return false;
  }
  json data = json::parse(in, nullptr, false);
  if (data.is_discarded() || !data.is_object()) {
    error = file + " is not a JSON object";
    return false;
  }
  m_doc = std::move(data);
  m_file = file;
  m_asset = asset;
  try {
    for (const std::string &name : layerNames())
      layoutMissing(name);
  } catch (const std::exception &failure) { // edited by hand: a value of another type, such as a name that is a list
    close();
    error = file + " is not an animator: " + failure.what();
    return false;
  }
  // The laid-out positions are not an edit: the file as read is the saved state
  m_saved = m_doc;
  m_dirty = false;
  ++m_revision;
  ++m_graphRevision;
  return true;
}

bool AnimatorDocument::save(std::string &error) {
  const std::string temp = m_file + ".tmp";
  {
    std::ofstream out(temp, std::ios::trunc);
    out << format(m_doc);
    out.close();
    if (out.fail()) {
      std::error_code code;
      std::filesystem::remove(temp, code);
      error = "cannot write " + temp;
      return false;
    }
  }
  std::error_code code;
  std::filesystem::rename(temp, m_file, code);
  if (code) {
    std::filesystem::remove(temp, code);
    error = "cannot replace " + m_file;
    return false;
  }
  m_saved = m_doc;
  m_dirty = false;
  return true;
}

bool AnimatorDocument::revert(std::string &error) { return open(m_file, m_asset, error); }

void AnimatorDocument::close() {
  m_file.clear();
  m_asset.clear();
  m_doc = json::object();
  m_saved = json::object();
  m_dirty = false;
  ++m_revision;
  ++m_graphRevision;
}

void AnimatorDocument::restore(const json &data) {
  m_doc = data;
  edited(true);
}

std::string AnimatorDocument::validate() const {
  const nlohmann::json plain = nlohmann::json::parse(m_doc.dump(), nullptr, false);
  if (plain.is_discarded())
    return "not valid JSON";
  AnimationGraph graph;
  std::string reason;
  if (!AnimationGraph::parse(plain, graph, reason))
    return reason;
  return std::string();
}

std::vector<std::string> AnimatorDocument::layerNames() const {
  std::vector<std::string> names = {AnimationGraph::kBaseLayer};
  auto it = m_doc.find("layers");
  if (it != m_doc.end() && it->is_array())
    for (const json &item : *it)
      if (item.is_object())
        names.push_back(item.value("name", std::string()));
  return names;
}

json *AnimatorDocument::layer(const std::string &name) {
  if (name == AnimationGraph::kBaseLayer)
    return &m_doc;
  auto it = m_doc.find("layers");
  if (it == m_doc.end() || !it->is_array())
    return nullptr;
  for (json &item : *it)
    if (item.is_object() && item.value("name", std::string()) == name)
      return &item;
  return nullptr;
}

const json *AnimatorDocument::layer(const std::string &name) const {
  return const_cast<AnimatorDocument *>(this)->layer(name);
}

// A layer that does not exist has no states or transitions: the callers check the layer first, so this stays a
// reference to a scratch array that nothing reads
static json &scratchArray() {
  static json scratch = json::array();
  scratch.clear();
  return scratch;
}

json &AnimatorDocument::statesOf(const std::string &name) {
  json *set = layer(name);
  if (!set)
    return scratchArray();
  if (!set->contains("states") || !(*set)["states"].is_array())
    (*set)["states"] = json::array();
  return (*set)["states"];
}

json &AnimatorDocument::transitionsOf(const std::string &name) {
  json *set = layer(name);
  if (!set)
    return scratchArray();
  if (!set->contains("transitions") || !(*set)["transitions"].is_array())
    (*set)["transitions"] = json::array();
  return (*set)["transitions"];
}

json *AnimatorDocument::state(const std::string &layerName, const std::string &name) {
  json &states = statesOf(layerName);
  const int index = indexOf(states, name);
  return index < 0 ? nullptr : &states[index];
}

std::string AnimatorDocument::defaultOf(const std::string &layerName) const {
  const json *set = layer(layerName);
  return set ? set->value("default", std::string()) : std::string();
}

json *AnimatorDocument::positionsOf(const std::string &layerName, bool create) {
  if (!m_doc.contains("editor") || !m_doc["editor"].is_object()) {
    if (!create)
      return nullptr;
    m_doc["editor"] = json::object();
  }
  json &editor = m_doc["editor"];
  if (!editor.contains("positions") || !editor["positions"].is_object()) {
    if (!create)
      return nullptr;
    editor["positions"] = json::object();
  }
  json &all = editor["positions"];
  if (!all.contains(layerName) || !all[layerName].is_object()) {
    if (!create)
      return nullptr;
    all[layerName] = json::object();
  }
  return &all[layerName];
}

void AnimatorDocument::renameKey(json &object, const std::string &from, const std::string &to) {
  if (!object.contains(from))
    return;
  const json value = object[from];
  object.erase(from);
  object[to] = value;
}

bool AnimatorDocument::position(const std::string &layerName, const std::string &state, float &x, float &y) const {
  auto editor = m_doc.find("editor");
  if (editor == m_doc.end() || !editor->is_object())
    return false;
  auto all = editor->find("positions");
  if (all == editor->end() || !all->is_object())
    return false;
  auto set = all->find(layerName);
  if (set == all->end() || !set->is_object())
    return false;
  auto at = set->find(state);
  if (at == set->end() || !at->is_array() || at->size() < 2 || !(*at)[0].is_number() || !(*at)[1].is_number())
    return false;
  x = (*at)[0].get<float>();
  y = (*at)[1].get<float>();
  return true;
}

void AnimatorDocument::setPosition(const std::string &layerName, const std::string &state, float x, float y) {
  const float rx = std::round(x * 10.0f) / 10.0f, ry = std::round(y * 10.0f) / 10.0f;
  (*positionsOf(layerName, true))[state] = json::array({rx, ry});
  edited(false);
}

// Where a state with no position goes: a column per step from the default state along the transitions (the states
// nothing reaches go last), a row per state in its column
void AnimatorDocument::layoutMissing(const std::string &layerName) {
  const json *set = layer(layerName);
  if (!set || !set->contains("states") || !(*set)["states"].is_array())
    return;
  std::vector<std::string> names, missing;
  for (const json &state : (*set)["states"]) {
    if (!state.is_object())
      continue;
    const std::string name = state.value("name", std::string());
    names.push_back(name);
    float x = 0.0f, y = 0.0f;
    if (!position(layerName, name, x, y))
      missing.push_back(name);
  }
  if (missing.empty())
    return;

  std::string start = defaultOf(layerName);
  if (start.empty() && !names.empty())
    start = names.front();
  std::map<std::string, int> depth;
  std::vector<std::string> order;
  if (!start.empty()) {
    depth[start] = 0;
    order.push_back(start);
  }
  auto transitions = set->find("transitions");
  for (size_t i = 0; i < order.size() && transitions != set->end() && transitions->is_array(); ++i) {
    for (const json &transition : *transitions) {
      if (!transition.is_object() || transition.value("from", std::string("any")) != order[i])
        continue;
      const std::string to = transition.value("to", std::string());
      if (!depth.count(to)) {
        depth[to] = depth[order[i]] + 1;
        order.push_back(to);
      }
    }
  }
  int last = 0;
  for (const auto &[name, column] : depth)
    last = std::max(last, column);
  for (const std::string &name : names)
    if (!depth.count(name)) {
      depth[name] = last + 1;
      order.push_back(name);
    }

  std::map<int, int> rows;
  for (const std::string &name : order) {
    if (std::find(missing.begin(), missing.end(), name) == missing.end())
      continue;
    const int column = depth[name];
    const int row = rows[column]++;
    (*positionsOf(layerName, true))[name] = json::array(
        {kOrigin + kColumnWidth * static_cast<float>(column), kOrigin + kRowHeight * static_cast<float>(row)});
  }
}

static bool readsParam(const json &blend, const std::string &param) {
  const std::vector<std::string> names = AnimatorDocument::blendParams(blend);
  return std::find(names.begin(), names.end(), param) != names.end();
}

static bool isTimeOf(const json &state, const std::string &param) {
  return state.contains("time") && state["time"].is_string() && state["time"].get<std::string>() == param;
}

std::vector<AnimatorDocument::ParamUse> AnimatorDocument::usesOf(const std::string &param) const {
  std::vector<ParamUse> uses;
  for (const std::string &layerName : layerNames()) {
    const json *set = layer(layerName);
    if (!set)
      continue;
    const std::string where =
        layerName == AnimationGraph::kBaseLayer ? std::string() : " of layer \"" + layerName + "\"";
    if (set->contains("transitions") && (*set)["transitions"].is_array())
      for (const json &transition : (*set)["transitions"])
        if (transition.contains("when") && transition["when"].is_array())
          for (const json &condition : transition["when"])
            if (condition.value("param", std::string()) == param)
              uses.push_back({"a condition" + where, false});
    if (set->contains("states") && (*set)["states"].is_array())
      for (const json &state : (*set)["states"]) {
        if (state.contains("blend") && readsParam(state["blend"], param))
          uses.push_back({"the blend of state \"" + state.value("name", std::string()) + "\"" + where, true});
        if (isTimeOf(state, param))
          uses.push_back({"the time of state \"" + state.value("name", std::string()) + "\"" + where, true});
      }
    if (layerName != AnimationGraph::kBaseLayer && set->contains("weight") && (*set)["weight"].is_string() &&
        (*set)["weight"].get<std::string>() == param)
      uses.push_back({"the weight of layer \"" + layerName + "\"", true});
  }
  return uses;
}

bool AnimatorDocument::addState(const std::string &layerName, const std::string &name, const std::string &clip, float x,
                                float y, std::string &error) {
  if (!layer(layerName)) {
    error = "there is no layer \"" + layerName + "\"";
    return false;
  }
  if (!validStateName(name) || hasState(statesOf(layerName), name)) {
    error = "a state is called \"" + name + "\" already, or the name is empty or \"any\"";
    return false;
  }
  if (clip.empty() && layerName == AnimationGraph::kBaseLayer) {
    error = "a state of the base needs a clip (or a blend)";
    return false;
  }
  json state = json::object();
  state["name"] = name;
  if (!clip.empty())
    state["clip"] = clip;
  statesOf(layerName).push_back(state);
  setPosition(layerName, name, x, y);
  return true;
}

bool AnimatorDocument::addBlendState(const std::string &layerName, const std::string &name, const std::string &param,
                                     float x, float y, std::string &error) {
  if (!layer(layerName)) {
    error = "there is no layer \"" + layerName + "\"";
    return false;
  }
  if (!validStateName(name) || hasState(statesOf(layerName), name)) {
    error = "a state is called \"" + name + "\" already, or the name is empty or \"any\"";
    return false;
  }
  // Read without the short-form rewrite of param(): a refused edit must change nothing
  std::string type;
  if (m_doc.contains("params") && m_doc["params"].contains(param)) {
    const json &spec = m_doc["params"][param];
    type = spec.is_string() ? spec.get<std::string>() : spec.value("type", std::string());
  }
  if (type != "float") {
    error = "a blend needs a float parameter";
    return false;
  }
  json state = json::object();
  state["name"] = name;
  state["blend"] = json{{"param", param}, {"clips", json::array()}};
  statesOf(layerName).push_back(state);
  setPosition(layerName, name, x, y);
  return true;
}

std::vector<std::string> AnimatorDocument::blendParams(const json &blend) {
  std::vector<std::string> names;
  const json param = blend.is_object() && blend.contains("param") ? blend["param"] : json();
  if (param.is_string())
    names.push_back(param.get<std::string>());
  else if (param.is_array())
    for (const json &name : param)
      names.push_back(name.is_string() ? name.get<std::string>() : std::string());
  return names;
}

void AnimatorDocument::setBlendParams(json &blend, const std::string &x, const std::string &y) {
  blend["param"] = y.empty() ? json(x) : json::array({x, y});
  if (blend.contains("clips") && blend["clips"].is_array())
    for (json &point : blend["clips"]) // those written for as many parameters stay as they were written
      if (!point.contains("at") || point["at"].is_array() != !y.empty())
        setBlendPlace(point, blendPlace(point), !y.empty());
}

glm::vec2 AnimatorDocument::blendPlace(const json &point) {
  const json at = point.is_object() && point.contains("at") ? point["at"] : json();
  if (at.is_array() && at.size() == 2 && at[0].is_number() && at[1].is_number())
    return {at[0].get<float>(), at[1].get<float>()};
  return {at.is_number() ? at.get<float>() : 0.0f, 0.0f};
}

void AnimatorDocument::setBlendPlace(json &point, glm::vec2 place, bool plane) {
  point["at"] = plane ? json::array({tidy(place.x), tidy(place.y)}) : json(tidy(place.x));
}

double AnimatorDocument::tidy(float value) { return std::round(static_cast<double>(value) * 10000.0) / 10000.0; }

bool AnimatorDocument::renameState(const std::string &layerName, const std::string &from, const std::string &to,
                                   std::string &error) {
  json *set = layer(layerName);
  if (!set || indexOf(statesOf(layerName), from) < 0) {
    error = "there is no state \"" + from + "\"";
    return false;
  }
  if (!validStateName(to) || hasState(statesOf(layerName), to)) {
    error = "a state is called \"" + to + "\" already, or the name is empty or \"any\"";
    return false;
  }
  statesOf(layerName)[indexOf(statesOf(layerName), from)]["name"] = to;
  if (set->contains("transitions") && (*set)["transitions"].is_array())
    for (json &transition : (*set)["transitions"]) {
      if (transition.value("from", std::string()) == from)
        transition["from"] = to;
      if (transition.value("to", std::string()) == from)
        transition["to"] = to;
    }
  if (set->value("default", std::string()) == from)
    (*set)["default"] = to;
  if (json *positions = positionsOf(layerName, false))
    renameKey(*positions, from, to);
  touch();
  return true;
}

bool AnimatorDocument::deleteState(const std::string &layerName, const std::string &name, std::string &error) {
  json *set = layer(layerName);
  json &states = statesOf(layerName);
  const int index = indexOf(states, name);
  if (!set || index < 0) {
    error = "there is no state \"" + name + "\"";
    return false;
  }
  if (states.size() <= 1) {
    error = "a layer or the file needs at least one state";
    return false;
  }
  states.erase(states.begin() + index);
  if (set->contains("transitions") && (*set)["transitions"].is_array()) {
    json kept = json::array();
    for (const json &transition : (*set)["transitions"])
      if (transition.value("from", std::string()) != name && transition.value("to", std::string()) != name)
        kept.push_back(transition);
    (*set)["transitions"] = kept;
  }
  if (set->value("default", std::string()) == name || !set->contains("default"))
    (*set)["default"] = states.front().value("name", std::string());
  if (json *positions = positionsOf(layerName, false))
    positions->erase(name);
  touch();
  return true;
}

bool AnimatorDocument::setDefault(const std::string &layerName, const std::string &name, std::string &error) {
  json *set = layer(layerName);
  if (!set || indexOf(statesOf(layerName), name) < 0) {
    error = "there is no state \"" + name + "\"";
    return false;
  }
  (*set)["default"] = name;
  touch();
  return true;
}

bool AnimatorDocument::addTransition(const std::string &layerName, const std::string &from, const std::string &to,
                                     std::string &error) {
  if (!layer(layerName)) {
    error = "there is no layer \"" + layerName + "\"";
    return false;
  }
  json &states = statesOf(layerName);
  if ((from != "any" && indexOf(states, from) < 0) || indexOf(states, to) < 0) {
    error = "a transition needs existing states (or \"any\" to leave from)";
    return false;
  }
  transitionsOf(layerName).push_back(json{{"from", from}, {"to", to}});
  touch();
  return true;
}

bool AnimatorDocument::deleteTransition(const std::string &layerName, int index) {
  json &transitions = transitionsOf(layerName);
  if (index < 0 || index >= static_cast<int>(transitions.size()))
    return false;
  transitions.erase(transitions.begin() + index);
  touch();
  return true;
}

bool AnimatorDocument::moveTransition(const std::string &layerName, int index, int delta, int *moved) {
  json &transitions = transitionsOf(layerName);
  if (index < 0 || index >= static_cast<int>(transitions.size()) || delta == 0)
    return false;
  const std::string from = transitions[index].value("from", std::string("any"));
  // The neighbour in that direction with the same source: the priority is only compared among those
  int other = index + (delta > 0 ? 1 : -1);
  while (other >= 0 && other < static_cast<int>(transitions.size()) &&
         transitions[other].value("from", std::string("any")) != from)
    other += delta > 0 ? 1 : -1;
  if (other < 0 || other >= static_cast<int>(transitions.size()))
    return false;
  std::swap(transitions[index], transitions[other]);
  if (moved)
    *moved = other;
  touch();
  return true;
}

json *AnimatorDocument::param(const std::string &name) {
  if (!m_doc.contains("params") || !m_doc["params"].is_object() || !m_doc["params"].contains(name))
    return nullptr;
  json &spec = m_doc["params"][name];
  // The short form ("speed": "float") is written out, so the type and the rest can be set
  if (spec.is_string())
    spec = json{{"type", spec.get<std::string>()}};
  return &spec;
}

bool AnimatorDocument::addParam(const std::string &name, const std::string &type, std::string &error) {
  if (!validName(name) || (m_doc.contains("params") && m_doc["params"].contains(name))) {
    error = "a parameter is called \"" + name + "\" already, or the name is empty";
    return false;
  }
  if (type != "float" && type != "bool" && type != "trigger") {
    error = "a parameter is a float, a bool or a trigger";
    return false;
  }
  if (!m_doc.contains("params") || !m_doc["params"].is_object())
    m_doc["params"] = json::object();
  m_doc["params"][name] = json{{"type", type}};
  touch();
  return true;
}

bool AnimatorDocument::renameParam(const std::string &from, const std::string &to, std::string &error) {
  if (!m_doc.contains("params") || !m_doc["params"].contains(from)) {
    error = "there is no parameter \"" + from + "\"";
    return false;
  }
  if (!validName(to) || m_doc["params"].contains(to)) {
    error = "a parameter is called \"" + to + "\" already, or the name is empty";
    return false;
  }
  // Rebuilt in the same order, with the new name where the old one was
  json renamed = json::object();
  const json &params = m_doc["params"];
  for (auto it = params.begin(); it != params.end(); ++it)
    renamed[it.key() == from ? to : it.key()] = it.value();
  m_doc["params"] = renamed;

  for (const std::string &layerName : layerNames()) {
    json *set = layer(layerName);
    if (set->contains("transitions") && (*set)["transitions"].is_array())
      for (json &transition : (*set)["transitions"])
        if (transition.contains("when") && transition["when"].is_array())
          for (json &condition : transition["when"])
            if (condition.value("param", std::string()) == from)
              condition["param"] = to;
    if (set->contains("states") && (*set)["states"].is_array())
      for (json &state : (*set)["states"]) {
        if (state.contains("blend") && readsParam(state["blend"], from)) {
          std::vector<std::string> names = blendParams(state["blend"]);
          std::replace(names.begin(), names.end(), from, to);
          setBlendParams(state["blend"], names[0], names.size() > 1 ? names[1] : std::string());
        }
        if (isTimeOf(state, from))
          state["time"] = to;
      }
    if (layerName != AnimationGraph::kBaseLayer && set->contains("weight") && (*set)["weight"].is_string() &&
        (*set)["weight"].get<std::string>() == from)
      (*set)["weight"] = to;
  }
  touch();
  return true;
}

bool AnimatorDocument::deleteParam(const std::string &name, std::string &error) {
  if (!m_doc.contains("params") || !m_doc["params"].contains(name)) {
    error = "there is no parameter \"" + name + "\"";
    return false;
  }
  const std::vector<ParamUse> uses = usesOf(name);
  if (!uses.empty()) {
    error = "\"" + name + "\" is used by " + uses.front().what + ": change that first";
    return false;
  }
  m_doc["params"].erase(name);
  touch();
  return true;
}

bool AnimatorDocument::setParamType(const std::string &name, const std::string &type, std::string &error) {
  json *spec = param(name);
  if (!spec) {
    error = "there is no parameter \"" + name + "\"";
    return false;
  }
  if (type != "float" && type != "bool" && type != "trigger") {
    error = "a parameter is a float, a bool or a trigger";
    return false;
  }
  // A blend or a layer's weight reads a float: such a parameter stays one
  if (type != "float")
    for (const ParamUse &use : usesOf(name))
      if (use.needsFloat) {
        error = "\"" + name + "\" is used by " + use.what + ", which needs a float";
        return false;
      }
  (*spec)["type"] = type;
  touch();
  return true;
}

bool AnimatorDocument::addLayer(const std::string &name, std::string &error) {
  if (!validName(name) || name == AnimationGraph::kBaseLayer || layer(name)) {
    error = "a layer is called \"" + name + "\" already, or the name is empty (\"base\" is the top level)";
    return false;
  }
  if (!m_doc.contains("layers") || !m_doc["layers"].is_array())
    m_doc["layers"] = json::array();
  // A layer starts with one state that plays nothing, so the file is valid
  m_doc["layers"].push_back(json{{"name", name}, {"states", json::array({json{{"name", "empty"}}})}});
  setPosition(name, "empty", 0.0f, 0.0f);
  return true;
}

bool AnimatorDocument::renameLayer(const std::string &from, const std::string &to, std::string &error) {
  json *set = layer(from);
  if (!set || from == AnimationGraph::kBaseLayer) {
    error = "there is no layer \"" + from + "\" to rename";
    return false;
  }
  if (!validName(to) || to == AnimationGraph::kBaseLayer || layer(to)) {
    error = "a layer is called \"" + to + "\" already, or the name is empty";
    return false;
  }
  (*set)["name"] = to;
  // The layer's node positions follow its name
  if (json *positions = positionsOf(from, false)) {
    const json moved = *positions;
    m_doc["editor"]["positions"].erase(from);
    m_doc["editor"]["positions"][to] = moved;
  }
  touch();
  return true;
}

bool AnimatorDocument::deleteLayer(const std::string &name, std::string &error) {
  if (name == AnimationGraph::kBaseLayer || !m_doc.contains("layers") || !m_doc["layers"].is_array()) {
    error = "there is no layer \"" + name + "\" to delete";
    return false;
  }
  json &layers = m_doc["layers"];
  for (size_t i = 0; i < layers.size(); ++i)
    if (layers[i].value("name", std::string()) == name) {
      layers.erase(layers.begin() + static_cast<std::ptrdiff_t>(i));
      if (m_doc.contains("editor") && m_doc["editor"].contains("positions"))
        m_doc["editor"]["positions"].erase(name);
      touch();
      return true;
    }
  error = "there is no layer \"" + name + "\" to delete";
  return false;
}

bool AnimatorDocument::addEvent(const std::string &layerName, const std::string &stateName, const std::string &name,
                                bool window, float at, std::string &error, int *index) {
  json *set = state(layerName, stateName);
  if (!set) {
    error = "there is no state \"" + stateName + "\"";
    return false;
  }
  if (!validName(name)) {
    error = "an event needs a name";
    return false;
  }
  if (!set->contains("clip") && !set->contains("blend")) {
    error = "\"" + stateName + "\" plays nothing, so it has no events";
    return false;
  }
  json event = json{{"name", name}};
  if (window) {
    const double from = std::min(roundTime(at), roundTime(1.0 - animatorTimeline::kDefaultWindow));
    event["from"] = from;
    event["to"] = roundTime(std::min(1.0, from + animatorTimeline::kDefaultWindow));
  } else {
    event["at"] = roundTime(at);
  }
  if (!set->contains("events") || !(*set)["events"].is_array())
    (*set)["events"] = json::array();
  json &events = (*set)["events"];
  events.push_back(event);
  int position = static_cast<int>(events.size()) - 1;
  sortByStart(events, &position);
  if (index)
    *index = position;
  touch();
  return true;
}

bool AnimatorDocument::setEventAt(const std::string &layerName, const std::string &stateName, int index, float at,
                                  std::string &error, int *moved) {
  json *set = state(layerName, stateName);
  json *event = eventAt(set, index, stateName, error);
  if (!event)
    return false;
  if (event->contains("from")) {
    error = "that event is a window, not a point";
    return false;
  }
  if (moved)
    *moved = index;
  if (event->contains("at") && (*event)["at"] == json(roundTime(at)))
    return true; // where it is already: not an edit
  (*event)["at"] = roundTime(at);
  int position = index;
  sortByStart((*set)["events"], &position);
  if (moved)
    *moved = position;
  touch();
  return true;
}

bool AnimatorDocument::setEventWindow(const std::string &layerName, const std::string &stateName, int index, float from,
                                      float to, float minWidth, std::string &error, int *moved) {
  json *set = state(layerName, stateName);
  json *event = eventAt(set, index, stateName, error);
  if (!event)
    return false;
  if (!event->contains("from")) {
    error = "that event is a point, not a window";
    return false;
  }
  const float least = std::clamp(minWidth, 0.0001f, 1.0f);
  const float end = std::clamp(to, least, 1.0f);
  const float start = std::clamp(from, 0.0f, end - least);
  if (moved)
    *moved = index;
  if ((*event)["from"] == json(roundTime(start)) && event->contains("to") && (*event)["to"] == json(roundTime(end)))
    return true; // as it is already: not an edit
  (*event)["from"] = roundTime(start);
  (*event)["to"] = roundTime(end);
  int position = index;
  sortByStart((*set)["events"], &position);
  if (moved)
    *moved = position;
  touch();
  return true;
}

bool AnimatorDocument::convertEvent(const std::string &layerName, const std::string &stateName, int index,
                                    bool toWindow, std::string &error, int *moved) {
  json *set = state(layerName, stateName);
  json *event = eventAt(set, index, stateName, error);
  if (!event)
    return false;
  const bool window = event->contains("from");
  if (window == toWindow) {
    error = toWindow ? "that event is a window already" : "that event is a point already";
    return false;
  }
  if (toWindow) {
    const double from = std::min(roundTime(event->value("at", 0.0)), roundTime(1.0 - animatorTimeline::kDefaultWindow));
    event->erase("at");
    (*event)["from"] = from;
    (*event)["to"] = roundTime(std::min(1.0, from + animatorTimeline::kDefaultWindow));
  } else {
    const double at = event->value("from", 0.0);
    event->erase("from");
    event->erase("to");
    (*event)["at"] = roundTime(at);
  }
  int position = index;
  sortByStart((*set)["events"], &position);
  if (moved)
    *moved = position;
  touch();
  return true;
}

bool AnimatorDocument::renameEvent(const std::string &layerName, const std::string &stateName, int index,
                                   const std::string &name, std::string &error) {
  json *event = eventAt(state(layerName, stateName), index, stateName, error);
  if (!event)
    return false;
  if (!validName(name)) {
    error = "an event needs a name";
    return false;
  }
  (*event)["name"] = name;
  touch();
  return true;
}

bool AnimatorDocument::renameEvents(const std::string &layerName, const std::string &stateName, const std::string &from,
                                    const std::string &to, std::string &error) {
  json *set = state(layerName, stateName);
  if (!set || !set->contains("events") || !(*set)["events"].is_array()) {
    error = "there is no event \"" + from + "\" in \"" + stateName + "\"";
    return false;
  }
  if (!validName(to)) {
    error = "an event needs a name";
    return false;
  }
  int count = 0;
  for (json &event : (*set)["events"])
    if (event.value("name", std::string()) == from) {
      event["name"] = to;
      ++count;
    }
  if (count == 0) {
    error = "there is no event \"" + from + "\" in \"" + stateName + "\"";
    return false;
  }
  touch();
  return true;
}

bool AnimatorDocument::deleteEvent(const std::string &layerName, const std::string &stateName, int index,
                                   std::string &error) {
  json *set = state(layerName, stateName);
  if (!eventAt(set, index, stateName, error))
    return false;
  (*set)["events"].erase((*set)["events"].begin() + index);
  touch();
  return true;
}

bool AnimatorDocument::sortEvents(const std::string &layerName, const std::string &stateName, int *index) {
  json *set = state(layerName, stateName);
  if (!set || !set->contains("events") || !(*set)["events"].is_array())
    return false;
  if (!sortByStart((*set)["events"], index))
    return false;
  touch();
  return true;
}
