#include "engine/menuNavigation.h"

#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
constexpr float kFirstRepeat = 0.4f; // seconds a direction is held before it repeats
constexpr float kRepeat = 0.1f;
constexpr float kStickPushed = 0.5f;
constexpr float kScrollSpeed = 900.0f; // dp per second, with the stick at its end
constexpr float kSliderSteps = 20.0f;  // presses from one end of a slider to the other, at most

// What has the focus and still can: null when it is the document itself, or something hidden since
Rml::Element *focused(Rml::ElementDocument &document) {
  Rml::Element *leaf = document.GetFocusLeafNode();
  const bool usable = leaf && leaf != &document && leaf->IsVisible(true) &&
                      leaf->GetComputedValues().focus() != Rml::Style::Focus::None &&
                      leaf->GetComputedValues().tab_index() == Rml::Style::TabIndex::Auto;
  return usable ? leaf : nullptr;
}

// The element with the autofocus attribute, else the first one
void focusFirst(Rml::ElementDocument &document) {
  Rml::Element *const first = document.FindNextTabElement(&document, true);
  Rml::Element *chosen = first;
  for (Rml::Element *element = first; element && element != &document;) {
    if (element->HasAttribute("autofocus")) {
      chosen = element;
      break;
    }
    element = document.FindNextTabElement(element, true, false);
  }
  if (!chosen || chosen == &document)
    return;
  chosen->Focus(true);
  chosen->ScrollIntoView(Rml::ScrollAlignment::Nearest);
}

bool canScroll(const Rml::Element &element) {
  const auto overflow = element.GetComputedValues().overflow_y();
  return (overflow == Rml::Style::Overflow::Auto || overflow == Rml::Style::Overflow::Scroll) &&
         const_cast<Rml::Element &>(element).GetScrollHeight() > const_cast<Rml::Element &>(element).GetClientHeight();
}

// The first that scrolls inside `element`, itself included
Rml::Element *scrollerIn(Rml::Element &element) {
  if (!element.IsVisible())
    return nullptr;
  if (canScroll(element))
    return &element;
  for (int i = 0; i < element.GetNumChildren(); ++i)
    if (Rml::Element *found = scrollerIn(*element.GetChild(i)))
      return found;
  return nullptr;
}

// The nearest that scrolls, from `element` up
Rml::Element *scrollerAround(Rml::Element *element) {
  while (element && !canScroll(*element))
    element = element->GetParentNode();
  return element;
}

// The one closest to `from` going up, down, left or right (0 to 3): straight ahead first, however far
Rml::Element *nearest(Rml::ElementDocument &document, Rml::Element &from, int direction) {
  const int axis = direction < 2 ? 1 : 0; // y, or x
  const bool forward = direction % 2 == 1;
  const Rml::Vector2f start = from.GetAbsoluteOffset(Rml::BoxArea::Border);
  const Rml::Vector2f startEnd = start + from.GetBox().GetSize(Rml::BoxArea::Border);
  Rml::Element *best = nullptr;
  float bestDistance = std::numeric_limits<float>::max();
  for (Rml::Element *other = document.FindNextTabElement(&document, true); other;
       other = document.FindNextTabElement(other, true, false)) {
    if (other == &from)
      continue;
    const Rml::Vector2f place = other->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f end = place + other->GetBox().GetSize(Rml::BoxArea::Border);
    const float ahead = forward ? place[axis] - startEnd[axis] : start[axis] - end[axis];
    if (ahead < -0.5f) // layout rounds: two that touch can overlap by a little
      continue;
    const float aside = std::max({0.0f, start[1 - axis] - end[1 - axis], place[1 - axis] - startEnd[1 - axis]});
    const float distance = ahead + aside * 10000.0f;
    if (distance < bestDistance) {
      bestDistance = distance;
      best = other;
    }
  }
  return best;
}

// How many steps of its own one press moves a slider that lies that way, which can be far too fine to press for; 0 for
// anything else
int stepsOf(const Rml::Element &element, bool sideways) {
  if (element.GetTagName() != "input" || element.GetAttribute<Rml::String>("type", "") != "range" ||
      (element.GetAttribute<Rml::String>("orientation", "horizontal") != "vertical") != sideways)
    return 0;
  const float step = element.GetAttribute("step", 1.0f);
  const float range = std::abs(element.GetAttribute("max", 100.0f) - element.GetAttribute("min", 0.0f));
  if (!(step > 0.0f) || !std::isfinite(range / step))
    return 1;
  return static_cast<int>(std::clamp(std::round(range / step / kSliderSteps), 1.0f, 1000.0f));
}

// Whether the document used it, or moved the focus with it (which it does not tell)
bool press(Rml::Context &context, Rml::Input::KeyIdentifier key) {
  const Rml::Element *before = context.GetFocusElement();
  const bool unused = context.ProcessKeyDown(key, 0);
  context.ProcessKeyUp(key, 0);
  return !unused || context.GetFocusElement() != before;
}
} // namespace

const std::pair<SDL_GamepadButton, MenuNavigation::Direction> MenuNavigation::kPad[4] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, Direction::Up},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, Direction::Down},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, Direction::Left},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Direction::Right}};

MenuNavigation::Direction MenuNavigation::directionPressed(const InputSystem &input) {
  for (const auto &[button, direction] : kPad)
    if (input.wasRawGamepadButtonPressed(button))
      return direction;
  return Direction::None;
}

MenuNavigation::Direction MenuNavigation::directionHeld(const InputSystem &input) {
  for (const auto &[button, direction] : kPad)
    if (input.isRawGamepadButtonDown(button))
      return direction;
  const float x = input.getRawGamepadAxis(SDL_GAMEPAD_AXIS_LEFTX);
  const float y = input.getRawGamepadAxis(SDL_GAMEPAD_AXIS_LEFTY);
  if (std::max(std::abs(x), std::abs(y)) < kStickPushed)
    return Direction::None;
  if (std::abs(x) > std::abs(y))
    return x < 0.0f ? Direction::Left : Direction::Right;
  return y < 0.0f ? Direction::Up : Direction::Down;
}

void MenuNavigation::rest() {
  m_document = nullptr;
  m_gamepad = false;
}

bool MenuNavigation::update(const InputSystem &input, Rml::Context &context, Rml::ElementDocument &document,
                            float seconds) {
  const Direction direction = directionHeld(input);
  if (m_document != &document) {
    m_document = &document;
    m_updated = false;
    m_gamepad = false;
    // A direction held since before the menu was there (the player was walking) is not for it
    m_held = direction;
    m_repeatIn = std::numeric_limits<float>::infinity();
  }

  const bool gamepad = input.getDevice() == InputDevice::Gamepad;
  if (gamepad && !m_gamepad)
    context.ProcessMouseLeave(); // the cursor stays over something: only the focus is lit now
  if (m_gamepad && input.getDevice() == InputDevice::Mouse)
    document.Focus(); // nothing stays lit away from the cursor
  m_gamepad = gamepad;

  // The screens of a document are told apart by its data, read later in the frame it is shown
  const bool ready = std::exchange(m_updated, true);
  if (!gamepad)
    return false;
  const bool hadFocus = focused(document) != nullptr;
  if (ready && !hadFocus)
    focusFirst(document);

  // Seen going down, a button counts even if it is up again: a tap can be over within a slow frame
  const Direction pressed = directionPressed(input);
  if (pressed != Direction::None || direction != m_held) {
    m_held = direction;
    m_repeatIn = kFirstRepeat;
    if (hadFocus)
      move(context, document, pressed != Direction::None ? pressed : direction);
  } else if (direction != Direction::None) {
    m_repeatIn -= seconds;
    if (m_repeatIn <= 0.0f) { // one a frame, however long the frame was
      m_repeatIn = kRepeat;
      move(context, document, direction);
    }
  }
  scroll(input, document, seconds);
  if (hadFocus && input.wasRawGamepadButtonPressed(SDL_GAMEPAD_BUTTON_SOUTH))
    press(context, Rml::Input::KI_RETURN);
  return input.wasRawGamepadButtonPressed(SDL_GAMEPAD_BUTTON_EAST);
}

void MenuNavigation::move(Rml::Context &context, Rml::ElementDocument &document, Direction direction) {
  Rml::Element *element = focused(document);
  if (!element || direction == Direction::None)
    return;
  const int index = static_cast<int>(direction) - static_cast<int>(Direction::Up);
  constexpr Rml::Input::KeyIdentifier keys[] = {Rml::Input::KI_UP, Rml::Input::KI_DOWN, Rml::Input::KI_LEFT,
                                                Rml::Input::KI_RIGHT};
  constexpr Rml::PropertyId properties[] = {Rml::PropertyId::NavUp, Rml::PropertyId::NavDown, Rml::PropertyId::NavLeft,
                                            Rml::PropertyId::NavRight};
  const bool sideways = direction == Direction::Left || direction == Direction::Right;
  const int steps = stepsOf(*element, sideways);
  if (steps > 0) {
    for (int i = 0; i < steps; ++i)
      press(context, keys[index]);
    return;
  }

  // As the arrows do, by RmlUi: what has its own use for them (a text field, a list of choices), a destination in the
  // style, and the next one of a list that scrolls, whose place may be out of sight
  const Rml::Property *nav = element->GetLocalProperty(properties[index]);
  const bool chosen = nav && !(nav->unit == Rml::Unit::KEYWORD &&
                               static_cast<Rml::Style::Nav>(nav->Get<int>()) == Rml::Style::Nav::Auto);
  const Rml::String &tag = element->GetTagName();
  const bool usesArrows = tag == "input" || tag == "textarea" || tag == "select";
  if ((chosen || usesArrows || scrollerAround(element->GetParentNode())) && press(context, keys[index]))
    return;
  // RmlUi's search neither leaves a part that scrolls nor goes into one: this one is over the whole document
  if (Rml::Element *next = chosen ? nullptr : nearest(document, *element, index); next && next->Focus(true))
    next->ScrollIntoView(Rml::ScrollAlignment::Nearest);
}

void MenuNavigation::scroll(const InputSystem &input, Rml::ElementDocument &document, float seconds) {
  const float push = input.getRawGamepadAxis(SDL_GAMEPAD_AXIS_RIGHTY);
  if (push == 0.0f)
    return;
  Rml::Element *scroller = scrollerAround(focused(document));
  if (!scroller) // a text with nothing to focus in it
    scroller = scrollerIn(document);
  if (scroller)
    scroller->SetScrollTop(scroller->GetScrollTop() +
                           push * kScrollSpeed * document.GetContext()->GetDensityIndependentPixelRatio() * seconds);
}
