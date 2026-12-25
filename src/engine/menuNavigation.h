#pragma once
// A menu used with a gamepad: the pad or the left stick moves the focus, the bottom face button presses what has it,
// the right one goes back and the right stick scrolls. What can have the focus, and how it looks then, is the
// document's: tab-index and nav in its style, and :focus-visible (docs/ui.md, "Menus with a gamepad or the keyboard").
// The keyboard needs nothing from here: RmlUi moves the focus with the arrows and Tab by itself.

#include "systems/app/inputSystem.h"
#include <SDL3/SDL_gamepad.h>
#include <utility>

namespace Rml {
class Context;
class Element;
class ElementDocument;
} // namespace Rml

class MenuNavigation {
public:
  // One frame of a menu that has the game's input. Returns whether the button to go back was pressed.
  bool update(const InputSystem &input, Rml::Context &context, Rml::ElementDocument &document, float seconds);
  // No menu has the input
  void rest();

private:
  enum class Direction { None, Up, Down, Left, Right };
  static const std::pair<SDL_GamepadButton, Direction> kPad[4];
  static Direction directionPressed(const InputSystem &input); // on the pad, this frame
  static Direction directionHeld(const InputSystem &input);    // on the pad or the stick
  void move(Rml::Context &context, Rml::ElementDocument &document, Direction direction);
  static void scroll(const InputSystem &input, Rml::ElementDocument &document, float seconds);

  Rml::ElementDocument *m_document = nullptr; // the one of the last frame; only compared
  bool m_updated = false;                     // its data was read since it was shown: what is hidden is known
  bool m_gamepad = false;                     // the gamepad was what was used last
  Direction m_held = Direction::None;
  float m_repeatIn = 0.0f; // seconds until a direction held moves again
};
