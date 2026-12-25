#pragma once
// The game API for input: keys, mouse, gamepads, named actions and axes, text entry. Lua's `input` table is this class
// (see scripting/lua), reached from C++ as engine.input(). While a menu is open, keys, clicks,
// actions and gamepads read as idle.

#include "systems/app/inputSystem.h"
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>
#include <cstddef>
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <vector>

class Engine;

class GameInput {
public:
  explicit GameInput(Engine &engine) : m_engine(engine) {}

  // Held down now
  bool isKeyDown(SDL_Scancode key) const;
  // Went down / came up during this frame (once per press: keyboard auto-repeat does not count)
  bool wasKeyPressed(SDL_Scancode key) const;
  bool wasKeyReleased(SDL_Scancode key) const;
  // The same by SDL's key name ("Space", "Left Shift", "W"); false for a name SDL does not know
  bool isKeyDown(const std::string &keyName) const;
  bool wasKeyPressed(const std::string &keyName) const;
  bool wasKeyReleased(const std::string &keyName) const;

  // Mouse: clicks the game UI or the editor handled are left out
  bool isMouseButtonDown(MouseButton button) const;
  bool wasMouseButtonPressed(MouseButton button) const;
  bool wasMouseButtonReleased(MouseButton button) const;
  // Cursor position in window units, from the game view's top-left corner (the editor's Game panel; the window's when
  // it is not docked)
  glm::vec2 mousePosition() const;
  // How far the mouse moved this frame, in pixels (x right, y down): for mouse-look, with the mouse captured so it
  // never reaches the window's edge. Zero while a menu has the input.
  glm::vec2 mouseDelta() const;
  float mouseWheel() const; // this frame; positive is away from the user

  // Mouse capture, for mouse-look: captured, the cursor is hidden and held in the window, and mouseDelta keeps
  // moving at the window's edge. It is the same switch as Settings' "Cursor lock" and its key (Right Alt), so the
  // editor and a person at the keyboard can still flip it; the pause menu frees the mouse while it is open and puts
  // back what the game asked for when it closes. The engine starts with it captured: a game with menus to click
  // releases it in setup. While captured the game UI and the editor get no mouse.
  void setMouseCaptured(bool captured);
  bool isMouseCaptured() const;
  // Hides or shows the cursor when it is not captured (a game that draws its own crosshair or cursor). It is shown
  // anyway while the pause menu is open and while the editor's panels are (F2), which need clicking.
  void setCursorVisible(bool visible) { m_cursorVisible = visible; }
  bool isCursorVisible() const { return m_cursorVisible; }

  // Named actions (pressed or not) and axes (-1 to 1), each read from any of its bindings, so the game asks for
  // "jump" rather than a key, and a gamepad works next to the keyboard:
  //   bindAction("jump", {InputBinding::keyboard(SDL_SCANCODE_SPACE),
  //   InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)}); bindAxis("moveX", {InputBinding::keys(SDL_SCANCODE_A,
  //   SDL_SCANCODE_D), InputBinding::gamepad(SDL_GAMEPAD_AXIS_LEFTX)});
  // Binding a name again replaces its bindings. An axis binding read as an action counts past half way (a trigger);
  // a key or button read as an axis gives 1.
  void bindAction(const std::string &name, std::vector<InputBinding> bindings);
  void bindAxis(const std::string &name, std::vector<InputBinding> bindings);
  bool isActionDown(std::string_view name) const;
  bool wasActionPressed(std::string_view name) const; // went down this frame
  bool wasActionReleased(std::string_view name) const;
  float axis(std::string_view name) const; // the strongest of its bindings
  // Bindings from a JSON file, so players or designers can change them without a build:
  //   { "actions": { "jump": ["Space", "gamepad:south"], "fire": ["mouse:left", "gamepad:righttrigger"] },
  //     "axes":    { "moveX": ["A/D", "Left/Right", "gamepad:leftx"], "moveY": ["S/W", "gamepad:-lefty"] },
  //     "labels":  { "fire": "Shoot", "moveX": ["Left", "Right"], "moveY": ["Down", "Up"] } }
  // Keys by SDL's names ("Space", "Left Shift"), "neg/pos" pairs for axes, "gamepad:" + a button (south, east, west,
  // north for the face buttons, or SDL's names: start, leftshoulder, dpup...) or an axis (leftx, lefty, rightx,
  // righty, lefttrigger, righttrigger; "-" in front turns it around), "mouse:left|middle|right". "labels" is what a
  // Controls screen calls them. False if the file cannot be read.
  bool loadBindings(const std::string &path);

  // What the player used last: a key, the mouse (a click or a movement) or a gamepad (a button, or a stick or a
  // trigger past half way), for the prompts of a HUD ("Press E" or "Press A"). The keyboard until something is used.
  InputDevice device() const;

  // The player's own keys and buttons, over the game's and kept in the save data: a Controls screen in a menu needs no
  // code (docs/ui.md), and this is what is under it.
  // controls() is what can be chosen, in the order it was bound: the two ways of each axis with keys, then the actions,
  // each with its label and what it reads now, to show.
  std::vector<InputControl> controls() const;
  // Waits for the next key, mouse button, or gamepad button, stick or trigger, and gives it to a control (its id in
  // the list), in place of the one of that device. The control that had it gets this one's. What is pressed meanwhile
  // reaches neither the game nor a menu. Escape and Start give up, and so does a button on an axis, which
  // takes keys only. False for no such control.
  bool rebind(const std::string &control);
  // The control waiting for its key; empty for none
  const std::string &rebinding() const;
  void cancelRebind();
  // Every control back to the game's own
  void resetBindings();
  // What to press for an action or an axis, on what the player used last: "E", "Left mouse button", "A / D", or "A",
  // "Cross", "Left stick" on a gamepad. Empty for a name that is not bound there. For the prompts of a HUD.
  std::string label(std::string_view name) const;

  // Gamepads, connected or not at any time; with several, their buttons and sticks add up
  int gamepadCount() const;
  bool isGamepadButtonDown(SDL_GamepadButton button) const;
  bool wasGamepadButtonPressed(SDL_GamepadButton button) const;
  float gamepadAxis(SDL_GamepadAxis axis) const; // -1 to 1 (triggers 0 to 1), past the dead zone
  void setGamepadDeadZone(float deadZone);

  // Rumble on every connected gamepad that can: `low` is the big motor (a deep rumble), `high` the small one (a buzz),
  // each 0 to 1, for `seconds` of real time (a pause does not hold it). A new call replaces the one running; 0 for
  // both, or no seconds, stops it. Returns whether any gamepad took it (false with none, or none that can rumble).
  bool rumble(float low, float high, float seconds);
  void stopRumble();

  // Text entry (a name for the high-score table): while it is on, typed characters go to the text below instead of
  // the game, and the keys that typing uses stop being game input: keys, actions and the movement keys read as idle,
  // so W does not walk while a name is typed. Still readable are Backspace, Delete, Enter, Escape, Tab, the arrows,
  // Home, End and the F keys. A menu or a game UI field that has the keyboard gets the typing instead.
  // start clears the text (or starts it from `initial`); `maxLength` counts characters, 0 for no limit.
  void startTextInput(const std::string &initial = "", size_t maxLength = 0);
  void stopTextInput();
  bool isTextInputActive() const;
  // The text so far: what was typed, with Backspace applied; kept readable after stopTextInput until the next start
  const std::string &text() const;
  void setText(const std::string &text);
  // What was typed this frame alone (UTF-8), for games that keep their own buffer
  const std::string &typedText() const;

  // A key that flips one of the engine's options (Engine::setToggle); one the engine uses is the game's from then on
  void bindToggleKey(SDL_Scancode key, Toggle toggle);

  // Simulated input, for tests, demos and automation: each pushes an SDL event for the window, which the next frame
  // reads like a real one, so the game's actions, the game UI (a button under the simulated cursor is clicked) and
  // ImGui all react as to hardware. A key is named as SDL does ("Space", "Left Shift", "A"); false for a name it does
  // not know. The mouse position is in window units, like a real event's: a click lands where the last simulated
  // movement left the cursor (0, 0 before any), so move it first. A key or button held stays down until its release is
  // simulated.
  bool simulateKey(const std::string &keyName, bool down);
  void simulateMouseButton(MouseButton button, bool down);
  void simulateMouseMove(float x, float y);
  // A button ("south", "start", "dpup"...: 0 lets go of it) or an axis ("leftx", "righttrigger"...: -1 to 1) of a
  // gamepad, by the names of a bindings file without "gamepad:". A gamepad counts as connected from the first call on.
  // False for a name that is neither.
  bool simulateGamepad(const std::string &name, float value);

private:
  friend class Engine; // reads the player's choices when the game starts, and keeps those just made
  void applySaved();
  void keepChoices();
  InputSystem &system() const;

  Engine &m_engine;
  unsigned m_kept = 0; // the choices the save data has (ControlMap::playerRevision)
  bool m_cursorVisible = true;
};
