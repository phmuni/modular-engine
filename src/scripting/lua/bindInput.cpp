// Lua bindings: the input table (actions, keys, mouse, text entry, gamepad).
// A binding only converts types and calls the C++ game API: see the rule at the top of luaBindings.h.

#include <sol/sol.hpp> // SOL_ALL_SAFETIES_ON comes from the build, the same for every file that includes sol2

#include "scripting/lua/luaBindings.h"

#include "components/animator.h"
#include "components/camera.h"
#include "components/characterController.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/transform.h"
#include "engine/engine.h"
#include "engine/gameEntity.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/inputSystem.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

void LuaBindings::bindInput() {
  // input: actions and axes (see GameInput::bindAction), keys by SDL's names ("Space", "Left Shift")
  sol::table input = lua.create_named_table("input");
  input.set_function("axis", [this](const std::string &name) { return engine.input().axis(name); });
  input.set_function("down", [this](const std::string &name) { return engine.input().isActionDown(name); });
  input.set_function("pressed", [this](const std::string &name) { return engine.input().wasActionPressed(name); });
  input.set_function("released", [this](const std::string &name) { return engine.input().wasActionReleased(name); });
  input.set_function("key", [this](const std::string &name) { return engine.input().isKeyDown(name); });
  input.set_function("keyPressed", [this](const std::string &name) { return engine.input().wasKeyPressed(name); });
  input.set_function("keyReleased", [this](const std::string &name) { return engine.input().wasKeyReleased(name); });
  input.set_function("mouse", [this]() {
    const glm::vec2 position = engine.input().mousePosition();
    return std::make_tuple(position.x, position.y);
  });
  // Buttons: 1 left (the default), 2 middle, 3 right
  input.set_function("click", [this](Optional<int> button) {
    return engine.input().wasMouseButtonPressed(static_cast<MouseButton>(button.value_or(1)));
  });
  input.set_function("mouseReleased", [this](Optional<int> button) {
    return engine.input().wasMouseButtonReleased(static_cast<MouseButton>(button.value_or(1)));
  });
  input.set_function("mouseDown", [this](Optional<int> button) {
    return engine.input().isMouseButtonDown(static_cast<MouseButton>(button.value_or(1)));
  });
  input.set_function("wheel", [this]() { return engine.input().mouseWheel(); });
  // How far the mouse moved this frame, in pixels: dx, dy (for mouse-look, with the mouse captured)
  input.set_function("mouseDelta", [this]() {
    const glm::vec2 delta = engine.input().mouseDelta();
    return std::make_tuple(delta.x, delta.y);
  });
  // input.captureMouse(true) hides and holds the cursor for mouse-look; false frees it for clicking (see
  // GameInput::setMouseCaptured). input.showCursor(false) hides it while it is free.
  input.set_function("captureMouse", [this](bool captured) { engine.input().setMouseCaptured(captured); });
  input.set_function("isMouseCaptured", [this]() { return engine.input().isMouseCaptured(); });
  input.set_function("showCursor", [this](bool visible) { engine.input().setCursorVisible(visible); });
  input.set_function("isCursorVisible", [this]() { return engine.input().isCursorVisible(); });
  // Text entry: input.startText("", 12) takes the typed characters (and Backspace) into input.text() instead of the
  // game's keys, until input.stopText(); input.typed() is only this frame's characters
  input.set_function("startText", [this](Optional<std::string> initial, Optional<size_t> maxLength) {
    engine.input().startTextInput(initial.value_or(""), maxLength.value_or(0));
  });
  input.set_function("stopText", [this]() { engine.input().stopTextInput(); });
  input.set_function("isTextActive", [this]() { return engine.input().isTextInputActive(); });
  input.set_function("text", [this]() { return engine.input().text(); });
  input.set_function("setText", [this](const std::string &text) { engine.input().setText(text); });
  input.set_function("typed", [this]() { return engine.input().typedText(); });
  // Gamepad rumble: low (big motor) and high (small motor) strengths 0 to 1, for some seconds; true if a gamepad took
  // it
  input.set_function("rumble", [this](float low, float high, Optional<float> seconds) {
    return engine.input().rumble(low, high, seconds.value_or(0.2f));
  });
  input.set_function("stopRumble", [this]() { engine.input().stopRumble(); });
  // Simulated input, for tests, demos and automation (see GameInput::simulateKey): pushed as SDL events, read by the
  // next frame like real ones. Keys by SDL's names, buttons as for input.click, the position in window pixels.
  input.set_function("simulateKey", [this](const std::string &name, Optional<bool> down) {
    if (!engine.input().simulateKey(name, down.value_or(true)))
      report("input.simulateKey", "input.simulateKey: SDL has no key named \"" + name + "\"");
  });
  input.set_function("simulateMouseButton", [this](Optional<int> button, Optional<bool> down) {
    engine.input().simulateMouseButton(static_cast<MouseButton>(button.value_or(1)), down.value_or(true));
  });
  input.set_function("simulateMouseMove", [this](float x, float y) { engine.input().simulateMouseMove(x, y); });
  input.set_function("simulateGamepad", [this](const std::string &name, Optional<float> value) {
    if (!engine.input().simulateGamepad(name, value.value_or(1.0f)))
      report("input.simulateGamepad",
             "input.simulateGamepad: \"" + name + "\" is not a gamepad's button or axis (south, dpup, leftx...)");
  });
  // What the player used last: "keyboard", "mouse" or "gamepad"
  input.set_function("device", [this]() {
    switch (engine.input().device()) {
    case InputDevice::Mouse:
      return "mouse";
    case InputDevice::Gamepad:
      return "gamepad";
    case InputDevice::Keyboard:
      break;
    }
    return "keyboard";
  });
  // The player's own keys and buttons (see GameInput::controls)
  input.set_function("controls", [this]() {
    sol::table list = lua.create_table();
    for (const InputControl &control : engine.input().controls())
      list.add(lua.create_table_with("id", control.id, "label", control.label, "keyboard", control.keyboard, "gamepad",
                                     control.gamepad));
    return list;
  });
  input.set_function("rebind", [this](const std::string &control) { return engine.input().rebind(control); });
  input.set_function("rebinding", [this]() -> sol::optional<std::string> {
    const std::string &control = engine.input().rebinding();
    return control.empty() ? sol::nullopt : sol::optional<std::string>(control);
  });
  input.set_function("cancelRebind", [this]() { engine.input().cancelRebind(); });
  input.set_function("resetBindings", [this]() { engine.input().resetBindings(); });
  input.set_function("label", [this](const std::string &name) { return engine.input().label(name); });
  input.set_function("bindings", [this](const std::string &path) { return engine.input().loadBindings(path); });
}
