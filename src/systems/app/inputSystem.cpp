
// Input system implementation for handling keyboard and mouse input, including action mapping and toggle states.

#include "systems/app/inputSystem.h"
#include "foundation/config.h"
#include "foundation/developerTools.h"
#include "imgui/imgui.h"
#include "imgui/imgui_impl_sdl3.h"
#include "imgui/imgui_internal.h"
#include "systems/app/stateSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/ui/gameUISystem.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

InputSystem::InputSystem() {
  setDefaultKeyBinds();
  setDefaultToggleKeyBinds();
}

void InputSystem::setDefaultKeyBinds() {
  m_keyBinds = {
      {Action::MoveForward, SDL_SCANCODE_W}, {Action::MoveBackward, SDL_SCANCODE_S}, {Action::MoveLeft, SDL_SCANCODE_A},
      {Action::MoveRight, SDL_SCANCODE_D},   {Action::MoveUp, SDL_SCANCODE_Q},       {Action::MoveDown, SDL_SCANCODE_E},
  };
}

void InputSystem::setDefaultToggleKeyBinds() {
  for (int i = 0; i < EngineConfig::DEFAULT_TOGGLE_KEYBINDS_COUNT; ++i) {
    const auto &[key, toggle] = EngineConfig::DEFAULT_TOGGLE_KEYBINDS[i];
    m_toggleKeyBinds[key] = toggle;
    m_prevKeyState[key] = false;
    m_developerKeys.insert(key);
  }
}

namespace {
// The keys of text entry that make no characters, and the F keys (the engine's own toggles)
bool isEditingKey(SDL_Scancode key) {
  switch (key) {
  case SDL_SCANCODE_BACKSPACE:
  case SDL_SCANCODE_DELETE:
  case SDL_SCANCODE_RETURN:
  case SDL_SCANCODE_KP_ENTER:
  case SDL_SCANCODE_ESCAPE:
  case SDL_SCANCODE_TAB:
  case SDL_SCANCODE_LEFT:
  case SDL_SCANCODE_RIGHT:
  case SDL_SCANCODE_UP:
  case SDL_SCANCODE_DOWN:
  case SDL_SCANCODE_HOME:
  case SDL_SCANCODE_END:
    return true;
  default:
    return key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12;
  }
}

size_t characterCount(const std::string &utf8) {
  size_t count = 0;
  for (unsigned char c : utf8)
    if ((c & 0xC0) != 0x80) // not a continuation byte
      ++count;
  return count;
}
} // namespace

void InputSystem::clearFrameState() {
  m_mouseXOffset = 0.0f;
  m_mouseYOffset = 0.0f;
  m_mouseWheel = 0.0f;
  m_flyWheel = 0.0f;
  std::fill(std::begin(m_pressed), std::end(m_pressed), false);
  std::fill(std::begin(m_released), std::end(m_released), false);
  std::fill(std::begin(m_mousePressed), std::end(m_mousePressed), false);
  std::fill(std::begin(m_mouseReleased), std::end(m_mouseReleased), false);
  std::fill(std::begin(m_gamepadPressed), std::end(m_gamepadPressed), false);
  std::fill(std::begin(m_rawGamepadPressed), std::end(m_rawGamepadPressed), false);
  m_escapePressed = false;
  m_typedText.clear();
  for (auto &[name, state] : m_actionStates)
    state.second = state.first; // an action's press or release is an edge too
}

void InputSystem::update(bool *running, SystemManager &systemManager) {
  auto &windowSystem = systemManager.getSystem<WindowSystem>();
  auto &renderer = systemManager.getSystem<RenderSystem>().getRenderer();
  auto &gameUI = systemManager.getSystem<GameUISystem>();
  const auto &state = systemManager.getSystem<StateSystem>();

  clearFrameState();
  // A drop counts in the frame it lands (the editor takes it then); simulated ones join the frame after they were made
  m_dropped = std::exchange(m_simulatedDrops, {});
  // Text input is SDL's own switch, and something else (a game UI text field) may turn it off: asked again each frame
  // while the game wants it, at no cost otherwise
  m_window = windowSystem.getWindow();
  if (!m_editorFlyAllowed)
    stopEditorFlight(); // the editor lost the camera (Play, F2) with the button still down
  if (m_textInputWanted != m_textInputApplied) {
    m_textInputApplied = m_textInputWanted;
    if (m_textInputWanted)
      SDL_StartTextInput(m_window);
    else
      SDL_StopTextInput(m_window);
  } else if (m_textInputWanted && !SDL_TextInputActive(m_window)) {
    SDL_StartTextInput(m_window);
  }

  SDL_Event event;
  // Only the pump is marked: on Windows and macOS it can sit in the OS's move/resize loop, and the engine draws frames
  // from there. Handling an event is not such a place.
  auto poll = [&]() {
    m_polling = true;
    const bool got = SDL_PollEvent(&event);
    m_polling = false;
    return got;
  };
  while (poll()) {
    noteDevice(event);
    if (takeForRebind(event))
      continue;
    // While the editor's camera flies the mouse only turns it: the cursor stays where the button went down, for the
    // panels too, which would light up as it went by
    if (m_editorFlying && event.type == SDL_EVENT_MOUSE_MOTION) {
      m_mouseXOffset += event.motion.xrel;
      m_mouseYOffset += event.motion.yrel;
      continue;
    }
    ImGui_ImplSDL3_ProcessEvent(&event);

    // The game UI gets what the debug panels do not want; with the cursor locked, the mouse belongs to the camera
    const ImGuiIO &io = ImGui::GetIO();
    const bool panelsHaveMouse = io.WantCaptureMouse && !m_mouseOverView; // the view is an ImGui window too
    bool mouseAllowed = !state.isToggled(Toggle::CursorLock) && !panelsHaveMouse;
    // Hidden, it still hears releases, so nothing held when the game stopped stays pressed
    const bool forGameUI = m_gameUIAllowed || event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_KEY_UP;
    bool usedByUI = gameUI.processEvent(event, mouseAllowed && forGameUI, !io.WantCaptureKeyboard && forGameUI);
    // Escape belongs to the panels while one of them is focused (closing a popup, leaving a field), and to the game UI
    // when it used the key; otherwise it is the pause menu's. Seen before the block below, so it can close the menu.
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE && !event.key.repeat &&
        !usedByUI && !io.WantCaptureKeyboard &&
        !(state.isToggled(Toggle::ShowUI) && GImGui->NavWindow && !m_viewFocused))
      m_escapePressed = true;
    // A menu takes everything: the game gets no key presses or clicks (releases still count, so nothing sticks down)
    usedByUI = usedByUI || m_gameInputBlocked;
    // The right button for the editor's camera: taken when it goes down over the view, kept until it comes up
    const bool takesFlyButton =
        m_editorFlyAllowed && !usedByUI && !panelsHaveMouse && !m_editorFlying && !state.isToggled(Toggle::CursorLock);
    // The game gets clicks whether the cursor is locked or not (a locked cursor is how a shooter aims and fires),
    // except those the game UI or the editor's panels took
    const bool mouseForGame = !usedByUI && !panelsHaveMouse;

    switch (event.type) {
    case SDL_EVENT_QUIT:
      *running = false;
      break;

    case SDL_EVENT_KEY_DOWN:
      // The debug keys (F1 to F12: the editor, stats, the UI debugger...) work with a menu open or a text field
      // focused too: they are the developer's, not the game's
      if (isDebugKey(event.key.scancode))
        m_debugKeys[event.key.scancode] = true;
      // Cmd (the Windows key) starts system shortcuts, like the screenshot one, which can take the release of the keys
      // held: they are let go here, and those pressed with it are the system's
      if (event.key.scancode == SDL_SCANCODE_LGUI || event.key.scancode == SDL_SCANCODE_RGUI) {
        if (!event.key.repeat)
          releaseKeys();
      } else if ((event.key.mod & SDL_KMOD_GUI) != 0) {
        break;
      }
      // A key the UI used (typing in a field, Enter on a button) is not a game key press, nor is the editor's undo and
      // redo (Ctrl+Z, Ctrl+Y) and edit keys (Ctrl+D, Ctrl+C, Ctrl+V, Delete). Releases always count.
      if (!usedByUI) {
        const SDL_Scancode key = event.key.scancode;
        if (m_textInputWanted) {
          // Typing: Backspace edits the text (auto-repeat too); the other keys that make characters are not the game's
          if (key == SDL_SCANCODE_BACKSPACE)
            eraseLastCharacter();
          if (!isEditingKey(key))
            break;
        }
        if (state.isToggled(Toggle::ShowUI) &&
            ((io.KeyCtrl && (key == SDL_SCANCODE_Z || key == SDL_SCANCODE_Y || key == SDL_SCANCODE_D ||
                             key == SDL_SCANCODE_C || key == SDL_SCANCODE_V)) ||
             key == SDL_SCANCODE_DELETE || key == SDL_SCANCODE_BACKSPACE ||
             key == SDL_SCANCODE_TAB ||                   // Tab hides panels
             (io.KeyShift && key == SDL_SCANCODE_SPACE))) // Shift+Space maximizes the view
          break;
        m_pressed[key] = m_pressed[key] || (!event.key.repeat && !m_keys[key] && !m_editorFlying);
        m_keys[key] = true;
      }
      break;

    case SDL_EVENT_TEXT_INPUT:
      if (m_textInputWanted && !usedByUI && !io.WantTextInput)
        typeText(event.text.text);
      break;

    case SDL_EVENT_KEY_UP:
      if (isDebugKey(event.key.scancode))
        m_debugKeys[event.key.scancode] = false;
      m_released[event.key.scancode] = m_released[event.key.scancode] || m_keys[event.key.scancode];
      m_keys[event.key.scancode] = false;
      break;

    case SDL_EVENT_MOUSE_MOTION:
      m_mouseXOffset += event.motion.xrel;
      m_mouseYOffset += event.motion.yrel;
      m_mousePosition = {event.motion.x, event.motion.y};
      break;

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (event.button.button == SDL_BUTTON_RIGHT && takesFlyButton) {
        m_editorFlying = true;
        m_flyCursor = {event.button.x, event.button.y};
        break;
      }
      if (mouseForGame && !m_editorFlying && event.button.button < kMouseButtons) {
        m_mousePressed[event.button.button] = true;
        m_mouseDown[event.button.button] = true;
      }
      break;

    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_RIGHT && m_editorFlying) {
        stopEditorFlight();
        break;
      }
      if (event.button.button < kMouseButtons) {
        m_mouseReleased[event.button.button] = m_mouseReleased[event.button.button] || m_mouseDown[event.button.button];
        m_mouseDown[event.button.button] = false;
      }
      break;

    case SDL_EVENT_MOUSE_WHEEL:
      if (m_editorFlying)
        m_flyWheel += event.wheel.y;
      else if (mouseForGame)
        m_mouseWheel += event.wheel.y;
      break;

    // Gamepads: the ones already plugged in also arrive as "added" at start-up
    case SDL_EVENT_GAMEPAD_ADDED:
      openGamepad(event.gdevice.which);
      break;
    case SDL_EVENT_GAMEPAD_REMOVED: {
      auto it = m_gamepads.find(event.gdevice.which);
      if (it != m_gamepads.end()) {
        SDL_CloseGamepad(it->second.gamepad);
        m_gamepads.erase(it);
        releaseTakenAxis();
        ++m_labelsRevision;
        LOG_I("[Input] Gamepad disconnected (%d left)", getGamepadCount());
      }
      break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
      auto it = m_gamepads.find(event.gbutton.which);
      const int button = event.gbutton.button;
      if (it != m_gamepads.end() && button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT) {
        const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        if (down && !isRawGamepadButtonDown(static_cast<SDL_GamepadButton>(button)))
          m_rawGamepadPressed[button] = true;
        it->second.held[button] = down;
        if (down && m_gameInputBlocked)
          break;
        if (down && !isGamepadButtonDown(static_cast<SDL_GamepadButton>(button)))
          m_gamepadPressed[button] = true;
        it->second.buttons[button] = down;
      }
      break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
      auto it = m_gamepads.find(event.gaxis.which);
      const int axis = event.gaxis.axis;
      if (it != m_gamepads.end() && axis >= 0 && axis < SDL_GAMEPAD_AXIS_COUNT)
        it->second.axes[axis] = std::clamp(static_cast<float>(event.gaxis.value) / 32767.0f, -1.0f, 1.0f);
      releaseTakenAxis();
      break;
    }

    case SDL_EVENT_KEYMAP_CHANGED:
      ++m_labelsRevision;
      break;

    case SDL_EVENT_DROP_FILE:
      if (event.drop.data)
        m_dropped.push_back({event.drop.data, glm::vec2(event.drop.x, event.drop.y)});
      break;

    // In pixels: the window's size in units is not the framebuffer's on a high density display
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
      windowSystem.onResize(renderer);
      break;

    default:
      break;
    }
  }

  processToggleKeys(systemManager);

  // Actions now and a frame ago, for pressed and released
  for (const auto &[name, control] : m_controls.actions()) {
    auto &held = m_actionStates[name];
    held.second = held.first;
    held.first = readAction(control.now);
  }
}

// The mouse reports a pixel or two when the window opens under it, or the desk is touched: that is not using it, and a
// slow movement is, in events as small as those
void InputSystem::noteDevice(const SDL_Event &event) {
  switch (event.type) {
  case SDL_EVENT_KEY_DOWN:
    m_device = InputDevice::Keyboard;
    break;
  case SDL_EVENT_MOUSE_MOTION:
    if (event.motion.timestamp > m_lastMotion + SDL_MS_TO_NS(500))
      m_mouseMoved = 0.0f;
    m_lastMotion = event.motion.timestamp;
    m_mouseMoved += std::abs(event.motion.xrel) + std::abs(event.motion.yrel);
    if (m_mouseMoved > 4.0f)
      m_device = InputDevice::Mouse;
    break;
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
  case SDL_EVENT_MOUSE_WHEEL:
    m_device = InputDevice::Mouse;
    break;
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    m_device = InputDevice::Gamepad;
    break;
  case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    if (std::abs(static_cast<int>(event.gaxis.value)) > 16384)
      m_device = InputDevice::Gamepad;
    break;
  default:
    break;
  }
}

void InputSystem::stopEditorFlight() {
  if (!m_editorFlying)
    return;
  m_editorFlying = false;
  // The mouse is still held (relative mode, see CameraSystem::update): this moves nothing yet, but says where the
  // cursor comes back when it is let go. SDL would put it where the movement added up to. Not without the focus: the
  // cursor is another program's then.
  if (SDL_GetWindowRelativeMouseMode(m_window) && SDL_GetKeyboardFocus() == m_window)
    SDL_WarpMouseInWindow(m_window, m_flyCursor.x, m_flyCursor.y);
}

void InputSystem::typeText(const char *utf8) {
  for (const char *c = utf8; *c;) {
    // One character at a time, so the limit never cuts one in half
    const char *next = c + 1;
    while ((static_cast<unsigned char>(*next) & 0xC0) == 0x80)
      ++next;
    if (m_textMaxLength == 0 || characterCount(m_text) < m_textMaxLength) {
      m_text.append(c, next);
      m_typedText.append(c, next);
    }
    c = next;
  }
}

void InputSystem::eraseLastCharacter() {
  if (m_text.empty())
    return;
  size_t last = m_text.size() - 1;
  while (last > 0 && (static_cast<unsigned char>(m_text[last]) & 0xC0) == 0x80)
    --last;
  m_text.erase(last);
}

void InputSystem::startTextInput(const std::string &initial, size_t maxLength) {
  m_text = initial;
  m_textMaxLength = maxLength;
  m_textInputWanted = true;
  // What is held now was not typed: the game stops seeing it until it is let go
  std::fill(std::begin(m_keys), std::end(m_keys), false);
}

void InputSystem::stopTextInput() { m_textInputWanted = false; }

void InputSystem::releaseKeys() {
  for (int key = 0; key < SDL_SCANCODE_COUNT; ++key) {
    m_released[key] = m_released[key] || m_keys[key];
    m_keys[key] = false;
  }
}

bool InputSystem::rumble(float low, float high, float seconds) {
  auto strength = [](float value) { return static_cast<Uint16>(std::clamp(value, 0.0f, 1.0f) * 65535.0f); };
  const Uint32 milliseconds = seconds > 0.0f ? static_cast<Uint32>(std::min(seconds, 1000.0f) * 1000.0f) : 0;
  bool any = false;
  for (const auto &[id, state] : m_gamepads)
    if (state.gamepad && SDL_RumbleGamepad(state.gamepad, strength(low), strength(high), milliseconds))
      any = true;
  return any;
}

void InputSystem::openGamepad(SDL_JoystickID id) {
  if (m_gamepads.count(id))
    return;
  SDL_Gamepad *gamepad = SDL_OpenGamepad(id);
  if (!gamepad) {
    LOG_W("[Input] Could not open gamepad %u: %s", static_cast<unsigned>(id), SDL_GetError());
    return;
  }
  m_gamepads[id].gamepad = gamepad;
  ++m_labelsRevision;
  const char *name = SDL_GetGamepadName(gamepad);
  LOG_I("[Input] Gamepad connected: %s", name ? name : "unnamed");
}

// --- Actions and axes -------------------------------------------------------------------------------------------

void InputSystem::bindAction(const std::string &name, std::vector<InputBinding> bindings) {
  m_controls.bindAction(name, std::move(bindings));
  m_actionStates[name] = {false, false};
}

void InputSystem::bindAxis(const std::string &name, std::vector<InputBinding> bindings) {
  m_controls.bindAxis(name, std::move(bindings));
}

float InputSystem::readBinding(const InputBinding &binding) const {
  if (gameBlocked())
    return 0.0f;
  auto valid = [](SDL_Scancode key) { return key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT; };
  switch (binding.kind) {
  case InputBinding::Kind::Key:
    return valid(binding.key) && m_keys[binding.key] ? 1.0f : 0.0f;
  case InputBinding::Kind::KeyPair:
    return (valid(binding.positiveKey) && m_keys[binding.positiveKey] ? 1.0f : 0.0f) -
           (valid(binding.key) && m_keys[binding.key] ? 1.0f : 0.0f);
  case InputBinding::Kind::MouseButton:
    return isMouseButtonDown(binding.mouseButton) ? 1.0f : 0.0f;
  case InputBinding::Kind::GamepadButton:
    return isGamepadButtonDown(binding.gamepadButton) ? 1.0f : 0.0f;
  case InputBinding::Kind::GamepadAxis:
    return getGamepadAxis(binding.gamepadAxis) * binding.scale;
  }
  return 0.0f;
}

bool InputSystem::readAction(const std::vector<InputBinding> &bindings) const {
  for (const InputBinding &binding : bindings) {
    const float value = readBinding(binding);
    if (binding.kind == InputBinding::Kind::GamepadAxis ? value > 0.5f : value != 0.0f)
      return true;
  }
  return false;
}

bool InputSystem::isActionDown(std::string_view name) const {
  auto it = m_actionStates.find(name);
  return it != m_actionStates.end() && it->second.first;
}

bool InputSystem::wasActionPressed(std::string_view name) const {
  auto it = m_actionStates.find(name);
  return it != m_actionStates.end() && it->second.first && !it->second.second;
}

bool InputSystem::wasActionReleased(std::string_view name) const {
  auto it = m_actionStates.find(name);
  return it != m_actionStates.end() && !it->second.first && it->second.second;
}

float InputSystem::getAxis(std::string_view name) const {
  const auto it = m_controls.axes().find(name);
  if (it == m_controls.axes().end())
    return 0.0f;
  float strongest = 0.0f;
  for (const InputBinding &binding : it->second.now) {
    const float value = readBinding(binding);
    if (std::abs(value) > std::abs(strongest))
      strongest = value;
  }
  return std::clamp(strongest, -1.0f, 1.0f);
}

bool InputSystem::isGamepadButtonDown(SDL_GamepadButton button) const {
  if (gameBlocked() || button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT)
    return false;
  for (const auto &[id, state] : m_gamepads)
    if (state.buttons[button])
      return true;
  return false;
}

bool InputSystem::wasGamepadButtonPressed(SDL_GamepadButton button) const {
  return button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT && m_gamepadPressed[button];
}

bool InputSystem::isRawGamepadButtonDown(SDL_GamepadButton button) const {
  if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT)
    return false;
  return std::any_of(m_gamepads.begin(), m_gamepads.end(),
                     [button](const auto &entry) { return entry.second.held[button]; });
}

bool InputSystem::wasRawGamepadButtonPressed(SDL_GamepadButton button) const {
  return button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT && m_rawGamepadPressed[button];
}

float InputSystem::getGamepadAxis(SDL_GamepadAxis axis) const { return gameBlocked() ? 0.0f : getRawGamepadAxis(axis); }

float InputSystem::getRawGamepadAxis(SDL_GamepadAxis axis) const {
  if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT)
    return 0.0f;
  float strongest = 0.0f;
  if (m_takenAxis == axis) // chosen in a Controls screen, and still pushed
    return 0.0f;
  for (const auto &[id, state] : m_gamepads)
    if (std::abs(state.axes[axis]) > std::abs(strongest))
      strongest = state.axes[axis];
  // Sticks rest a little off center: nothing inside the dead zone, the rest stretched back to the full range
  const float magnitude = std::abs(strongest);
  if (magnitude <= m_deadZone)
    return 0.0f;
  return std::copysign((magnitude - m_deadZone) / (1.0f - m_deadZone), strongest);
}

bool InputSystem::loadBindings(const std::string &path) {
  const std::string resolved = EngineConfig::resolveAsset(path);
  std::ifstream file(resolved);
  if (!file) {
    LOG_W("[Input] Could not open %s", resolved.c_str());
    return false;
  }
  nlohmann::ordered_json bindings; // a Controls screen lists them in the file's order
  try {
    bindings = nlohmann::ordered_json::parse(file);
  } catch (const std::exception &error) {
    LOG_W("[Input] %s is not valid JSON: %s", resolved.c_str(), error.what());
    return false;
  }

  auto read = [&](const char *section, bool axes) {
    if (!bindings.contains(section) || !bindings[section].is_object())
      return;
    for (const auto &[name, specs] : bindings[section].items()) {
      std::vector<InputBinding> list;
      for (const auto &spec : specs) {
        const auto binding = spec.is_string() ? InputBinding::parse(spec.get<std::string>()) : std::nullopt;
        if (binding)
          list.push_back(*binding);
        else
          LOG_W("[Input] %s: %s in %s is not a key, mouse button or gamepad input", resolved.c_str(),
                spec.dump().c_str(), name.c_str());
      }
      if (axes)
        bindAxis(name, std::move(list));
      else
        bindAction(name, std::move(list));
    }
  };
  read("actions", false);
  read("axes", true);
  if (bindings.contains("labels") && bindings["labels"].is_object())
    for (const auto &[name, label] : bindings["labels"].items()) {
      if (label.is_string())
        m_controls.setLabel(name, label.get<std::string>());
      else if (label.is_array() && label.size() == 2 && label[0].is_string() && label[1].is_string())
        m_controls.setLabels(name, label[0].get<std::string>(), label[1].get<std::string>());
      else
        LOG_W("[Input] %s: the label of %s is a text, or a list of two for the ways of an axis", resolved.c_str(),
              name.c_str());
    }
  return true;
}

// --- Choosing a control -------------------------------------------------------------------------------------------

bool InputSystem::rebind(const std::string &id) {
  if (!m_controls.has(id))
    return false;
  m_rebinding = id;
  m_takenAxis = SDL_GAMEPAD_AXIS_INVALID;
  // A stick or a trigger pushed already has to come back first: it was not for this
  for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis)
    m_axisRested[axis] = getRawGamepadAxis(static_cast<SDL_GamepadAxis>(axis)) == 0.0f;
  return true;
}

void InputSystem::cancelRebind() { m_rebinding.clear(); }

// The stick or trigger just chosen is the game's again once no gamepad pushes it
void InputSystem::releaseTakenAxis() {
  if (m_takenAxis != SDL_GAMEPAD_AXIS_INVALID &&
      std::none_of(m_gamepads.begin(), m_gamepads.end(),
                   [this](const auto &entry) { return std::abs(entry.second.axes[m_takenAxis]) > m_deadZone; }))
    m_takenAxis = SDL_GAMEPAD_AXIS_INVALID;
}

SDL_GamepadType InputSystem::getGamepadType() const {
  const auto real = std::find_if(m_gamepads.begin(), m_gamepads.end(),
                                 [](const auto &entry) { return entry.second.gamepad != nullptr; });
  return real == m_gamepads.end() ? SDL_GAMEPAD_TYPE_XBOXONE : SDL_GetGamepadType(real->second.gamepad);
}

// The press that was waited for, and everything pressed meanwhile, is for nobody else: not the game, nor the menu it
// was asked from, nor the editor. Releases are, so that nothing sticks down.
bool InputSystem::takeForRebind(const SDL_Event &event) {
  // The key just chosen repeats, and types, while it is held
  if (m_takenKey != SDL_SCANCODE_UNKNOWN) {
    if (event.type == SDL_EVENT_KEY_UP && event.key.scancode == m_takenKey)
      m_takenKey = SDL_SCANCODE_UNKNOWN;
    else if ((event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == m_takenKey && event.key.repeat) ||
             event.type == SDL_EVENT_TEXT_INPUT)
      return true;
    else if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == m_takenKey)
      m_takenKey = SDL_SCANCODE_UNKNOWN; // pressed again: its release was lost
  }
  if (m_rebinding.empty())
    return false;

  // What the control cannot read (a button, for an axis) gives up, like Escape: nobody is left waiting for a key that a
  // gamepad does not have
  const auto choose = [this](const InputBinding &input) {
    m_controls.choose(m_rebinding, input);
    m_rebinding.clear();
  };
  const ImGuiIO &io = ImGui::GetIO();
  switch (event.type) {
  case SDL_EVENT_KEY_DOWN: {
    const SDL_Scancode key = event.key.scancode;
    // The F keys and the system's shortcuts keep working, and a field of the editor keeps the keyboard
    if (isDebugKey(key) || io.WantTextInput || key == SDL_SCANCODE_LGUI || key == SDL_SCANCODE_RGUI ||
        (event.key.mod & SDL_KMOD_GUI) != 0)
      return false;
    if (event.key.repeat) // held since before
      return true;
    m_takenKey = key;
    if (key == SDL_SCANCODE_ESCAPE)
      cancelRebind();
    else
      choose(InputBinding::keyboard(key));
    return true;
  }
  case SDL_EVENT_TEXT_INPUT:
    return !io.WantTextInput;
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (io.WantCaptureMouse && !m_mouseOverView)
      return false; // the editor's panels
    if (event.button.button >= SDL_BUTTON_LEFT && event.button.button <= SDL_BUTTON_RIGHT)
      choose(InputBinding::mouse(static_cast<MouseButton>(event.button.button)));
    return true;
  case SDL_EVENT_MOUSE_WHEEL:
    return !io.WantCaptureMouse || m_mouseOverView;
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
    const auto button = static_cast<SDL_GamepadButton>(event.gbutton.button);
    if (button == SDL_GAMEPAD_BUTTON_START)
      cancelRebind();
    else if (button != SDL_GAMEPAD_BUTTON_GUIDE)
      choose(InputBinding::gamepad(button));
    return true;
  }
  case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
    const auto axis = static_cast<SDL_GamepadAxis>(event.gaxis.axis);
    if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT)
      return false;
    const float value = static_cast<float>(event.gaxis.value) / 32767.0f;
    if (std::abs(value) <= m_deadZone)
      m_axisRested[axis] = true;
    // A stick that moves the player or the camera goes on doing that: it is not a button too
    else if (std::abs(value) > 0.6f && m_axisRested[axis] && !m_controls.axisReads(axis)) {
      choose(InputBinding::gamepad(axis, value < 0.0f ? -1.0f : 1.0f));
      m_takenAxis = axis;
    }
    return false; // where it stands is always known
  }
  default:
    return false;
  }
}

void InputSystem::processToggleKeys(SystemManager &systemManager) {
  auto &state = systemManager.getSystem<StateSystem>();

  const bool developer = DeveloperTools::enabled();
  for (auto &[key, toggle] : m_toggleKeyBinds) {
    if (!developer && m_developerKeys.count(key))
      continue;
    bool pressed = isDebugKey(key) ? m_debugKeys[key] : m_keys[key];
    bool wasPrev = m_prevKeyState[key];

    if (pressed && !wasPrev) {
      state.flipToggle(toggle);
    }

    m_prevKeyState[key] = pressed;
  }
}

void InputSystem::bindToggleKey(SDL_Scancode key, Toggle toggle) {
  m_toggleKeyBinds[key] = toggle;
  m_prevKeyState[key] = false;
  m_developerKeys.erase(key); // the game's own
}

bool InputSystem::isKeyDown(SDL_Scancode key) const { return !gameBlocked() && m_keys[key]; }
bool InputSystem::wasKeyPressed(SDL_Scancode key) const { return m_pressed[key]; }
bool InputSystem::wasKeyReleased(SDL_Scancode key) const { return m_released[key]; }

bool InputSystem::isKeyDown(const std::string &keyName) const {
  const SDL_Scancode key = SDL_GetScancodeFromName(keyName.c_str());
  return key != SDL_SCANCODE_UNKNOWN && isKeyDown(key);
}

bool InputSystem::wasKeyPressed(const std::string &keyName) const {
  const SDL_Scancode key = SDL_GetScancodeFromName(keyName.c_str());
  return key != SDL_SCANCODE_UNKNOWN && wasKeyPressed(key);
}

bool InputSystem::wasKeyReleased(const std::string &keyName) const {
  const SDL_Scancode key = SDL_GetScancodeFromName(keyName.c_str());
  return key != SDL_SCANCODE_UNKNOWN && wasKeyReleased(key);
}

bool InputSystem::simulateKey(const std::string &keyName, bool down) {
  const SDL_Scancode scancode = SDL_GetScancodeFromName(keyName.c_str());
  if (scancode == SDL_SCANCODE_UNKNOWN || !m_window)
    return false;
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.windowID = SDL_GetWindowID(m_window);
  event.key.scancode = scancode;
  event.key.mod = SDL_GetModState();
  event.key.key = SDL_GetKeyFromScancode(scancode, event.key.mod, false); // the UI reads the key code
  event.key.down = down;
  SDL_PushEvent(&event);
  return true;
}

void InputSystem::simulateMouseButton(MouseButton button, bool down) {
  if (!m_window)
    return;
  // The UI presses where its last movement left the pointer, not at the button event's place: a real movement in
  // between (the system reporting the real pointer, or it leaving the window) would send the press elsewhere. A move
  // to the simulated cursor first keeps the press where the script put it
  if (m_simulatedMouseMoved) {
    SDL_Event move{};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.windowID = SDL_GetWindowID(m_window);
    move.motion.x = m_simulatedMouse.x;
    move.motion.y = m_simulatedMouse.y;
    SDL_PushEvent(&move);
  }
  SDL_Event event{};
  event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.windowID = SDL_GetWindowID(m_window);
  event.button.button = static_cast<Uint8>(button);
  event.button.down = down;
  event.button.clicks = 1;
  event.button.x = m_simulatedMouse.x;
  event.button.y = m_simulatedMouse.y;
  SDL_PushEvent(&event);
}

void InputSystem::simulateMouseMove(float x, float y) {
  if (!m_window)
    return;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.windowID = SDL_GetWindowID(m_window);
  event.motion.x = x;
  event.motion.y = y;
  event.motion.xrel = x - m_simulatedMouse.x;
  event.motion.yrel = y - m_simulatedMouse.y;
  m_simulatedMouse = {x, y};
  m_simulatedMouseMoved = true;
  SDL_PushEvent(&event);
}

bool InputSystem::simulateGamepad(const std::string &name, float value) {
  const auto input = InputBinding::parse("gamepad:" + name);
  if (!input)
    return false;
  constexpr SDL_JoystickID kSimulated = 0; // no real gamepad has it
  m_gamepads.try_emplace(kSimulated);
  SDL_Event event{};
  if (input->kind == InputBinding::Kind::GamepadButton) {
    const bool down = value != 0.0f;
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.which = kSimulated;
    event.gbutton.button = static_cast<Uint8>(input->gamepadButton);
    event.gbutton.down = down;
  } else {
    const float axis = std::isfinite(value) ? std::clamp(value * input->scale, -1.0f, 1.0f) : 0.0f;
    event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    event.gaxis.which = kSimulated;
    event.gaxis.axis = static_cast<Uint8>(input->gamepadAxis);
    event.gaxis.value = static_cast<Sint16>(axis * 32767.0f);
  }
  SDL_PushEvent(&event);
  return true;
}

// A button the arrays hold (a script may ask for any number: input.click(9) is no button, not a read past them)
static bool knownMouseButton(MouseButton button, int count) {
  const int index = static_cast<int>(button);
  return index >= 0 && index < count;
}

bool InputSystem::isMouseButtonDown(MouseButton button) const {
  return !gameBlocked() && knownMouseButton(button, kMouseButtons) && m_mouseDown[static_cast<int>(button)];
}
bool InputSystem::wasMouseButtonPressed(MouseButton button) const {
  return knownMouseButton(button, kMouseButtons) && m_mousePressed[static_cast<int>(button)];
}
bool InputSystem::wasMouseButtonReleased(MouseButton button) const {
  return knownMouseButton(button, kMouseButtons) && m_mouseReleased[static_cast<int>(button)];
}

bool InputSystem::isActionPressed(Action action) const {
  auto it = m_keyBinds.find(action);
  return !gameBlocked() && it != m_keyBinds.end() && m_keys[it->second];
}

void InputSystem::setKeyBind(Action action, SDL_Scancode keyCode) { m_keyBinds[action] = keyCode; }

float InputSystem::getMouseXOffset() const { return m_mouseXOffset; }
float InputSystem::getMouseYOffset() const { return m_mouseYOffset; }

glm::vec2 InputSystem::getMouseDelta() const {
  return gameBlocked() ? glm::vec2(0.0f) : glm::vec2(m_mouseXOffset, m_mouseYOffset);
}
