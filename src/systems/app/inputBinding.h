#pragma once
// Something an action or an axis reads: a key, a pair of keys, a mouse button, or a gamepad's button, stick or trigger;
// with its name in a bindings file, and the one a player reads on the screen.

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>
#include <optional>
#include <string>

// Values match SDL_BUTTON_LEFT/MIDDLE/RIGHT
enum class MouseButton { Left = 1, Middle = 2, Right = 3 };

// Gamepad buttons and axes use SDL's names: SDL_GAMEPAD_BUTTON_SOUTH is the bottom face button (A on Xbox, Cross on
// PlayStation), SDL_GAMEPAD_AXIS_LEFTX the left stick's x, and so on.
struct InputBinding {
  enum class Kind { Key, KeyPair, MouseButton, GamepadButton, GamepadAxis };
  Kind kind = Kind::Key;
  SDL_Scancode key = SDL_SCANCODE_UNKNOWN;         // Key; KeyPair: the one toward -1
  SDL_Scancode positiveKey = SDL_SCANCODE_UNKNOWN; // KeyPair: the one toward +1
  MouseButton mouseButton = MouseButton::Left;
  SDL_GamepadButton gamepadButton = SDL_GAMEPAD_BUTTON_INVALID;
  SDL_GamepadAxis gamepadAxis = SDL_GAMEPAD_AXIS_INVALID;
  float scale = 1.0f; // GamepadAxis: -1 turns it around (a stick's y is positive downward)

  static InputBinding keyboard(SDL_Scancode key);
  // An axis from two keys: `negative` gives -1, `positive` +1, e.g. keys(SDL_SCANCODE_A, SDL_SCANCODE_D)
  static InputBinding keys(SDL_Scancode negative, SDL_Scancode positive);
  static InputBinding mouse(MouseButton button);
  static InputBinding gamepad(SDL_GamepadButton button);
  static InputBinding gamepad(SDL_GamepadAxis axis, float scale = 1.0f);
  // From its name in a bindings file ("Space", "A/D", "mouse:left", "gamepad:south", "gamepad:-lefty"), and back;
  // nothing for a name that is none of them. A pair can have one key only: "none/D".
  static std::optional<InputBinding> parse(const std::string &name);
  std::string name() const;
  // For the player: "Space", "A / D", "Left mouse button", "Left stick up", and a gamepad's buttons as that kind of
  // gamepad calls them ("A", "Cross"). Keys are named by what the player's keyboard has on them.
  std::string label(SDL_GamepadType gamepad = SDL_GAMEPAD_TYPE_XBOXONE) const;
  // A stick whole ("Left stick"), or a trigger
  static std::string stickLabel(SDL_GamepadAxis axis);
};
