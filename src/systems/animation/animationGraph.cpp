// Reading animation state machine definitions.

#include "systems/animation/animationGraph.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

int AnimationGraph::StateSet::findState(const std::string &name) const {
  for (size_t i = 0; i < states.size(); ++i)
    if (states[i].name == name)
      return static_cast<int>(i);
  return -1;
}

// Each clip's share falls from 1 at its own point to 0 at every other one, along the line between the two, and the
// least of those is what counts (gradient band interpolation, by Rune Skovbo Johansen). Unlike triangles between the
// points, it takes them wherever they are, and a value outside them all is as good as one inside.
void AnimationGraph::State::blendShares(glm::vec2 value, std::vector<float> &shares) const {
  shares.assign(blend.size(), 0.0f);
  if (blend.empty())
    return;
  if (std::isnan(value.x) || std::isnan(value.y)) { // nowhere: the first clip
    shares[0] = 1.0f;
    return;
  }
  value = glm::clamp(value, glm::vec2(-1.0e6f), glm::vec2(1.0e6f));
  float sum = 0.0f;
  for (size_t i = 0; i < blend.size(); ++i) {
    float share = 1.0f;
    for (size_t j = 0; j < blend.size() && share > 0.0f; ++j) {
      const glm::vec2 toOther = blend[j].at - blend[i].at;
      const float squared = glm::dot(toOther, toOther);
      if (squared > 0.0f)
        share = std::min(share, 1.0f - glm::dot(value - blend[i].at, toOther) / squared);
      else if (j < i)
        share = 0.0f; // two at one point: the first
    }
    shares[i] = std::max(share, 0.0f);
    sum += shares[i];
  }
  if (sum <= 0.0f) { // rounding, very far away
    shares[0] = sum = 1.0f;
  }
  for (float &share : shares)
    share /= sum;
}

namespace {
bool parseOp(const std::string &text, AnimationGraph::Op &op) {
  static const std::map<std::string, AnimationGraph::Op> ops = {
      {">", AnimationGraph::Op::Greater},        {"<", AnimationGraph::Op::Less},
      {">=", AnimationGraph::Op::GreaterEqual},  {"<=", AnimationGraph::Op::LessEqual},
      {"==", AnimationGraph::Op::Equal},         {"!=", AnimationGraph::Op::NotEqual},
      {"true", AnimationGraph::Op::IsTrue},      {"false", AnimationGraph::Op::IsFalse},
      {"trigger", AnimationGraph::Op::Triggered}};
  auto it = ops.find(text);
  if (it == ops.end())
    return false;
  op = it->second;
  return true;
}

float numberOf(const json &value, float fallback) {
  if (value.is_boolean())
    return value.get<bool>() ? 1.0f : 0.0f;
  return value.is_number() ? value.get<float>() : fallback;
}

std::string textOf(const json &object, const char *key, const std::string &fallback = std::string()) {
  if (!object.is_object())
    return fallback;
  auto it = object.find(key);
  return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
}

float floatOf(const json &object, const char *key, float fallback) {
  if (!object.is_object())
    return fallback;
  auto it = object.find(key);
  return it != object.end() ? numberOf(*it, fallback) : fallback;
}

// Where an error belongs, for the messages: "" for the base, ` of layer "upper"` for a layer
std::string where(const std::string &layer) { return layer.empty() ? std::string() : " of layer \"" + layer + "\""; }

// A state's "events": `{"name": "step", "at": 0.3}` or `{"name": "damage", "from": 0.35, "to": 0.6}`
bool parseEvents(const json &list, AnimationGraph::State &state, const std::string &layer, std::string &error) {
  const std::string in = "state \"" + state.name + "\"" + where(layer);
  if (state.empty) {
    error = in + " plays nothing, so it has no clip to put \"events\" on";
    return false;
  }
  if (!list.is_array()) {
    error = "\"events\" of " + in + " must be a list";
    return false;
  }
  for (const json &item : list) {
    AnimationGraph::Event event;
    event.name = textOf(item, "name");
    if (event.name.empty()) {
      error = "an event of " + in + " has no \"name\"";
      return false;
    }
    const std::string about = "event \"" + event.name + "\" of " + in;
    const bool hasAt = item.contains("at"), hasFrom = item.contains("from"), hasTo = item.contains("to");
    if (hasAt && (hasFrom || hasTo)) {
      error = about + " has both \"at\" and \"from\"/\"to\": a moment or a window, not both";
      return false;
    }
    if (!hasAt && !(hasFrom && hasTo)) {
      error = about + " needs \"at\" (a moment) or both \"from\" and \"to\" (a window)";
      return false;
    }
    event.window = !hasAt;
    for (const char *key : {"at", "from", "to"}) {
      if (!item.contains(key))
        continue;
      const json &value = item[key];
      if (!value.is_number() || value.get<float>() < 0.0f || value.get<float>() > 1.0f) {
        error = about + ": \"" + key + "\" is a share of the clip, a number from 0 to 1";
        return false;
      }
    }
    if (event.window) {
      event.from = item["from"].get<float>();
      event.to = item["to"].get<float>();
      if (event.from >= event.to) {
        error = about + ": \"from\" must be less than \"to\"";
        return false;
      }
    } else {
      event.at = item["at"].get<float>();
    }
    state.events.push_back(std::move(event));
  }
  return true;
}

bool parseStates(const json &list, const std::map<std::string, AnimationGraph::Param> &params,
                 AnimationGraph::StateSet &set, bool allowEmpty, const std::string &layer, std::string &error) {
  for (const json &item : list) {
    AnimationGraph::State state;
    state.name = textOf(item, "name");
    if (state.name.empty()) {
      error = "a state" + where(layer) + " has no \"name\"";
      return false;
    }
    if (set.findState(state.name) >= 0) {
      error = "two states" + where(layer) + " are called \"" + state.name + "\"";
      return false;
    }
    state.speed = floatOf(item, "speed", 1.0f);
    if (item.contains("loop"))
      state.loop = floatOf(item, "loop", 1.0f) != 0.0f;
    state.reference = textOf(item, "reference");
    if (item.contains("time")) {
      state.timeParam = textOf(item, "time");
      auto param = params.find(state.timeParam);
      if (param == params.end() || param->second.type != AnimationGraph::ParamType::Float) {
        error = "state \"" + state.name + "\": the \"time\" needs a float parameter, \"" + state.timeParam +
                "\" is not one";
        return false;
      }
    }
    if (item.contains("blend")) {
      const json &blend = item["blend"];
      const json &names = blend.is_object() && blend.contains("param") ? blend["param"] : json();
      const bool plane = names.is_array();
      if (plane && (names.size() != 2 || !names[0].is_string() || !names[1].is_string())) {
        error = "state \"" + state.name + "\": the blend's \"param\" is one float parameter, or a list of two";
        return false;
      }
      state.blendParam = plane ? names[0].get<std::string>() : textOf(blend, "param");
      state.blendParamY = plane ? names[1].get<std::string>() : std::string();
      for (const std::string *name : {&state.blendParam, &state.blendParamY}) {
        if (name == &state.blendParamY && !plane)
          continue;
        auto param = params.find(*name);
        if (param == params.end() || param->second.type != AnimationGraph::ParamType::Float) {
          error = "state \"" + state.name + "\": the blend needs a float parameter, \"" + *name + "\" is not one";
          return false;
        }
      }
      if (!blend.contains("clips") || !blend["clips"].is_array() || blend["clips"].empty()) {
        error = "state \"" + state.name + "\": the blend needs a list of \"clips\"";
        return false;
      }
      for (const json &point : blend["clips"]) {
        AnimationGraph::BlendPoint blendPoint;
        blendPoint.clip = textOf(point, "clip");
        if (blendPoint.clip.empty()) {
          error = "state \"" + state.name + "\": a blend clip has no \"clip\"";
          return false;
        }
        blendPoint.speed = floatOf(point, "speed", 1.0f);
        if (!(blendPoint.speed > 0.0f)) { // the clips of a blend go through one cycle together, all forward
          error =
              "state \"" + state.name + "\": the \"speed\" of \"" + blendPoint.clip + "\" in the blend must be above 0";
          return false;
        }
        if (plane) {
          const json &at = point.contains("at") ? point["at"] : json();
          if (!at.is_array() || at.size() != 2 || !at[0].is_number() || !at[1].is_number()) {
            error = "state \"" + state.name + "\": with two parameters, the \"at\" of \"" + blendPoint.clip +
                    "\" is a list of two numbers";
            return false;
          }
          blendPoint.at = {at[0].get<float>(), at[1].get<float>()};
        } else {
          blendPoint.at.x = floatOf(point, "at", 0.0f);
        }
        state.blend.push_back(blendPoint);
      }
      std::stable_sort(state.blend.begin(), state.blend.end(),
                       [](const AnimationGraph::BlendPoint &a, const AnimationGraph::BlendPoint &b) {
                         return a.at.x != b.at.x ? a.at.x < b.at.x : a.at.y < b.at.y;
                       });
    } else if (item.contains("clip") && item["clip"].is_string()) {
      state.clip = item["clip"].get<std::string>();
    } else if (allowEmpty) {
      state.empty = true; // a layer's state that plays nothing
    } else {
      error =
          "state \"" + state.name + "\" has neither a \"clip\" nor a \"blend\" (only a layer's state may play nothing)";
      return false;
    }
    if (item.contains("events") && !parseEvents(item["events"], state, layer, error))
      return false;
    if (item.contains("rootMotion")) {
      const json &motion = item["rootMotion"];
      if (allowEmpty) {
        error = "state \"" + state.name + "\"" + where(layer) + " has root motion, which only the base layer's " +
                "states can have (a layer does not move the character)";
        return false;
      }
      if (motion.is_boolean()) {
        state.rootMotion.enabled = motion.get<bool>();
      } else if (motion.is_object()) {
        state.rootMotion.enabled = true;
        state.rootMotion.scale = floatOf(motion, "scale", 1.0f);
        state.rootMotion.rotation = motion.contains("rotation") && floatOf(motion, "rotation", 0.0f) != 0.0f;
      } else {
        error = "state \"" + state.name + "\": \"rootMotion\" is true, false or { \"scale\", \"rotation\" }";
        return false;
      }
    }
    if (item.contains("footIK")) {
      if (allowEmpty || !item["footIK"].is_boolean()) {
        error = "state \"" + state.name + "\"" + where(layer) +
                (allowEmpty ? " has \"footIK\", which only the base layer's states can have"
                            : ": \"footIK\" is true or false (the graph's \"footIK\" sets up the legs)");
        return false;
      }
      state.footIK = item["footIK"].get<bool>();
    }
    set.states.push_back(std::move(state));
  }
  return true;
}

bool anyEvents(const AnimationGraph::StateSet &set) {
  for (const AnimationGraph::State &state : set.states)
    if (!state.events.empty())
      return true;
  return false;
}

bool parseTransitions(const json &list, const std::map<std::string, AnimationGraph::Param> &params,
                      AnimationGraph::StateSet &set, const std::string &layer, std::string &error) {
  using Op = AnimationGraph::Op;
  if (!list.is_array()) {
    error = "\"transitions\"" + where(layer) + " must be a list";
    return false;
  }
  for (const json &item : list) {
    AnimationGraph::Transition transition;
    const std::string from = textOf(item, "from", "any");
    const std::string to = textOf(item, "to");
    if (from != "any" && (transition.from = set.findState(from)) < 0) {
      error = "a transition leaves \"" + from + "\", which is no state" + where(layer);
      return false;
    }
    if ((transition.to = set.findState(to)) < 0) {
      error = "a transition goes to \"" + to + "\", which is no state" + where(layer);
      return false;
    }
    transition.fade = std::max(0.0f, floatOf(item, "fade", 0.2f));
    if (item.contains("exitTime"))
      transition.exitTime = std::max(0.0f, floatOf(item, "exitTime", 0.0f));
    if (item.contains("when")) {
      if (!item["when"].is_array()) {
        error = "\"when\" must be a list of conditions";
        return false;
      }
      for (const json &spec : item["when"]) {
        AnimationGraph::Condition condition;
        condition.param = textOf(spec, "param");
        auto param = params.find(condition.param);
        if (param == params.end()) {
          error = "a condition uses \"" + condition.param + "\", which is no parameter";
          return false;
        }
        const std::string op =
            textOf(spec, "op", param->second.type == AnimationGraph::ParamType::Trigger ? "trigger" : "true");
        if (!parseOp(op, condition.op)) {
          error = "a condition on \"" + condition.param + "\" has the operator \"" + op + "\"";
          return false;
        }
        const bool hasValue = spec.is_object() && spec.contains("value");
        condition.value = floatOf(spec, "value", 0.0f);
        // `== true` and `== false` on a bool read as the plain true and false conditions
        if (condition.op == Op::Equal && param->second.type != AnimationGraph::ParamType::Float && hasValue)
          condition.op = condition.value != 0.0f ? Op::IsTrue : Op::IsFalse;
        transition.when.push_back(condition);
      }
    }
    set.transitions.push_back(std::move(transition));
  }
  return true;
}

bool parseLayer(const json &item, const AnimationGraph &graph, AnimationGraph::Layer &layer, std::string &error) {
  layer.name = textOf(item, "name");
  if (layer.name.empty()) {
    error = "a layer has no \"name\"";
    return false;
  }
  if (layer.name == AnimationGraph::kBaseLayer) {
    error = "a layer cannot be called \"base\": that is the top-level states";
    return false;
  }
  for (const AnimationGraph::Layer &other : graph.layers)
    if (other.name == layer.name) {
      error = "two layers are called \"" + layer.name + "\"";
      return false;
    }
  layer.additive = item.contains("additive") && floatOf(item, "additive", 0.0f) != 0.0f;

  if (item.contains("weight")) {
    const json &weight = item["weight"];
    if (weight.is_string()) {
      layer.weightParam = weight.get<std::string>();
      auto param = graph.params.find(layer.weightParam);
      if (param == graph.params.end() || param->second.type != AnimationGraph::ParamType::Float) {
        error = "layer \"" + layer.name + "\": the weight needs a float parameter, \"" + layer.weightParam +
                "\" is not one";
        return false;
      }
    } else if (weight.is_number()) {
      layer.weight = std::clamp(weight.get<float>(), 0.0f, 1.0f);
    } else {
      error = "layer \"" + layer.name + "\": \"weight\" is a number or the name of a float parameter";
      return false;
    }
  }

  if (item.contains("mask")) {
    const json &mask = item["mask"];
    layer.masked = true;
    if (mask.is_array()) {
      for (const json &node : mask) {
        if (!node.is_string()) {
          error = "layer \"" + layer.name + "\": the mask lists node names";
          return false;
        }
        layer.mask.emplace_back(node.get<std::string>(), 1.0f);
      }
    } else if (mask.is_object()) {
      for (const auto &[node, weight] : mask.items()) {
        if (!weight.is_number()) {
          error = "layer \"" + layer.name + "\": the mask weight of \"" + node + "\" is not a number";
          return false;
        }
        layer.mask.emplace_back(node, std::clamp(weight.get<float>(), 0.0f, 1.0f));
      }
    } else {
      error = "layer \"" + layer.name + "\": \"mask\" is a list of node names or an object of name: weight";
      return false;
    }
    if (layer.mask.empty()) {
      error = "layer \"" + layer.name + "\": the mask names no node (leave it out for the whole skeleton)";
      return false;
    }
  }

  if (!item.contains("states") || !item["states"].is_array() || item["states"].empty()) {
    error = "layer \"" + layer.name + "\": \"states\" must be a list with at least one state";
    return false;
  }
  if (!parseStates(item["states"], graph.params, layer, true, layer.name, error))
    return false;
  if (item.contains("default")) {
    layer.defaultState = layer.findState(textOf(item, "default"));
    if (layer.defaultState < 0) {
      error = "layer \"" + layer.name + "\": \"default\" names no state of it";
      return false;
    }
  }
  if (item.contains("transitions") && !parseTransitions(item["transitions"], graph.params, layer, layer.name, error))
    return false;
  return true;
}
} // namespace

bool AnimationGraph::parse(const json &data, AnimationGraph &graph, std::string &error) {
  graph = AnimationGraph();
  if (!data.is_object()) {
    error = "not a JSON object";
    return false;
  }

  if (data.contains("params")) {
    if (!data["params"].is_object()) {
      error = "\"params\" must be an object";
      return false;
    }
    for (const auto &[name, spec] : data["params"].items()) {
      Param param;
      // "speed": "float" is the short form of {"type": "float"}
      const std::string type = spec.is_string() ? spec.get<std::string>() : textOf(spec, "type", "float");
      if (type == "float")
        param.type = ParamType::Float;
      else if (type == "bool")
        param.type = ParamType::Bool;
      else if (type == "trigger")
        param.type = ParamType::Trigger;
      else {
        error = "parameter \"" + name + "\" has type \"" + type + "\" (float, bool or trigger)";
        return false;
      }
      param.initial = floatOf(spec, "default", 0.0f);
      const std::string source = textOf(spec, "source");
      if (source == "speed")
        param.source = Source::Speed;
      else if (source == "forwardSpeed")
        param.source = Source::ForwardSpeed;
      else if (source == "sideSpeed")
        param.source = Source::SideSpeed;
      else if (source == "verticalSpeed")
        param.source = Source::VerticalSpeed;
      else if (source == "grounded")
        param.source = Source::Grounded;
      else if (!source.empty()) {
        error = "parameter \"" + name + "\" has source \"" + source +
                "\" (speed, forwardSpeed, sideSpeed, verticalSpeed or grounded)";
        return false;
      }
      graph.params[name] = param;
    }
  }

  if (!data.contains("states") || !data["states"].is_array() || data["states"].empty()) {
    error = "\"states\" must be a list with at least one state";
    return false;
  }
  if (!parseStates(data["states"], graph.params, graph.base, false, std::string(), error))
    return false;

  graph.rootBone = textOf(data, "rootBone");
  if (data.contains("footIK")) {
    const json &ik = data["footIK"];
    if (ik.is_boolean()) {
      graph.footIK.enabled = ik.get<bool>();
    } else if (ik.is_object()) {
      graph.footIK.enabled = true;
      graph.footIK.pelvis = textOf(ik, "pelvis");
      graph.footIK.maxStep = std::max(floatOf(ik, "maxStep", 0.4f), 0.01f);
      if (ik.contains("legs")) {
        if (!ik["legs"].is_array()) {
          error = "\"footIK\".\"legs\" must be a list of { \"hip\", \"knee\", \"foot\" }";
          return false;
        }
        for (const json &leg : ik["legs"]) {
          AnimationGraph::FootIK::Leg parsed{textOf(leg, "hip"), textOf(leg, "knee"), textOf(leg, "foot")};
          if (parsed.hip.empty() || parsed.knee.empty() || parsed.foot.empty()) {
            error = "every leg of \"footIK\" needs a \"hip\", a \"knee\" and a \"foot\" (node names)";
            return false;
          }
          graph.footIK.legs.push_back(std::move(parsed));
        }
      }
    } else {
      error = "\"footIK\" is true, false or { \"legs\", \"pelvis\", \"maxStep\" }";
      return false;
    }
  }

  if (data.contains("default")) {
    graph.base.defaultState = graph.base.findState(textOf(data, "default"));
    if (graph.base.defaultState < 0) {
      error = "\"default\" names no state";
      return false;
    }
  }

  if (data.contains("transitions") &&
      !parseTransitions(data["transitions"], graph.params, graph.base, std::string(), error))
    return false;

  if (data.contains("layers")) {
    if (!data["layers"].is_array()) {
      error = "\"layers\" must be a list";
      return false;
    }
    for (const json &item : data["layers"]) {
      Layer layer;
      if (!parseLayer(item, graph, layer, error))
        return false;
      graph.layers.push_back(std::move(layer));
    }
  }
  graph.hasEvents = anyEvents(graph.base);
  for (const Layer &layer : graph.layers)
    graph.hasEvents = graph.hasEvents || anyEvents(layer);
  return true;
}
