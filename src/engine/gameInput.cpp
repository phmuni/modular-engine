// The game API for input: see gameInput.h.

#include "engine/gameInput.h"

#include "engine/engine.h"
#include "engine/menu.h"
#include "systems/scene/saveData.h"
#include <nlohmann/json.hpp>
#include <utility>

namespace {
constexpr const char *kSaveKey = "engine.controls"; // next to the player's settings
}

InputSystem &GameInput::system() const { return m_engine.getSystemManager().getSystem<InputSystem>(); }

bool GameInput::isKeyDown(SDL_Scancode key) const { return system().isKeyDown(key); }
bool GameInput::wasKeyPressed(SDL_Scancode key) const { return system().wasKeyPressed(key); }
bool GameInput::wasKeyReleased(SDL_Scancode key) const { return system().wasKeyReleased(key); }
bool GameInput::isKeyDown(const std::string &keyName) const { return system().isKeyDown(keyName); }
bool GameInput::wasKeyPressed(const std::string &keyName) const { return system().wasKeyPressed(keyName); }
bool GameInput::wasKeyReleased(const std::string &keyName) const { return system().wasKeyReleased(keyName); }

bool GameInput::isMouseButtonDown(MouseButton button) const { return system().isMouseButtonDown(button); }
bool GameInput::wasMouseButtonPressed(MouseButton button) const { return system().wasMouseButtonPressed(button); }
bool GameInput::wasMouseButtonReleased(MouseButton button) const { return system().wasMouseButtonReleased(button); }
glm::vec2 GameInput::mousePosition() const { return system().getMousePosition(); }
glm::vec2 GameInput::mouseDelta() const { return system().getMouseDelta(); }
float GameInput::mouseWheel() const { return system().getMouseWheel(); }

void GameInput::setMouseCaptured(bool captured) {
  auto &menus = m_engine.getSystemManager().getSystem<MenuSystem>();
  if (menus.showsCursor())
    menus.setCursorLockOnClose(captured); // a menu has the mouse now; the game gets what it asked for after
  else
    m_engine.setToggle(Toggle::CursorLock, captured);
}

bool GameInput::isMouseCaptured() const { return m_engine.isToggled(Toggle::CursorLock); }

void GameInput::bindAction(const std::string &name, std::vector<InputBinding> bindings) {
  system().bindAction(name, std::move(bindings));
}

void GameInput::bindAxis(const std::string &name, std::vector<InputBinding> bindings) {
  system().bindAxis(name, std::move(bindings));
}

bool GameInput::isActionDown(std::string_view name) const { return system().isActionDown(name); }
bool GameInput::wasActionPressed(std::string_view name) const { return system().wasActionPressed(name); }
bool GameInput::wasActionReleased(std::string_view name) const { return system().wasActionReleased(name); }
float GameInput::axis(std::string_view name) const { return system().getAxis(name); }
bool GameInput::loadBindings(const std::string &path) { return system().loadBindings(path); }

std::vector<InputControl> GameInput::controls() const { return system().controls().list(system().getGamepadType()); }
bool GameInput::rebind(const std::string &control) { return system().rebind(control); }
const std::string &GameInput::rebinding() const { return system().getRebinding(); }
void GameInput::cancelRebind() { system().cancelRebind(); }
void GameInput::resetBindings() { system().controls().reset(); }

std::string GameInput::label(std::string_view name) const {
  return system().controls().label(name, device() == InputDevice::Gamepad, system().getGamepadType());
}

void GameInput::applySaved() {
  ControlMap &controls = system().controls();
  controls.setPlayer(m_engine.save().values().getJson(kSaveKey));
  m_kept = controls.playerRevision();
}

void GameInput::keepChoices() {
  const ControlMap &controls = system().controls();
  if (controls.playerRevision() == m_kept)
    return;
  m_kept = controls.playerRevision();
  if (const nlohmann::json choices = controls.player(); choices.is_null())
    m_engine.save().values().remove(kSaveKey);
  else
    m_engine.save().values().setJson(kSaveKey, choices);
}

InputDevice GameInput::device() const { return system().getDevice(); }
int GameInput::gamepadCount() const { return system().getGamepadCount(); }
bool GameInput::isGamepadButtonDown(SDL_GamepadButton button) const { return system().isGamepadButtonDown(button); }

bool GameInput::wasGamepadButtonPressed(SDL_GamepadButton button) const {
  return system().wasGamepadButtonPressed(button);
}

float GameInput::gamepadAxis(SDL_GamepadAxis axis) const { return system().getGamepadAxis(axis); }
void GameInput::setGamepadDeadZone(float deadZone) { system().setGamepadDeadZone(deadZone); }
bool GameInput::rumble(float low, float high, float seconds) { return system().rumble(low, high, seconds); }
void GameInput::stopRumble() { system().stopRumble(); }

void GameInput::startTextInput(const std::string &initial, size_t maxLength) {
  system().startTextInput(initial, maxLength);
}

void GameInput::stopTextInput() { system().stopTextInput(); }
bool GameInput::isTextInputActive() const { return system().isTextInputActive(); }
const std::string &GameInput::text() const { return system().getText(); }
void GameInput::setText(const std::string &text) { system().setText(text); }
const std::string &GameInput::typedText() const { return system().getTypedText(); }

void GameInput::bindToggleKey(SDL_Scancode key, Toggle toggle) { system().bindToggleKey(key, toggle); }

bool GameInput::simulateKey(const std::string &keyName, bool down) { return system().simulateKey(keyName, down); }
void GameInput::simulateMouseButton(MouseButton button, bool down) { system().simulateMouseButton(button, down); }
void GameInput::simulateMouseMove(float x, float y) { system().simulateMouseMove(x, y); }
bool GameInput::simulateGamepad(const std::string &name, float value) { return system().simulateGamepad(name, value); }
