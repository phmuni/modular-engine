// The bindings of actions and axes, the game's and the player's: see controlMap.h.

#include "systems/app/controlMap.h"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>
#include <utility>

namespace {
using Kind = InputBinding::Kind;

bool ofGamepad(const InputBinding &binding) {
  return binding.kind == Kind::GamepadButton || binding.kind == Kind::GamepadAxis;
}

// Nothing: what is left of a binding whose key went to another control
bool isNothing(const InputBinding &binding) {
  return (binding.kind == Kind::Key || binding.kind == Kind::KeyPair) && binding.key == SDL_SCANCODE_UNKNOWN &&
         binding.positiveKey == SDL_SCANCODE_UNKNOWN;
}

SDL_Scancode &keyOf(InputBinding &pair, int way) { return way < 0 ? pair.key : pair.positiveKey; }
SDL_Scancode keyOf(const InputBinding &pair, int way) { return way < 0 ? pair.key : pair.positiveKey; }

bool same(const InputBinding &a, const InputBinding &b) {
  return a.kind == b.kind && a.key == b.key && a.positiveKey == b.positiveKey && a.mouseButton == b.mouseButton &&
         a.gamepadButton == b.gamepadButton && a.gamepadAxis == b.gamepadAxis && (a.scale < 0.0f) == (b.scale < 0.0f);
}

bool same(const ControlMap::Bindings &a, const ControlMap::Bindings &b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                    [](const InputBinding &x, const InputBinding &y) { return same(x, y); });
}

// What one way of a control reads through a binding: the binding itself for an action, a key of the pair for an axis
std::optional<InputBinding> readBy(const InputBinding &binding, int way) {
  if (way == 0)
    return isNothing(binding) || binding.kind == Kind::KeyPair ? std::nullopt : std::optional(binding);
  if (binding.kind != Kind::KeyPair || keyOf(binding, way) == SDL_SCANCODE_UNKNOWN)
    return std::nullopt;
  return InputBinding::keyboard(keyOf(binding, way));
}

// The first the control reads of the gamepad, or of the keyboard and mouse: the one shown, and changed. -1 for none.
int shownIndex(const ControlMap::Bindings &bindings, int way, bool gamepad) {
  for (size_t i = 0; i < bindings.size(); ++i)
    if (const auto read = readBy(bindings[i], way); read && ofGamepad(*read) == gamepad)
      return static_cast<int>(i);
  return -1;
}

// Puts `input` where the binding has something for that way, or takes it away
void put(InputBinding &binding, int way, const std::optional<InputBinding> &input) {
  if (way == 0)
    binding = input.value_or(InputBinding::keyboard(SDL_SCANCODE_UNKNOWN));
  else
    keyOf(binding, way) = input ? input->key : SDL_SCANCODE_UNKNOWN;
}

bool takesInput(int way, const InputBinding &input) {
  return way == 0 ? input.kind != Kind::KeyPair : input.kind == Kind::Key;
}

// "heavyAttack", "heavy_attack": "Heavy attack"
std::string readable(const std::string &name) {
  std::string text;
  for (const char c : name) {
    const auto letter = static_cast<unsigned char>(c);
    if (c == '_' || c == '-' || c == ' ') {
      if (!text.empty() && text.back() != ' ')
        text += ' ';
    } else if (std::isupper(letter) && !text.empty()) {
      if (text.back() != ' ')
        text += ' ';
      text += static_cast<char>(std::tolower(letter));
    } else {
      text += text.empty() ? static_cast<char>(std::toupper(letter)) : c;
    }
  }
  return text;
}

nlohmann::json written(const std::map<std::string, ControlMap::Bindings, std::less<>> &choices) {
  nlohmann::json section = nlohmann::json::object();
  for (const auto &[name, bindings] : choices) {
    nlohmann::json &list = section[name] = nlohmann::json::array();
    for (const InputBinding &binding : bindings)
      list.push_back(binding.name());
  }
  return section;
}
} // namespace

void ControlMap::bind(Controls &controls, const std::string &name, Bindings bindings) {
  const auto [entry, added] = controls.try_emplace(name);
  if (added)
    entry->second.order = m_nextOrder++;
  entry->second.game = std::move(bindings);
  apply();
}

void ControlMap::apply() {
  const auto over = [](Controls &controls, const Choices &choices) {
    for (auto &[name, control] : controls) {
      const auto chosen = choices.find(name);
      control.now = chosen == choices.end() ? control.game : chosen->second;
    }
  };
  over(m_actions, m_playerActions);
  over(m_axes, m_playerAxes);
  ++m_revision;
}

ControlMap::Place ControlMap::find(std::string_view id) {
  if (const auto action = m_actions.find(id); action != m_actions.end())
    return {&action->second, 0};
  if (id.empty() || (id.back() != '-' && id.back() != '+'))
    return {};
  const auto axis = m_axes.find(id.substr(0, id.size() - 1));
  const bool keys =
      axis != m_axes.end() && std::any_of(axis->second.game.begin(), axis->second.game.end(),
                                          [](const InputBinding &binding) { return binding.kind == Kind::KeyPair; });
  return keys ? Place{&axis->second, id.back() == '-' ? -1 : 1} : Place{};
}

bool ControlMap::has(std::string_view id) const { return const_cast<ControlMap *>(this)->find(id).control != nullptr; }

bool ControlMap::takes(std::string_view id, const InputBinding &input) const {
  const Place place = const_cast<ControlMap *>(this)->find(id);
  return place.control && takesInput(place.way, input);
}

bool ControlMap::choose(std::string_view id, const InputBinding &input) {
  const Place target = find(id);
  if (!target.control || !takesInput(target.way, input))
    return false;
  const bool gamepad = ofGamepad(input);
  Bindings &own = target.control->now;
  const int shown = shownIndex(own, target.way, gamepad);
  std::optional<InputBinding> before; // what this control had: goes to the one that had `input`
  if (shown >= 0)
    before = readBy(own[shown], target.way);

  const auto giveUp = [&](Control &control, int way) {
    const int first = shownIndex(control.now, way, gamepad);
    for (size_t i = 0; i < control.now.size(); ++i) {
      const auto read = readBy(control.now[i], way);
      if (!read || !same(*read, input))
        continue;
      const bool swap = static_cast<int>(i) == first && before && takesInput(way, *before);
      put(control.now[i], way, swap ? before : std::nullopt);
    }
  };
  // Every way of each: an axis can read a key alone too, and an action a pair
  for (Controls *controls : {&m_actions, &m_axes})
    for (auto &[name, control] : *controls)
      for (const int way : {0, -1, 1})
        if (&control != target.control || (target.way != 0 && way != target.way))
          giveUp(control, way);

  for (size_t i = 0; i < own.size(); ++i) // another of its own that is the same: once is enough
    if (const auto read = readBy(own[i], target.way); static_cast<int>(i) != shown && read && same(*read, input))
      put(own[i], target.way, std::nullopt);
  if (shown >= 0) {
    put(own[shown], target.way, input);
  } else if (target.way == 0) {
    own.push_back(input);
  } else {
    // The first pair may have lost this key: it goes back in there
    auto pair = std::find_if(own.begin(), own.end(), [](const InputBinding &b) { return b.kind == Kind::KeyPair; });
    if (pair == own.end())
      pair = own.insert(own.begin(), InputBinding::keys(SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN));
    put(*pair, target.way, input);
  }

  const auto keep = [](Controls &controls, Choices &choices) {
    for (auto &[name, control] : controls) {
      control.now.erase(std::remove_if(control.now.begin(), control.now.end(), isNothing), control.now.end());
      if (same(control.now, control.game))
        choices.erase(name);
      else
        choices[name] = control.now;
    }
  };
  keep(m_actions, m_playerActions);
  keep(m_axes, m_playerAxes);
  ++m_revision;
  ++m_playerRevision;
  return true;
}

void ControlMap::reset() {
  m_playerActions.clear();
  m_playerAxes.clear();
  apply();
  ++m_playerRevision;
}

nlohmann::json ControlMap::player() const {
  if (m_playerActions.empty() && m_playerAxes.empty())
    return nullptr;
  return {{"actions", written(m_playerActions)}, {"axes", written(m_playerAxes)}};
}

void ControlMap::setPlayer(const nlohmann::json &choices) {
  const auto read = [&choices](const char *section, Choices &into) {
    into.clear();
    if (!choices.is_object() || !choices.contains(section) || !choices[section].is_object())
      return;
    for (const auto &[name, list] : choices[section].items()) {
      if (!list.is_array())
        continue;
      Bindings bindings;
      for (const auto &item : list)
        if (const auto binding = item.is_string() ? InputBinding::parse(item.get<std::string>()) : std::nullopt)
          bindings.push_back(*binding);
      if (!bindings.empty() || list.empty()) // a list of nothing known says nothing about what the player wanted
        into[name] = std::move(bindings);
    }
  };
  read("actions", m_playerActions);
  read("axes", m_playerAxes);
  apply();
  ++m_playerRevision;
}

std::vector<InputControl> ControlMap::list(SDL_GamepadType gamepad) const {
  const auto inOrder = [](const Controls &controls) {
    std::vector<Controls::const_pointer> sorted;
    for (const auto &entry : controls)
      sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(), [](auto *a, auto *b) { return a->second.order < b->second.order; });
    return sorted;
  };
  const auto labelOf = [this](const std::string &name, int way) {
    const auto given = m_labels.find(name);
    if (given != m_labels.end())
      return given->second[way > 0 ? 1 : 0];
    return readable(name) + (way == 0 ? "" : way < 0 ? " -" : " +");
  };
  const auto shown = [gamepad](const Bindings &bindings, int way, bool onGamepad) {
    const int index = shownIndex(bindings, way, onGamepad);
    return index < 0 ? std::string() : readBy(bindings[index], way)->label(gamepad);
  };
  std::vector<InputControl> controls;
  for (const auto *axis : inOrder(m_axes)) {
    for (const int way : {-1, 1}) {
      const std::string id = axis->first + (way < 0 ? "-" : "+");
      if (!has(id))
        continue;
      InputControl control{id, labelOf(axis->first, way), shown(axis->second.now, way, false), {}};
      // Its stick is not chosen here, but it is what the gamepad has for it
      for (const InputBinding &binding : axis->second.now)
        if (binding.kind == Kind::GamepadAxis && control.gamepad.empty())
          control.gamepad =
              InputBinding::gamepad(binding.gamepadAxis, binding.scale * static_cast<float>(way)).label(gamepad);
      controls.push_back(std::move(control));
    }
  }
  for (const auto *action : inOrder(m_actions))
    controls.push_back({action->first, labelOf(action->first, 0), shown(action->second.now, 0, false),
                        shown(action->second.now, 0, true)});
  return controls;
}

std::string ControlMap::label(std::string_view name, bool forGamepad, SDL_GamepadType gamepad) const {
  if (const auto action = m_actions.find(name); action != m_actions.end()) {
    const int index = shownIndex(action->second.now, 0, forGamepad);
    return index < 0 ? std::string() : action->second.now[index].label(gamepad);
  }
  const auto axis = m_axes.find(name);
  if (axis == m_axes.end())
    return {};
  for (const InputBinding &binding : axis->second.now)
    if (ofGamepad(binding) == forGamepad)
      return binding.kind == Kind::GamepadAxis ? InputBinding::stickLabel(binding.gamepadAxis) : binding.label(gamepad);
  return {};
}

bool ControlMap::reads(SDL_GamepadButton button) const {
  const auto among = [button](const Controls &controls) {
    return std::any_of(controls.begin(), controls.end(), [button](const auto &entry) {
      return std::any_of(entry.second.now.begin(), entry.second.now.end(), [button](const InputBinding &binding) {
        return binding.kind == Kind::GamepadButton && binding.gamepadButton == button;
      });
    });
  };
  return among(m_actions) || among(m_axes);
}

bool ControlMap::axisReads(SDL_GamepadAxis axis) const {
  return std::any_of(m_axes.begin(), m_axes.end(), [axis](const auto &entry) {
    return std::any_of(entry.second.now.begin(), entry.second.now.end(), [axis](const InputBinding &binding) {
      return binding.kind == Kind::GamepadAxis && binding.gamepadAxis == axis;
    });
  });
}
