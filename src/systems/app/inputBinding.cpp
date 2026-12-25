// The bindings of actions and axes, by name and for the player to read: see inputBinding.h.

#include "systems/app/inputBinding.h"

#include <SDL3/SDL.h>
#include <utility>

InputBinding InputBinding::keyboard(SDL_Scancode key) {
  InputBinding binding;
  binding.kind = Kind::Key;
  binding.key = key;
  return binding;
}

InputBinding InputBinding::keys(SDL_Scancode negative, SDL_Scancode positive) {
  InputBinding binding;
  binding.kind = Kind::KeyPair;
  binding.key = negative;
  binding.positiveKey = positive;
  return binding;
}

InputBinding InputBinding::mouse(MouseButton button) {
  InputBinding binding;
  binding.kind = Kind::MouseButton;
  binding.mouseButton = button;
  return binding;
}

InputBinding InputBinding::gamepad(SDL_GamepadButton button) {
  InputBinding binding;
  binding.kind = Kind::GamepadButton;
  binding.gamepadButton = button;
  return binding;
}

InputBinding InputBinding::gamepad(SDL_GamepadAxis axis, float scale) {
  InputBinding binding;
  binding.kind = Kind::GamepadAxis;
  binding.gamepadAxis = axis;
  binding.scale = scale;
  return binding;
}

namespace {
constexpr const char *kNoKey = "none"; // in a pair
// The face buttons by position, the same on every brand of gamepad (SDL calls them a, b, x, y)
constexpr std::pair<const char *, SDL_GamepadButton> kFaceButtons[] = {{"south", SDL_GAMEPAD_BUTTON_SOUTH},
                                                                       {"east", SDL_GAMEPAD_BUTTON_EAST},
                                                                       {"west", SDL_GAMEPAD_BUTTON_WEST},
                                                                       {"north", SDL_GAMEPAD_BUTTON_NORTH}};
constexpr std::pair<const char *, MouseButton> kMouseNames[] = {
    {"left", MouseButton::Left}, {"middle", MouseButton::Middle}, {"right", MouseButton::Right}};
} // namespace

std::optional<InputBinding> InputBinding::parse(const std::string &name) {
  if (name.rfind("mouse:", 0) == 0) {
    for (const auto &[label, button] : kMouseNames)
      if (name.substr(6) == label)
        return mouse(button);
    return std::nullopt;
  }
  if (name.rfind("gamepad:", 0) == 0) {
    std::string input = name.substr(8);
    float scale = 1.0f;
    if (!input.empty() && input[0] == '-') {
      scale = -1.0f;
      input = input.substr(1);
    }
    for (const auto &[face, button] : kFaceButtons)
      if (input == face)
        return gamepad(button);
    if (const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(input.c_str());
        button != SDL_GAMEPAD_BUTTON_INVALID)
      return gamepad(button);
    if (const SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(input.c_str()); axis != SDL_GAMEPAD_AXIS_INVALID)
      return gamepad(axis, scale);
    return std::nullopt;
  }
  // "A/D", or one of them alone ("none/D"). A "/" can also be a key's own name.
  for (size_t slash = name.find('/'); slash != std::string::npos; slash = name.find('/', slash + 1)) {
    const std::string first = name.substr(0, slash), second = name.substr(slash + 1);
    const SDL_Scancode negative = SDL_GetScancodeFromName(first.c_str());
    const SDL_Scancode positive = SDL_GetScancodeFromName(second.c_str());
    const bool known = negative != SDL_SCANCODE_UNKNOWN || positive != SDL_SCANCODE_UNKNOWN;
    if (known && (negative != SDL_SCANCODE_UNKNOWN || first == kNoKey) &&
        (positive != SDL_SCANCODE_UNKNOWN || second == kNoKey))
      return keys(negative, positive);
  }
  const SDL_Scancode key = SDL_GetScancodeFromName(name.c_str());
  return key == SDL_SCANCODE_UNKNOWN ? std::nullopt : std::optional(keyboard(key));
}

std::string InputBinding::name() const {
  switch (kind) {
  case Kind::Key:
    return SDL_GetScancodeName(key);
  case Kind::KeyPair:
    return std::string(key == SDL_SCANCODE_UNKNOWN ? kNoKey : SDL_GetScancodeName(key)) + "/" +
           (positiveKey == SDL_SCANCODE_UNKNOWN ? kNoKey : SDL_GetScancodeName(positiveKey));
  case Kind::MouseButton:
    for (const auto &[label, button] : kMouseNames)
      if (button == mouseButton)
        return std::string("mouse:") + label;
    return "";
  case Kind::GamepadButton: {
    for (const auto &[face, button] : kFaceButtons)
      if (button == gamepadButton)
        return std::string("gamepad:") + face;
    const char *label = SDL_GetGamepadStringForButton(gamepadButton);
    return label ? std::string("gamepad:") + label : "";
  }
  case Kind::GamepadAxis: {
    const char *label = SDL_GetGamepadStringForAxis(gamepadAxis);
    return label ? std::string(scale < 0.0f ? "gamepad:-" : "gamepad:") + label : "";
  }
  }
  return "";
}

namespace {
std::string keyLabel(SDL_Scancode key) {
  const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode(key, SDL_KMOD_NONE, false));
  return name && *name ? name : SDL_GetScancodeName(key);
}

std::string buttonLabel(SDL_GamepadButton button, SDL_GamepadType gamepad) {
  switch (SDL_GetGamepadButtonLabelForType(gamepad, button)) {
  case SDL_GAMEPAD_BUTTON_LABEL_A:
    return "A";
  case SDL_GAMEPAD_BUTTON_LABEL_B:
    return "B";
  case SDL_GAMEPAD_BUTTON_LABEL_X:
    return "X";
  case SDL_GAMEPAD_BUTTON_LABEL_Y:
    return "Y";
  case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
    return "Cross";
  case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
    return "Circle";
  case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
    return "Square";
  case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
    return "Triangle";
  case SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN:
    break;
  }
  constexpr std::pair<SDL_GamepadButton, const char *> names[] = {
      {SDL_GAMEPAD_BUTTON_SOUTH, "A"},
      {SDL_GAMEPAD_BUTTON_EAST, "B"},
      {SDL_GAMEPAD_BUTTON_WEST, "X"},
      {SDL_GAMEPAD_BUTTON_NORTH, "Y"},
      {SDL_GAMEPAD_BUTTON_BACK, "Back"},
      {SDL_GAMEPAD_BUTTON_START, "Start"},
      {SDL_GAMEPAD_BUTTON_LEFT_STICK, "Left stick press"},
      {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "Right stick press"},
      {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "Left shoulder"},
      {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "Right shoulder"},
      {SDL_GAMEPAD_BUTTON_DPAD_UP, "D-pad up"},
      {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "D-pad down"},
      {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "D-pad left"},
      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "D-pad right"},
      {SDL_GAMEPAD_BUTTON_TOUCHPAD, "Touchpad"},
  };
  for (const auto &[known, name] : names)
    if (known == button)
      return name;
  const char *name = SDL_GetGamepadStringForButton(button); // a paddle: "paddle1"
  return name ? name : "";
}
} // namespace

std::string InputBinding::stickLabel(SDL_GamepadAxis axis) {
  switch (axis) {
  case SDL_GAMEPAD_AXIS_LEFTX:
  case SDL_GAMEPAD_AXIS_LEFTY:
    return "Left stick";
  case SDL_GAMEPAD_AXIS_RIGHTX:
  case SDL_GAMEPAD_AXIS_RIGHTY:
    return "Right stick";
  case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
    return "Left trigger";
  case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
    return "Right trigger";
  default:
    return "";
  }
}

std::string InputBinding::label(SDL_GamepadType gamepad) const {
  switch (kind) {
  case Kind::Key:
    return key == SDL_SCANCODE_UNKNOWN ? "" : keyLabel(key);
  case Kind::KeyPair:
    if (key == SDL_SCANCODE_UNKNOWN || positiveKey == SDL_SCANCODE_UNKNOWN) {
      const SDL_Scancode only = key == SDL_SCANCODE_UNKNOWN ? positiveKey : key;
      return only == SDL_SCANCODE_UNKNOWN ? "" : keyLabel(only);
    }
    return keyLabel(key) + " / " + keyLabel(positiveKey);
  case Kind::MouseButton:
    return mouseButton == ::MouseButton::Left    ? "Left mouse button"
           : mouseButton == ::MouseButton::Right ? "Right mouse button"
                                                 : "Middle mouse button";
  case Kind::GamepadButton:
    return buttonLabel(gamepadButton, gamepad);
  case Kind::GamepadAxis: {
    const std::string stick = stickLabel(gamepadAxis);
    if (gamepadAxis == SDL_GAMEPAD_AXIS_LEFTX || gamepadAxis == SDL_GAMEPAD_AXIS_RIGHTX)
      return stick + (scale < 0.0f ? " left" : " right");
    if (gamepadAxis == SDL_GAMEPAD_AXIS_LEFTY || gamepadAxis == SDL_GAMEPAD_AXIS_RIGHTY)
      return stick + (scale < 0.0f ? " up" : " down");
    return stick;
  }
  }
  return "";
}
