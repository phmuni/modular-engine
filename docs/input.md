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
  "axes":    { "moveX": ["A/D", "Left/Right", "gamepad:leftx"], "moveY": ["S/W", "gamepad:-lefty"] },
  "labels":  { "fire": "Shoot", "moveX": ["Left", "Right"], "moveY": ["Down", "Up"] } }
```

`"labels"` is optional: what a [Controls screen](#the-players-own-keys-and-buttons) calls each one (an axis has two, for
-1 and +1). Without it, `heavyAttack` reads "Heavy attack".

The gamepad itself is readable too: `isGamepadButtonDown`, `wasGamepadButtonPressed`, `gamepadAxis`,
`gamepadCount`. `device()` tells what the player used last, the keyboard, the mouse or a gamepad (`input.device()` in
Lua), and `label("jump")` names the key or button to press on it ("Space", "A", "Cross"), so a HUD's prompt is always
right. Menus are used with a gamepad without any code: see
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

## The player's own keys and buttons

Everything bound to an action, and the keys of an axis, can be changed by the player inside the game. The menus of a new
project have a Controls screen for it (Options > Controls, `assets/ui/controls.rml`), made of the controls the game
has: there is nothing to write when an action is added. A project made before it needs that file and a button with
`open('ui/controls.rml')`; [Menus](ui.md#a-controls-screen) describes the document.

- **Choosing** a line waits for the next press. A key or a mouse button takes the place of the first one of the keyboard
  and mouse, and a gamepad's button, stick or trigger that of the gamepad's; the others the action has stay.
- **Already used?** The two controls swap, so nothing is on two at once. (If the key of an axis goes to an
  action that was on a mouse button, that way is left without one, and the screen shows it.)
- **Escape** and the gamepad's **Start** give up, so they cannot be chosen, nor can the F keys; a gamepad or mouse button
  gives up too on the way of an axis, which takes keys only. A stick that drives an axis cannot be a button too.
- What is pressed while it waits reaches neither the game nor the menu.
- **Kept** in the save data with the player's settings, over the bindings the game gives, whether these come from a
  file or from code, and however late. Actions the player did not touch follow the game's when it changes them.

From code, for a screen of your own:

```cpp
for (const InputControl &control : input.controls()) { }  // id, label, keyboard, gamepad: the texts to show
input.rebind("jump");       // or "moveX-", "moveX+": the ids of an axis; false if there is no such control
input.rebinding();          // "jump" until a key is pressed, then ""
input.cancelRebind();
input.resetBindings();      // the game's own again
input.label("jump");        // "Space", or "A" once a gamepad is used
```

In Lua they have the same names: `input.controls()`, `input.rebind(id)`, `input.rebinding()` (nil when it is not waiting)...
