// The UI helpers on a test document (checked by reading the elements back), and input through SDL events pushed by the
// test: text entry, Backspace, the mouse delta.

#include "components/camera.h"
#include "engine/engine.h"
#include "systems/app/inputSystem.h"
#include "testing.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>
#include <memory>

using namespace testing::ui;

namespace {
const char *kDocument = "../tests/fixtures/ui/test.rml";

void push(const SDL_Event &event) { SDL_PushEvent(const_cast<SDL_Event *>(&event)); }

void typeText(const char *text) {
  SDL_Event event{};
  event.type = SDL_EVENT_TEXT_INPUT;
  event.text.windowID = windowId();
  event.text.text = text; // SDL copies it when the event is pushed
  push(event);
}
} // namespace

TEST_CASE(ui_helpers) {
  GameUI &ui = engine.ui();
  CHECK(ui.load(kDocument));
  CHECK(ui.load(kDocument)); // again: shown, not loaded twice
  CHECK(!ui.load("../tests/fixtures/ui/missing.rml"));
  CHECK(!ui.pauseMenu().isOpen());

  Rml::Element *score = element(engine, "score");
  Rml::Element *banner = element(engine, "banner");
  CHECK(score != nullptr);
  CHECK(banner != nullptr);
  CHECK(element(engine, "no_such_element") == nullptr);
  if (!score || !banner)
    return;
  CHECK_EQ(score->GetInnerRML(), std::string("0"));

  ui.text("score", 42);
  CHECK_EQ(score->GetInnerRML(), std::string("42"));
  ui.text("score", 1.5);
  CHECK_EQ(score->GetInnerRML(), std::string("1.5"));
  ui.text("banner", std::string("Level <b>2</b>")); // RML: markup allowed
  CHECK_EQ(banner->GetInnerRML(), std::string("Level <b>2</b>"));

  ui.show("banner", false);
  CHECK(banner->GetProperty("display") != nullptr);
  CHECK_EQ(banner->GetProperty("display")->ToString(), std::string("none"));
  ui.show("banner", true);
  CHECK(banner->GetLocalProperty("display") == nullptr); // back to the stylesheet's

  CHECK(!banner->IsClassSet("hot"));
  ui.setClass("banner", "hot", true);
  CHECK(banner->IsClassSet("hot"));
  ui.setClass("banner", "hot", false);
  CHECK(!banner->IsClassSet("hot"));

  ui.style("banner", "color", "#ff0000");
  CHECK(banner->GetLocalProperty("color") != nullptr);
  ui.style("banner", "color", "");
  CHECK(banner->GetLocalProperty("color") == nullptr);
  ui.attribute("banner", "title", "tip");
  CHECK_EQ(banner->GetAttribute<Rml::String>("title", ""), std::string("tip"));

  // Elements that are not there are ignored
  ui.text("ghost", "x");
  ui.show("ghost", false);
  ui.setClass("ghost", "hot", true);
  ui.style("ghost", "color", "red");
  ui.attribute("ghost", "title", "x");
  CHECK(!ui.onClick("ghost", []() {}));

  // The helpers still work after some frames drew the document
  steps.step(5, [&engine, score]() {
    engine.ui().text("score", 7);
    CHECK_EQ(score->GetInnerRML(), std::string("7"));
  });
}

TEST_CASE(input_text) {
  GameInput &input = engine.input();
  CHECK(!input.isTextInputActive());
  input.startTextInput("ab", 6);
  CHECK(input.isTextInputActive());
  CHECK_EQ(input.text(), std::string("ab"));

  // Events are read at the start of the next frame
  steps.step(1, []() { typeText("c"); });
  steps.step(1, [&input]() {
    CHECK_EQ(input.text(), std::string("abc"));
    CHECK_EQ(input.typedText(), std::string("c")); // this frame's characters only
    typeText("d\xC3\xA9");                         // "dé": two characters, three bytes
  });
  steps.step(1, [&input]() {
    CHECK_EQ(input.text(), std::string("abcd\xC3\xA9"));
    CHECK_EQ(input.typedText(), std::string("d\xC3\xA9"));
    pressKey(SDL_SCANCODE_BACKSPACE, true);
    pressKey(SDL_SCANCODE_BACKSPACE, false);
  });
  steps.step(1, [&input]() {
    CHECK_EQ(input.text(), std::string("abcd")); // Backspace removes a whole character, not a byte
    CHECK_EQ(input.typedText(), std::string());
    typeText("efghij"); // past the limit of 6 characters
  });
  steps.step(1, [&input]() {
    CHECK_EQ(input.text(), std::string("abcdef"));
    // While typing, letters are not the game's keys
    pressKey(SDL_SCANCODE_W, true);
  });
  steps.step(1, [&input]() {
    CHECK(!input.isKeyDown(SDL_SCANCODE_W));
    pressKey(SDL_SCANCODE_W, false);
    input.stopTextInput();
    CHECK(!input.isTextInputActive());
    typeText("x");
  });
  steps.step(1, [&input]() { CHECK_EQ(input.text(), std::string("abcdef")); }); // not typing: ignored
  steps.step(1, []() { pressKey(SDL_SCANCODE_W, true); });
  steps.step(1, [&input]() {
    CHECK(input.isKeyDown(SDL_SCANCODE_W)); // and the game gets its keys back
    pressKey(SDL_SCANCODE_W, false);
  });
  steps.step(1, [&input]() { CHECK(!input.isKeyDown(SDL_SCANCODE_W)); });
}

TEST_CASE(input_mouse) {
  GameInput &input = engine.input();
  // The system reports where the real pointer is when the window shows (a Windows runner does): let that frame pass
  steps.step(2, []() {});
  steps.step(1, [&input]() {
    CHECK_NEAR(input.mouseDelta(), glm::vec2(0), 1e-6f);
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.windowID = windowId();
    event.motion.x = 100.0f;
    event.motion.y = 50.0f;
    event.motion.xrel = 5.0f;
    event.motion.yrel = -3.0f;
    push(event);
    event.motion.xrel = 2.0f; // two events in a frame add up
    event.motion.yrel = 1.0f;
    push(event);
  });
  steps.step(1, [&input]() {
    CHECK_NEAR(input.mouseDelta(), glm::vec2(7, -2), 1e-5f);
    CHECK_NEAR(input.mousePosition(), glm::vec2(100, 50), 1e-5f);
  });
  steps.step(1, [&input]() {
    CHECK_NEAR(input.mouseDelta(), glm::vec2(0), 1e-6f); // per frame: gone the frame after
  });
  // Buttons and the wheel
  steps.step(1, []() {
    SDL_Event down{};
    down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    down.button.windowID = windowId();
    down.button.button = SDL_BUTTON_LEFT;
    down.button.down = true;
    down.button.x = 10;
    down.button.y = 10;
    push(down);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = windowId();
    wheel.wheel.y = 2.0f;
    push(wheel);
  });
  steps.step(1, [&input]() {
    CHECK(input.wasMouseButtonPressed(MouseButton::Left));
    CHECK(input.isMouseButtonDown(MouseButton::Left));
    CHECK(!input.isMouseButtonDown(MouseButton::Right));
    CHECK_NEAR(input.mouseWheel(), 2.0f, 1e-6f);
    SDL_Event up{};
    up.type = SDL_EVENT_MOUSE_BUTTON_UP;
    up.button.windowID = windowId();
    up.button.button = SDL_BUTTON_LEFT;
    up.button.down = false;
    push(up);
  });
  steps.step(1, [&input]() {
    CHECK(!input.wasMouseButtonPressed(MouseButton::Left)); // pressed is one frame
    CHECK(input.wasMouseButtonReleased(MouseButton::Left));
    CHECK(!input.wasMouseButtonReleased(MouseButton::Right));
    CHECK(!input.isMouseButtonDown(MouseButton::Left));
    CHECK_NEAR(input.mouseWheel(), 0.0f, 1e-6f);
  });
  steps.step(1, [&input]() { CHECK(!input.wasMouseButtonReleased(MouseButton::Left)); }); // released is one frame
}

// RmlUi's debugger keeps a document of no size at the window's very corner; it must not take the game's clicks there
TEST_CASE(input_click_in_the_windows_corner_is_the_games) {
  GameInput &input = engine.input();
  steps.step(2, []() {});
  steps.step(1, []() {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION; // to 0, 0
    motion.motion.windowID = windowId();
    push(motion);
    SDL_Event down{};
    down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    down.button.windowID = windowId();
    down.button.button = SDL_BUTTON_LEFT;
    down.button.down = true;
    push(down);
  });
  steps.step(1, [&input]() {
    CHECK(input.wasMouseButtonPressed(MouseButton::Left));
    SDL_Event up{};
    up.type = SDL_EVENT_MOUSE_BUTTON_UP;
    up.button.windowID = windowId();
    up.button.button = SDL_BUTTON_LEFT;
    push(up);
  });
}

TEST_CASE(input_key_pressed_and_released_by_name) {
  GameInput &input = engine.input();
  auto key = [](SDL_Scancode scancode, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = windowId();
    event.key.scancode = scancode;
    event.key.down = down;
    push(event);
  };
  steps.step(1, [&input, key]() {
    CHECK(!input.wasKeyReleased("Space"));
    CHECK(!input.wasKeyReleased("No Such Key")); // a name SDL does not know
    key(SDL_SCANCODE_SPACE, true);
  });
  steps.step(1, [&input, key]() {
    CHECK(input.wasKeyPressed("Space"));
    CHECK(!input.wasKeyReleased("Space")); // down is not up
    key(SDL_SCANCODE_SPACE, false);
  });
  steps.step(1, [&input]() {
    CHECK(input.wasKeyReleased("Space"));
    CHECK(!input.wasKeyPressed("Space"));
    CHECK(!input.isKeyDown("Space"));
  });
  steps.step(1, [&input]() { CHECK(!input.wasKeyReleased("Space")); }); // one frame, like a press
}

TEST_CASE(input_mouse_capture_and_cursor) {
  engine.input().setMouseCaptured(true);
  CHECK(engine.input().isMouseCaptured());
  engine.input().setMouseCaptured(false);
  CHECK(!engine.input().isMouseCaptured());
  CHECK(engine.input().isCursorVisible());
  engine.input().setCursorVisible(false);
  CHECK(!engine.input().isCursorVisible());
  Engine *game = &engine;
  steps.step(3, [game] {
    CHECK(!SDL_CursorVisible()); // ImGui does not bring it back
    game->input().setCursorVisible(true);
    CHECK(game->input().isCursorVisible());
  });
  steps.step(3, [] { CHECK(SDL_CursorVisible()); });
}

// Cmd (the Windows key) begins a system shortcut, and the system may keep the release of what was held: macOS's
// Cmd+Shift+5 left the walking key down for good
TEST_CASE(input_system_shortcut_lets_go_of_held_keys) {
  GameInput &input = engine.input();
  const auto key = [](SDL_Scancode code, bool down, SDL_Keymod mod, bool repeat = false) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = windowId();
    event.key.scancode = code;
    event.key.down = down;
    event.key.mod = mod;
    event.key.repeat = repeat;
    push(event);
  };
  steps.step(1, [key]() { key(SDL_SCANCODE_W, true, SDL_KMOD_NONE); });
  steps.step(1, [&input, key]() {
    CHECK(input.isKeyDown(SDL_SCANCODE_W));
    key(SDL_SCANCODE_LGUI, true, SDL_KMOD_LGUI);
  });
  steps.step(1, [&input, key]() {
    CHECK(!input.isKeyDown(SDL_SCANCODE_W));
    CHECK(input.wasKeyReleased(SDL_SCANCODE_W));
    // The rest of the shortcut, and the held key repeating: the system's
    key(SDL_SCANCODE_W, true, SDL_KMOD_LGUI, true);
    key(SDL_SCANCODE_5, true, SDL_KMOD_LGUI);
  });
  steps.step(1, [&input, key]() {
    CHECK(!input.isKeyDown(SDL_SCANCODE_W));
    CHECK(!input.isKeyDown(SDL_SCANCODE_5));
    CHECK(!input.wasKeyPressed(SDL_SCANCODE_5));
    key(SDL_SCANCODE_LGUI, false, SDL_KMOD_NONE); // W and 5 came up, but nobody said so
  });
  steps.step(2, [&input, key]() {
    CHECK(!input.isKeyDown(SDL_SCANCODE_W));
    key(SDL_SCANCODE_W, true, SDL_KMOD_NONE); // pressed again: the game's, as ever
  });
  steps.step(1, [&input, key]() {
    CHECK(input.isKeyDown(SDL_SCANCODE_W));
    CHECK(input.wasKeyPressed(SDL_SCANCODE_W));
    key(SDL_SCANCODE_W, false, SDL_KMOD_NONE);
  });
  steps.step(1, [&input]() { CHECK(!input.isKeyDown(SDL_SCANCODE_W)); });
}

// The free camera with the cursor locked: Shift makes it faster, Q goes up, E goes down, and Space does not move it up
TEST_CASE(free_camera_shift_is_faster_and_q_e_move_vertically) {
  auto from = std::make_shared<glm::vec3>(0.0f);
  auto walked = std::make_shared<float>(0.0f);
  auto position = [&engine]() { return engine.get<Camera>(engine.find("TestCamera").id()).position; };
  auto key = [&engine](const char *name, bool down) { CHECK(engine.input().simulateKey(name, down)); };
  engine.setToggle(Toggle::FreeCamera, true);
  engine.setToggle(Toggle::CursorLock, true);
  engine.setToggle(Toggle::FreeCameraVertical, true);
  steps.step(1, [key]() { key("W", true); });
  steps.step(2, [from, position]() { *from = position(); });
  steps.step(10, [from, walked, position, key]() {
    *walked = glm::length(position() - *from);
    CHECK(*walked > 0.01f);
    key("Left Shift", true);
  });
  steps.step(2, [from, position]() { *from = position(); });
  steps.step(10, [from, walked, position, key]() {
    CHECK_NEAR(glm::length(position() - *from) / *walked, 4.0f, 0.1f);
    CHECK_NEAR(position().y, from->y, 1e-4f); // and does not sink
    key("W", false);
    key("Left Shift", false);
    key("Q", true);
  });
  steps.step(2, [from, position]() { *from = position(); });
  steps.step(10, [from, position, key]() {
    CHECK(position().y > from->y + 0.01f);
    key("Q", false);
    key("E", true);
  });
  steps.step(2, [from, position]() { *from = position(); });
  steps.step(10, [from, position, key]() {
    CHECK(position().y < from->y - 0.01f);
    key("E", false);
    key("Space", true);
  });
  steps.step(2, [from, position]() { *from = position(); });
  steps.step(10, [from, position, key]() {
    CHECK_NEAR(position().y, from->y, 1e-4f);
    key("Space", false);
  });
}
