#pragma once
// Input system for handling keyboard/mouse input and mapping to actions.

#include "SDL3/SDL_scancode.h"
#include "foundation/ecs/systemManager.h"
#include "systems/app/stateSystem.h"
#include <SDL3/SDL.h>
#include <cstddef>
#include <glm/glm.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

enum class Action { MoveForward, MoveBackward, MoveLeft, MoveRight, MoveUp, MoveDown };

// Values match SDL_BUTTON_LEFT/MIDDLE/RIGHT
enum class MouseButton { Left = 1, Middle = 2, Right = 3 };

// Something an action or an axis reads. Gamepad buttons and axes use SDL's names: SDL_GAMEPAD_BUTTON_SOUTH is the
// bottom face button (A on Xbox, Cross on PlayStation), SDL_GAMEPAD_AXIS_LEFTX the left stick's x, and so on.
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
  // nothing for a name that is none of them
  static std::optional<InputBinding> parse(const std::string &name);
  std::string name() const;
};

// What the player used last
enum class InputDevice { Keyboard, Mouse, Gamepad };

class InputSystem : public BaseSystem {
public:
  InputSystem();

  void update(bool *running, SystemManager &systemManager);
  // Forgets what happened "this frame" (presses, releases, mouse motion, typed text) without reading events: for
  // frames drawn from inside the OS's move/resize loop, which must not poll, so they do not repeat the last press
  void clearFrameState();
  // True only while SDL is pumping events inside update, where the OS may run a modal loop
  bool isPolling() const { return m_polling; }

  // While blocked (a menu is open), the game sees no keys, clicks, actions or gamepad input: everything reads as
  // idle, and presses that arrive meanwhile are dropped. The engine's toggle keys (F-keys) are blocked too.
  void setGameInputBlocked(bool blocked) { m_gameInputBlocked = blocked; }
  bool isGameInputBlocked() const { return gameBlocked(); }
  // Editor camera: while the right mouse button is held in the view (not over a panel or the game UI), where the
  // editor has the camera, the mouse looks and W A S D Q E fly it. The game sees none of it: no keys, clicks or wheel,
  // as under a menu. `allowed` says whether the editor has the camera now (set each frame, before update).
  void setEditorFlyAllowed(bool allowed) { m_editorFlyAllowed = allowed; }
  // While the editor edits, the game's menus and HUD are hidden and get no events
  void setGameUIAllowed(bool allowed) { m_gameUIAllowed = allowed; }
  bool isEditorFlying() const { return m_editorFlying; }
  // Keys and wheel as they are, for the editor's camera, whatever the game is allowed to see
  bool isRawKeyDown(SDL_Scancode key) const {
    return key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT && m_keys[key];
  }
  float getFlyWheel() const { return m_flyWheel; }
  // The gamepads as they are, for the menus, which keep them from the game (see MenuNavigation)
  bool isRawGamepadButtonDown(SDL_GamepadButton button) const;
  bool wasRawGamepadButtonPressed(SDL_GamepadButton button) const;
  float getRawGamepadAxis(SDL_GamepadAxis axis) const;
  // Whether an action or an axis reads this button
  bool isGamepadButtonBound(SDL_GamepadButton button) const;
  // Escape went down this frame and nothing else wanted it: not the game UI (a focused field), nor the editor's
  // panels (a text field, or a focused window). The pause menu's key.
  bool wasEscapePressed() const { return m_escapePressed; }

  // Held down now
  bool isKeyDown(SDL_Scancode key) const;
  // Went down / came up during this frame (once per press: keyboard auto-repeat does not count)
  bool wasKeyPressed(SDL_Scancode key) const;
  bool wasKeyReleased(SDL_Scancode key) const;
  // The same by SDL's key name ("Space", "Left Shift", "W"); false for a name SDL does not know
  bool isKeyDown(const std::string &keyName) const;
  bool wasKeyPressed(const std::string &keyName) const;
  bool wasKeyReleased(const std::string &keyName) const;
  bool isActionPressed(Action action) const;

  // Simulated input, for tests, demos and automation: each pushes an SDL event for the window, which the next frame
  // reads like a real one, so the game's actions, the game UI (a button under the simulated cursor is clicked) and
  // ImGui all react as to hardware. A key is named as SDL does ("Space", "Left Shift", "A"); false for a name it does
  // not know. The mouse position is in window units, like a real event's: a click lands where the last simulated
  // movement left the cursor (0, 0 before any), so move it first. A key or button held stays down until its release is
  // simulated.
  bool simulateKey(const std::string &keyName, bool down);
  void simulateMouseButton(MouseButton button, bool down);
  void simulateMouseMove(float x, float y);
  // A button ("south", "start", "dpup"...) or an axis ("leftx", "righttrigger"...) of a gamepad, named as in a bindings
  // file: 0 lets go of a button, and an axis goes from -1 to 1. From the first one on, a simulated gamepad counts as
  // connected. False for a name that is neither.
  bool simulateGamepad(const std::string &name, float value);

  // Files and folders dropped on the window from the system's file manager (Finder, Explorer), with where they landed
  // in window units; the editor takes them in the frame they land (and brings them into the project), and without it
  // they are gone the next. simulateDrop adds one to the next frame as a drop would, for tests.
  struct DroppedFile {
    std::string path;
    glm::vec2 at{0.0f};
  };
  std::vector<DroppedFile> takeDroppedFiles() { return std::exchange(m_dropped, {}); }
  void simulateDrop(const std::string &path, glm::vec2 at) { m_simulatedDrops.push_back({path, at}); }

  // Mouse, for the game: clicks the game UI or the editor handled are left out
  bool isMouseButtonDown(MouseButton button) const;
  bool wasMouseButtonPressed(MouseButton button) const;
  bool wasMouseButtonReleased(MouseButton button) const;
  // Cursor position in window pixels (top-left origin); wheel movement this frame (positive is away from the user)
  // In window units, from the game view's top-left corner (the editor's Game panel; the window's when it is not docked)
  glm::vec2 getMousePosition() const { return m_mousePosition - m_viewOrigin; }
  // Where the game view starts in the window (units), and whether the mouse is over it, for the editor's docked layout:
  // the panels keep the mouse unless it is over the view (or a press that began there is still held). Set each frame.
  // `viewFocused`: the view is the focused window, which is not a panel taking the keyboard (Escape stays the game's).
  void setView(const glm::vec2 &origin, bool mouseOverView, bool viewFocused) {
    m_viewOrigin = origin;
    m_mouseOverView = mouseOverView;
    m_viewFocused = viewFocused;
  }
  float getMouseWheel() const { return m_mouseWheel; }

  float getMouseXOffset() const;
  float getMouseYOffset() const;
  // How far the mouse moved this frame, in pixels (x right, y down): for mouse-look, with the mouse captured
  // (GameInput::setMouseCaptured) so it never reaches the window's edge. Zero while a menu has the input.
  glm::vec2 getMouseDelta() const;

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
  float getAxis(std::string_view name) const; // the strongest of its bindings
  // Bindings from a JSON file, so players or designers can change them without a build:
  //   { "actions": { "jump": ["Space", "gamepad:south"], "fire": ["mouse:left", "gamepad:righttrigger"] },
  //     "axes":    { "moveX": ["A/D", "Left/Right", "gamepad:leftx"], "moveY": ["S/W", "gamepad:-lefty"] } }
  // Keys by SDL's names ("Space", "Left Shift"), "neg/pos" pairs for axes, "gamepad:" + a button (south, east, west,
  // north for the face buttons, or SDL's names: start, leftshoulder, dpup...) or an axis (leftx, lefty, rightx,
  // righty, lefttrigger, righttrigger; "-" in front turns it around), "mouse:left|middle|right". False if the file
  // cannot be read.
  bool loadBindings(const std::string &path);

  // Gamepads, connected or not at any time; with several, their buttons and sticks add up
  int getGamepadCount() const { return static_cast<int>(m_gamepads.size()); }
  // What the player used last: a key, the mouse (a click or a movement) or a gamepad (a button, or a stick or a
  // trigger past half way). A menu may have had it. The keyboard until something is used.
  InputDevice getDevice() const { return m_device; }
  bool isGamepadButtonDown(SDL_GamepadButton button) const;
  bool wasGamepadButtonPressed(SDL_GamepadButton button) const;
  float getGamepadAxis(SDL_GamepadAxis axis) const; // -1 to 1 (triggers 0 to 1), past the dead zone
  void setGamepadDeadZone(float deadZone) { m_deadZone = deadZone; }

  // Rumble on every connected gamepad that can: `low` is the big motor (a deep rumble), `high` the small one (a buzz),
  // each 0 to 1, for `seconds` of real time (a pause does not hold it). A new call replaces the one running; 0 for
  // both, or no seconds, stops it. Returns whether any gamepad took it (false with none, or none that can rumble).
  bool rumble(float low, float high, float seconds);
  void stopRumble() { rumble(0.0f, 0.0f, 0.0f); }

  // Text entry (a name for the high-score table): while it is on, typed characters go to the text below instead of
  // the game, and the keys that typing uses stop being game input: keys, actions and the movement keys read as idle,
  // so W does not walk while a name is typed. Still readable are Backspace, Delete, Enter, Escape, Tab, the arrows,
  // Home, End and the F keys. A menu or a game UI field that has the keyboard gets the typing instead.
  // start clears the text (or starts it from `initial`); `maxLength` counts characters, 0 for no limit.
  void startTextInput(const std::string &initial = "", size_t maxLength = 0);
  void stopTextInput();
  bool isTextInputActive() const { return m_textInputWanted; }
  // The text so far: what was typed, with Backspace applied; kept readable after stopTextInput until the next start
  const std::string &getText() const { return m_text; }
  void setText(const std::string &text) { m_text = text; }
  // What was typed this frame alone (UTF-8), for games that keep their own buffer
  const std::string &getTypedText() const { return m_typedText; }

  void setKeyBind(Action action, SDL_Scancode keyCode);
  void bindToggleKey(SDL_Scancode key, Toggle toggle);

private:
  SDL_Window *m_window = nullptr;
  bool m_textInputWanted = false;
  bool m_textInputApplied = false; // what SDL was last told
  size_t m_textMaxLength = 0;
  std::string m_text;
  std::string m_typedText; // this frame
  void typeText(const char *utf8);
  void eraseLastCharacter();

  bool m_gameInputBlocked = false;
  bool m_editorFlyAllowed = false;
  bool m_gameUIAllowed = true;
  bool m_editorFlying = false; // the right button is held for the editor camera
  float m_flyWheel = 0.0f;     // this frame
  glm::vec2 m_flyCursor{0.0f}; // where the button went down, in window units: the cursor comes back there
  void stopEditorFlight();
  // What the game may not read: a menu has the input, or the editor's camera does
  bool gameBlocked() const { return m_gameInputBlocked || m_editorFlying; }
  bool m_escapePressed = false; // this frame
  bool m_keys[SDL_SCANCODE_COUNT]{false};
  // F1 to F12 as they really are, whatever has the keyboard (see processToggleKeys)
  bool m_debugKeys[SDL_SCANCODE_COUNT]{false};
  static bool isDebugKey(SDL_Scancode key) { return key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12; }
  bool m_pressed[SDL_SCANCODE_COUNT]{false};  // this frame
  bool m_released[SDL_SCANCODE_COUNT]{false}; // this frame

  static constexpr int kMouseButtons = 6; // indexed by SDL button number (1-5)
  bool m_mouseDown[kMouseButtons]{false};
  bool m_mousePressed[kMouseButtons]{false};
  bool m_mouseReleased[kMouseButtons]{false};
  glm::vec2 m_mousePosition{0.0f};
  glm::vec2 m_simulatedMouse{0.0f}; // where the last simulated movement put the cursor
  std::vector<DroppedFile> m_dropped;
  std::vector<DroppedFile> m_simulatedDrops;
  bool m_simulatedMouseMoved = false; // a simulated movement happened: simulated presses land there
  glm::vec2 m_viewOrigin{0.0f};
  bool m_mouseOverView = false;
  bool m_viewFocused = false;
  float m_mouseWheel = 0.0f;

  float m_mouseXOffset = 0.0f;
  float m_mouseYOffset = 0.0f;

  std::unordered_map<Action, SDL_Scancode> m_keyBinds;
  void setDefaultKeyBinds();
  void setDefaultToggleKeyBinds();

  std::unordered_map<SDL_Scancode, Toggle> m_toggleKeyBinds;
  // The defaults the game has not taken for itself: off with the developer's tools (developerTools.h)
  std::unordered_set<SDL_Scancode> m_developerKeys;
  std::unordered_map<SDL_Scancode, bool> m_prevKeyState;

  void releaseKeys(); // as if every key held were let go
  void processToggleKeys(SystemManager &systemManager);

  struct GamepadState {
    SDL_Gamepad *gamepad = nullptr;
    bool buttons[SDL_GAMEPAD_BUTTON_COUNT]{false}; // for the game: without what a menu took
    bool held[SDL_GAMEPAD_BUTTON_COUNT]{false};    // as they are
    float axes[SDL_GAMEPAD_AXIS_COUNT]{0.0f};
  };
  std::map<SDL_JoystickID, GamepadState> m_gamepads;
  bool m_gamepadPressed[SDL_GAMEPAD_BUTTON_COUNT]{false};    // this frame, on any gamepad
  bool m_rawGamepadPressed[SDL_GAMEPAD_BUTTON_COUNT]{false}; // the same, a menu's too
  InputDevice m_device = InputDevice::Keyboard;
  float m_mouseMoved = 0.0f; // how far the movement going on went, in pixels
  uint64_t m_lastMotion = 0; // nanoseconds
  void noteDevice(const SDL_Event &event);
  float m_deadZone = 0.2f;
  void openGamepad(SDL_JoystickID id);

  std::map<std::string, std::vector<InputBinding>, std::less<>> m_actions;
  std::map<std::string, std::vector<InputBinding>, std::less<>> m_axes;
  // Each action's state this frame and the last, for pressed / released
  std::map<std::string, std::pair<bool, bool>, std::less<>> m_actionStates;
  bool m_polling = false;
  bool readAction(const std::vector<InputBinding> &bindings) const;
  float readBinding(const InputBinding &binding) const;
};
