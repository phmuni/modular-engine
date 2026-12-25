#pragma once
// What each action and axis reads: the bindings the game gave it, with the player's own choices over them. The part of
// the input that changes when a player presses "Jump" in a Controls screen and then a key (see InputSystem::rebind).

#include "systems/app/inputBinding.h"
#include <SDL3/SDL_gamepad.h>
#include <array>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A line of a Controls screen: something the player can choose a key or a button for
struct InputControl {
  std::string id;       // an action's name; an axis has two, its name with "-" and with "+" ("moveX-": to the left)
  std::string label;    // "Jump": from the bindings file's "labels", else made from the name
  std::string keyboard; // the key or mouse button it reads, as the player's keyboard names it; empty for none
  std::string gamepad;  // the gamepad's button, named as on the one connected ("A", "Cross"); empty for none
};

class ControlMap {
public:
  using Bindings = std::vector<InputBinding>;

  // The game's own bindings. What the player chose for that name stays over them.
  void bindAction(const std::string &name, Bindings bindings) { bind(m_actions, name, std::move(bindings)); }
  void bindAxis(const std::string &name, Bindings bindings) { bind(m_axes, name, std::move(bindings)); }
  // How a Controls screen calls an action, or the two ways of an axis (toward -1, then +1)
  void setLabel(const std::string &name, const std::string &label) { m_labels[name] = {label, label}; }
  void setLabels(const std::string &name, const std::string &negative, const std::string &positive) {
    m_labels[name] = {negative, positive};
  }

  struct Control {
    Bindings game;
    Bindings now; // the player's, if there are any, else the game's
    int order = 0;
  };
  using Controls = std::map<std::string, Control, std::less<>>;
  const Controls &actions() const { return m_actions; }
  const Controls &axes() const { return m_axes; }

  // What can be chosen: the two ways of each axis that keys drive, then the actions, in the order they were bound
  std::vector<InputControl> list(SDL_GamepadType gamepad) const;
  // What to press for an action or an axis ("E", "A / D", "Left stick"); empty if that device has nothing for it
  std::string label(std::string_view name, bool forGamepad, SDL_GamepadType gamepad) const;

  // Whether `id` is one of the list's, and whether it can read this: anything for an action, a key for an axis's way
  bool has(std::string_view id) const;
  bool takes(std::string_view id, const InputBinding &input) const;
  // The player chose `input` for a control: it takes the place of the first one of its kind (key or mouse button, or
  // gamepad), the one the list shows. Whatever read it before gets the one this control had, so nothing is on two at
  // once, nor left with none when it can read the other. False if the control does not take it.
  bool choose(std::string_view id, const InputBinding &input);
  // Back to the game's own
  void reset();

  // The player's choices as a bindings file has them, and back (null: none); what cannot be read is left out
  nlohmann::json player() const;
  void setPlayer(const nlohmann::json &choices);
  // Changes with the player's choices, and with anything the list shows
  unsigned playerRevision() const { return m_playerRevision; }
  unsigned revision() const { return m_revision; }

  // Whether an action or an axis reads this
  bool reads(SDL_GamepadButton button) const;
  bool axisReads(SDL_GamepadAxis axis) const;

private:
  using Choices = std::map<std::string, Bindings, std::less<>>;
  // One control of the list: an action (way 0), or an axis toward -1 or +1
  struct Place {
    Control *control = nullptr;
    int way = 0;
  };
  Place find(std::string_view id);
  void bind(Controls &controls, const std::string &name, Bindings bindings);
  void apply(); // the choices over the game's bindings

  Controls m_actions, m_axes;
  Choices m_playerActions, m_playerAxes; // by name, kept for those the game has not bound yet
  std::map<std::string, std::array<std::string, 2>, std::less<>> m_labels;
  int m_nextOrder = 0;
  unsigned m_revision = 1, m_playerRevision = 1;
};
