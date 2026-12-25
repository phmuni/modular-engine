# Input

Actions, axes, gamepads, text entry. Part of the [documentation](README.md).

Games can ask for named actions and axes instead of keys, each fed by any of its bindings: keys, mouse buttons,
gamepad buttons and sticks. Gamepads are picked up when they are plugged in (with several, they add up), sticks get a
dead zone, and the keyboard and a gamepad work side by side:

```cpp
auto &input = engine.input();
input.bindAxis("moveX", {InputBinding::keys(SDL_SCANCODE_A, SDL_SCANCODE_D),          // -1 / +1
                         InputBinding::gamepad(SDL_GAMEPAD_AXIS_LEFTX)});
input.bindAction("jump", {InputBinding::keyboard(SDL_SCANCODE_SPACE),
                          InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)});          // A / Cross

float x = input.axis("moveX");             // -1 to 1, the strongest binding
if (input.wasActionPressed("jump")) { }   // also isActionDown, wasActionReleased
```

Bindings can also come from a file, so they change without a build (`input.loadBindings("../assets/input.json")`):

```json
{ "actions": { "jump": ["Space", "gamepad:south"], "fire": ["mouse:left", "gamepad:righttrigger"] },
  "axes":    { "moveX": ["A/D", "Left/Right", "gamepad:leftx"], "moveY": ["S/W", "gamepad:-lefty"] } }
```

The gamepad itself is readable too: `isGamepadButtonDown`, `wasGamepadButtonPressed`, `gamepadAxis`,
`gamepadCount`. `device()` tells what the player used last, the keyboard, the mouse or a gamepad (`input.device()` in
Lua), so a HUD can name the right button. Menus are used with a gamepad without any code: see
[Menus with a gamepad or the keyboard](ui.md#menus-with-a-gamepad-or-the-keyboard).

Also from game code:

```cpp
input.rumble(0.8f, 0.2f, 0.3f);        // low (big motor), high (small motor), seconds; false without a gamepad
input.setMouseCaptured(true);          // hidden and held for mouse-look...
glm::vec2 look = input.mouseDelta();   // ...pixels moved this frame, x right, y down
input.setCursorVisible(false);         // or just hide the free cursor (a crosshair of your own)

input.startTextInput("", 12);          // a name: typed characters go to text(); Backspace edits it
// each frame: input.text(), input.typedText(); wasKeyPressed(SDL_SCANCODE_RETURN) to finish
input.stopTextInput();
```

While text entry is on, keys and actions read as idle (so `W` does not walk while a name is typed), except Backspace,
Delete, Enter, Escape, Tab, the arrows, Home, End and the F keys. A menu or a game UI field that has the keyboard gets the
typing instead. Mouse capture is the same switch as Settings' "Cursor lock" (`Right Alt`), so the editor and a player can
still flip it; the pause menu frees the mouse while it is open and puts back what the game asked for. The engine starts
with the mouse captured: a game with menus to click calls `setMouseCaptured(false)` in setup. A hidden cursor shows
anyway over the pause menu and the editor's panels.
