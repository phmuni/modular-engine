# UI, menus and settings

Documents, the HUD, menus, and the player's options. Part of the [documentation](README.md).

- [Game UI](#game-ui)
- [The UI Editor](#the-ui-editor)
- [Files read again when saved](#files-read-again-when-saved)
- [Menus](#menus)
- [Menu documents and screens](#menu-documents-and-screens)
- [A Controls screen](#a-controls-screen)
- [Menus with a gamepad or the keyboard](#menus-with-a-gamepad-or-the-keyboard)
- [Player settings](#player-settings)

## Game UI

Menus and HUDs are [RmlUi](https://mikke89.github.io/RmlUiDoc/) documents: RML (HTML-like) for structure and RCSS (CSS-like) for style, with flexbox, gradients, shadows, transitions and animations. They are drawn over the scene and under the ImGui debug panels. A data model ties them to game state:

```cpp
#include <RmlUi/Core.h>

struct Hud { int score = 0; } hud;
Rml::DataModelHandle hudModel;

void setup(Engine& engine) override {
    // Data models before the documents that use them
    Rml::DataModelConstructor model = engine.uiContext()->CreateDataModel("hud");
    model.Bind("score", &hud.score);
    model.BindEventCallback("restart", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { /* ... */ });
    hudModel = model.GetModelHandle();

    engine.ui().load("ui/hud.rml");
}

void update(Engine& engine, float dt) override {
    hud.score = 42;
    hudModel.DirtyVariable("score"); // shown this frame
}
```

```html
<!-- hud.rml -->
<rml>
<head><link type="text/rcss" href="hud.rcss"/></head>
<body data-model="hud">
    <div class="score">{{ score }}</div>
    <button data-event-click="restart">Play again</button>
</body>
</rml>
```

RCSS has no default style sheet, so give `div` a `display: block`. `font-family: Inter` and, for titles, `Keep Round` (bold) are loaded, and `LatoLatin` for older documents; `engine.ui().loadFont` adds others. Clicks and key presses the UI uses don't reach the game, and `pointer-events: none` lets clicks pass through HUD areas. `F9` opens RmlUi's debugger to inspect elements and see style errors. The UI layer is drawn without MSAA and composited as it is: RmlUi's own multisampled layer, resolved with a blit, cost 0.6 ms a frame on macOS even for a four-pixel document (the edges of rounded boxes are the only visible difference), so `CMakeLists.txt` patches two lines of RmlUi's GL3 renderer at configure time. Lua can change a document's elements by id (`ui.text`, `ui.class`, `ui.style`), or bind it to a data model of its own (next section). The Space Aliens HUD ([`examples/assets/games/aliens/ui/hud.rml`](../examples/assets/games/aliens/ui/hud.rml), driven by `game.lua`) is a complete example of the second, with its menus beside it.

### Data models in Lua

`ui.model(name, values)` makes a data model from a Lua table, so a document written like the C++ one above (`<body data-model="hud">`, `{{ score }}`, `data-if`, `data-class-*`, `data-style-*`, `data-for`, `data-event-click`) shows what the script writes, with no ids and no `ui.text` calls:

```lua
-- Make the model BEFORE loading the documents that use it
local hud = ui.model("hud", {
  score = 0, lives = 3, items = {},
  buy = function(id, name) ... end,   -- a function is an event: data-event-click="buy(item.id, item.name)"
})
ui.load("ui/hud.rml")

hud.score = hud.score + 10                           -- the document updates at the next frame
hud.items[1] = { name = "pear", qty = 2 }            -- an array of records, shown by data-for="item : items"
table.insert(hud.items, { name = "fig", qty = 4 })
hud.items[2].qty = 5
hud.items[#hud.items] = nil                          -- nil removes the last element (or a record's field)
```

```html
<body data-model="hud">
  <div>{{ score }}</div>
  <div data-class-lost="lives < 1">...</div>          <!-- data-class-NAME="expression" -->
  <div data-for="item : items">{{ item.name }} x{{ item.qty }}</div>
  <button data-event-click="buy(7, 'pear')">Buy</button>
</body>
```

The table's top-level names are the variables a document may use (declare every one there: a new top-level name added later works for the model, but not for a document that was loaded before it); below that level a record's fields and an array's elements come and go freely, nested as deep as you like. A value is a number, a boolean, a string, a `vec3` (the record `x`, `y`, `z`), or a table: `{1, 2, 3}` is an array (so is `{}`), `{ a = 1 }` is a record. What `ui.model` returns is a reference: reading a number gives it, reading a table gives another reference (`hud.items[2].name`), and `#`, `ipairs`, `table.insert` and `table.remove` work on arrays, `pairs` on records. `ui.snapshot(hud.items)` copies one as plain Lua tables, `ui.findModel(name)` finds a model again, and `ui.removeModel(name)` removes it (the documents bound to it keep what they show and stop updating; references to it become errors). Event functions get the arguments the document wrote (numbers, booleans, strings).

**RmlUi binds a document to its model while it loads, so the model must exist before `ui.load` of the documents that use it.** A document that was loaded first stays unbound: the engine says so in the log (`uses the data model "hud", which does not exist`), and `ui.unload` plus `ui.load` after making the model fixes it. Making a model again (a game script that runs again after Stop) puts the new values and events into the model that is there, and the documents already bound to it keep using it. The names the menus use (`pause_menu`, the menu documents' file names, `loading`) are taken. A model an entity script makes goes with that entity (removed after the documents it opened); a document that another holder keeps open when it goes keeps what it shows and stops updating. In C++ it is `engine.ui().model(name, initial, events)` with a `ModelValue` record ([`uiModel.h`](../src/systems/ui/uiModel.h)).

## The UI Editor

Screens can be put together in the editor. **Double-click a `.rml` in Assets** (or right-click there, **Create > UI**, for
a new one) and it opens in the UI Editor, also in **View > UI Editor**. It edits the `.rml` and `.rcss` files themselves:
what you do not touch stays as it was written, comments and spacing included, so the same file can go back and forth
between the window and a text editor (**Open as text**).

**The canvas** draws the document as the game would, at the size and the display scale chosen above it.

| Do this | To get |
|---|---|
| Click an element, and click again | It is selected, then what is inside it |
| Drag it, or a handle (`Shift`: along one axis) | It moves or changes size, in the unit its style has (`dp`, `px`, `%`) and from the side it is placed from |
| Arrow keys (`Shift`: 10) | It moves by one |
| `Escape`, `Delete`, `Ctrl` + `D`, `C`, `X`, `V` | What it is in is selected; delete, duplicate, copy, cut, paste |
| Right-click | **Add here**, and what can be done to the element: duplicate, copy, put in a row or in a box, delete |
| Drop a texture from Assets | A picture of it |
| Wheel, right or middle drag, **Fit** | Zoom, pan, the whole page |

Only an element whose Position is `absolute`, `fixed` or `relative` moves freely. The others are placed by the ones
around them: drag them **in the tree**, on the left, to change their order or what they are in. **hide**, in a row under
the mouse, takes an element off the canvas to reach what is behind it; the file does not change.

**The panel on the right** has the element's id, classes, text, attributes and events (`data-event-click`...), and its style:

- **Rule** is where the values are written: a rule of a style sheet, which all the elements it is about share (it says how
  many are here), or this element only. **New rule...** adds one.
- **State** picks when they apply: normal, or under the mouse, pressed, with the focus... The canvas shows it.
- A value in gray comes from another rule or is the default. The `x` beside a value takes it out of the rule.
- **Focus and mouse** has what a gamepad needs: which elements stop the focus and where each arrow goes
  ([Menus with a gamepad or the keyboard](#menus-with-a-gamepad-or-the-keyboard)). For its look, choose the
  `focus-visible` state.
- **Others** takes any property that has no field.

`Ctrl + S` saves the document and the sheets it changed, and `Ctrl + Z` undoes, with the rest of the editor. RmlUi's
warnings about the document are counted above the canvas.

The canvas has no game behind it: `{{ score }}` shows `score` (an option of the player's shows its value), a `data-for`
shows three lines, a `data-if` shows its element, and a menu of several screens shows the one picked above. Rules inside
`@media` are listed whether they apply or not.

## Files read again when saved

While a game is being made, a document that is loaded is read again when its `.rml`, or a style sheet it links, is
saved, from the UI Editor or any other program: the running game shows it within a second. What the game did to its
elements by id (`ui.text`, `ui.class`, `ui.style`, `ui.onClick`...) is done again on the new ones, and data models stay
bound. A file with an error leaves the document as it was, with the reason in the log. In C++, pointers to the document's
elements and listeners added to them through RmlUi itself do not survive: look the elements up when you need them, or use
`engine.ui()`. The body of a document made with an RmlUi `template` has to be loaded again (`ui.unload`, `ui.load`) to show what
changed in it; its style does not. An exported game does not watch its files.

## Menus

The pause menu is a document of your project, `assets/ui/pauseMenu.rml` (with `pauseMenu.rcss` next to it): new
projects get a copy, and the engine only knows how to open it, close it and bind a generic data model to it. There
are three levels of use.

**1. As it ships.** Turn it on and `Escape` opens it: Resume, Options (Master, Music and Effects volume, Window size,
Fullscreen, VSync, Render scale, AA, FXAA, TAA, FSR and its sharpness, Ambient occlusion and its quality, Back) and Quit.
Opening it pauses the game like `F7` does, frees the cursor and keeps keys, clicks and gamepad input away from the
game until it closes (`Escape` again, or Resume; in Options it goes back first).

```lua
ui.pauseMenu(true)       -- Escape (Start on a gamepad) opens it; returns the pause menu's Menu
ui.pauseMenu():open()    -- from code; ui.pauseMenu():open("options") starts on a screen of the document
ui.pauseMenu():close()
if ui.pauseMenu():isOpen() then ... end
```

```cpp
engine.ui().pauseMenu(true);
engine.ui().pauseMenu().open();                // from code, e.g. a button of your own
engine.ui().pauseMenu().close();
if (engine.ui().pauseMenu().isOpen()) { /* ... */ }
engine.quit();                                 // closes the game at the end of the frame
```

The behavior has options, each with the shipped behavior as its default. In Lua a table (`ui.pauseMenu(true)` is
`{ enabled = true }`), in C++ `PauseMenuOptions` with `engine.ui().pauseMenu(options)`:

```lua
ui.pauseMenu{
  enabled    = true,                  -- Escape opens it (false: only code does)
  document   = "ui/pauseMenu.rml",    -- relative to assets/; default: the project's ui/pauseMenu.rml
  pause      = true,                  -- opening pauses the game; false: physics, animation and scripts keep running under it
  freeCursor = true,                  -- opening frees the mouse and shows the cursor; closing gives it back as it was
  blockInput = true,                  -- keys and clicks do not reach the game while it is open
  escape     = true,                  -- Escape opens it, goes back a screen and closes it; false: Escape and Start do nothing
}
```

`Escape` is left alone while an editor text field is active, or while the editor panels (`F2`) are showing and one of
them has focus, and when the game's own UI used the key. The document is looked for in this order: the `document`
option (a path that does not exist is a warning in the log, then the next one), the project's `assets/ui/pauseMenu.rml`,
and the engine's own copy (`assets/ui/engine/pauseMenu.rml`, which projects made before the file was part of the
template keep using).

**2. Edit the project's `pauseMenu.rml`.** It is your file: change the texts, the screens, the style in
`pauseMenu.rcss`, add a button. The document is written against a data model named `pause_menu`, the same for every
document, which has one entry per player setting (see below):

| Name | What it is |
| --- | --- |
| `settings.<name>` | The value of a setting: a number, a boolean, or a choice's value. A number also works as `data-value="settings.masterVolume"` on `<input type="range">` (with `min`, `max` and `step` of the setting) |
| `labels.<name>` | Its text for the screen: `MSAA 4x`, `1920 x 1080`, `75%`, `On` |
| `enabled.<name>` | Whether it matters now (`data-class-disabled="!enabled.fsrSharpness"`): FSR needs TAA off, its sharpness also FSR on and a Render scale below 100 %, the Window size is fixed in fullscreen, the AO quality needs AO on |
| `controls` | What the player can choose keys and buttons for, a list: see [A Controls screen](#a-controls-screen) |
| `rebinding` | The `id` of the control that waits for its key; empty when none does |
| `screen` | The screen shown: `main` when the menu opens. Use `data-if="screen == 'options'"` on a `div` for each screen |

| Event | What it does |
| --- | --- |
| `set('name', value)` | Sets a setting: `set('msaa', 4)`, `set('fxaa', true)`, `set('ssaoQuality', 'high')` |
| `step('name', 1)` | One step up (`1`) or down (`-1`): a number by its step, a choice to the next one (around the ends), a boolean flips |
| `toggle('name')` | A boolean flips, a choice goes to the next one |
| `show('screen')` | Goes to another screen of the document; `back()` returns |
| `back()` | Back to the screen before; from the first screen it closes the menu |
| `resume()`, `close()`, `quit()` | Close the menu (the two are the same); close the game |
| `open('ui/options.rml')` | Opens another menu document on top of this one (see Menu documents below); `back()` or `Escape` there returns |
| `rebind(control.id)`, `resetControls()` | Waits for the control's new key or button; puts them all back to the game's |
| `action('name')` | Calls the game's callback (below), for anything the menu does that is yours |

```xml
<body data-model="pause_menu">
  <div data-if="screen == 'main'">
    <button data-event-click="resume()">Resume</button>
    <button data-event-click="show('options')">Options</button>
    <button data-event-click="action('restart')">Restart level</button>
  </div>
  <div data-if="screen == 'options'">
    <input type="range" min="0" max="1" step="0.01" data-value="settings.masterVolume"/> {{ labels.masterVolume }}
    <button data-event-click="step('msaa', 1)">{{ labels.msaa }}</button>
    <button data-class-on="settings.fxaa" data-event-click="toggle('fxaa')">FXAA {{ labels.fxaa }}</button>
    <button data-event-click="back()">Back</button>
  </div>
</body>
```

The game hears about the menu with callbacks. In Lua they are the functions of the game script every menu has, called
with the menu's name, `"pause"` here; in C++ they go through `engine.ui()`:

```lua
function onMenuOpened(menu) end                -- menu == "pause"
function onMenuClosed(menu) end
function onMenuAction(menu, name)              -- from action('name') in the document
  if menu == "pause" and name == "restart" then
    ui.pauseMenu():close()
    engine.loadScene("scenes/level.json")
  end
end
```

```cpp
engine.ui().pauseMenu().onAction([&](const std::string &name) { if (name == "restart") { /* ... */ } });
engine.ui().pauseMenu().onOpened([] { /* ... */ });
engine.ui().pauseMenu().onClosed([] { /* ... */ });
```

**3. Your own menu.** The settings are a service of their own, so a menu you build with `ui.load` (or in RmlUi
directly) uses the same options, the same save keys and the same startup, without the pause menu:

```lua
-- a title screen with a volume slider and a quality button
ui.load("ui/title.rml")
ui.onClick("quality", function()
  settings.step("msaa")                        -- applies it and keeps it in the save data
  ui.text("quality", settings.label("msaa"))   -- "MSAA 4x"
end)
settings.set("masterVolume", 0.5)
```

## Menu documents and screens

The pause menu is one use of a more general mechanism: **any** RmlUi document of your project can be a menu, with the
same data model, events and options. A main menu, a game over screen and an Options screen are menus too, and new
projects ship them all (`assets/ui/mainMenu.rml`, `gameOver.rml`, `options.rml`, `controls.rml`, styled by `pauseMenu.rcss` and
`screens.rcss`).

```lua
local main = ui.menu("ui/mainMenu.rml", { escape = "none" })   -- makes the menu, opens it, returns a handle
main:isOpen()              -- true
main:show("credits")       -- a screen of the document (data-if="screen == 'credits'"); back() returns
main:close()
main:open()                -- again, later (main:open("credits") starts on a screen)
```

```cpp
MenuOptions options;
options.escape = MenuEscape::None;
Menu &main = engine.ui().menu("ui/mainMenu.rml", options);   // main.close(), main.isOpen(), main.show("credits")
```

The document starts with `<body data-model="mainMenu">`: the data model is named after the file, without `.rml`
(the pause menu's is `pause_menu`), and has everything in the tables above (`settings`, `labels`, `enabled`, `screen`
and the events). Two menus cannot use the same document at the same time. The document is loaded when `ui.menu` is
called, so `ui.text("final-score", 12)` and the rest of the `ui` functions reach its elements by id, before and after
it is shown. The options:

| Option | What it does |
| --- | --- |
| `pause` | Opening pauses the game like `F7`; closing gives the pause back as it was (default `true`) |
| `freeCursor` | Opening frees the mouse and shows the cursor; closing gives it back (default `true`) |
| `blockInput` | Keys, clicks and gamepad input do not reach the game while it is open (default `true`) |
| `escape` | What `Escape` does while this menu is on top: `"close"` (default) steps back from a screen and closes the menu on the first one; `"back"` only steps back; `"quit"` quits the game on the first screen; `"none"` does nothing, which is what a main menu wants. `true` and `false` are `"close"` and `"none"` |
| `name` | What the callbacks call it. Default: the file's name without `.rml` (`mainMenu`) |

Calling `ui.menu` again for the same menu changes its options and opens it.

**A stack.** Only the menu opened last takes input: opening one over another hides the one below, and closing the top
one (`back()` on its first screen, `Escape`, `close()`) shows it again. That is how Options works in the pause menu and
the main menu: a button with `open('ui/options.rml')` opens the Options document over them. A menu opened that way
leaves pause and cursor to the menu below it (`ui.menu("ui/options.rml", { pause = false, freeCursor = false })` is the
same by hand). Closing a menu with others over it closes those first. `Escape` goes to the menu on top only; with the
pause menu enabled it opens only when no menu is open.

**Actions.** `action('name')` in a document is how a button reaches the game. One callback serves every menu, with the
menu's name first:

```lua
function onMenuAction(menu, name)        -- also onMenuOpened(menu) and onMenuClosed(menu)
  if menu == "mainMenu" and name == "play" then ... end
end
```

```cpp
engine.ui().onMenuAction([&](const std::string &menu, const std::string &name) { /* ... */ });
engine.ui().onMenuOpened([](const std::string &menu) { /* ... */ });
engine.ui().onMenuClosed([](const std::string &menu) { /* ... */ });
```

**Another scene.** The game script runs across scene loads (levels keep their menus and score). When a scene replaces the
open ones (`engine.loadScene`, the editor's File > Open), the game script and the `--script` one get
`onSceneLoaded(path)`; a game whose scene that is not puts its menus, HUD (`ui.unload(path)` closes a document
`ui.load` opened) and music away, as Space Aliens does ([`game.lua`](../examples/assets/games/aliens/scripts/game.lua)).

The pause menu is the menu named `pause`: its actions call `onMenuAction("pause", name)`, and `onMenuOpened("pause")`
and `onMenuClosed("pause")` tell when it opens and closes. A button that should
close its menu and start something does both in the game (`main:close()` in `onMenuAction`): closing is the game's
choice, and the document's `close()` button event stays for menus that only close.

**Loading screen.** `engine.loadScene` reads the scene's models in the background and switches when they are ready.
Turn the loading screen on and a document of yours shows when that takes more than a moment:

```lua
ui.loadingScreen()    -- shows assets/ui/loading.rml; ui.loadingScreen(false) turns it off
ui.loadingScreen{ document = "ui/loading.rml", delay = 0.2, minimumTime = 0.5 }
```

```cpp
LoadingScreenOptions options;               // document, delay, minimumTime
engine.ui().loadingScreen(options);         // or engine.ui().loadingScreen(true / false)
```

It appears when a load has lasted `delay` seconds (a load that is over sooner never shows it), and stays at least
`minimumTime` seconds, so it does not flash. Its document is written against the data model `loading`: `progress`
(0 to 1) and `percent` (0 to 100, for `data-style-width="percent + '%'"` and text). **The progress is real, but coarse:**
it is the share of the scene's models that are read (`engine.sceneLoadProgress()` in Lua and C++ gives the same
number). The scene's own entities are made in one step at the end and textures upload as they are first drawn, and
neither is counted, so a scene with one or two models jumps from 0 to 1. That is why the shipped `loading.rml` also
pulses on its own with an RCSS animation: it looks alive whatever the progress does. Scenes whose models are all loaded
already switch in the frame they are asked for and never show it.

The example game of a new project uses all of this: `game.lua` shows the main menu on start, Play starts a round that
lasts until a meteor hits the player, and the game over screen (`New record!` or `Game over`, with the time) offers Try
again and Main menu.

## A Controls screen

New projects have one, `assets/ui/controls.rml`, which Options opens. It lists the game's actions and axes by itself,
from the bindings file (`"labels"` there gives them their texts), and a press on a line waits for the new key or button:

```xml
<body data-model="controls">
  <button data-for="control : controls" data-event-click="rebind(control.id)">
    {{ control.label }}
    {{ control.id == rebinding ? 'Press a key or a button' : control.keyboard }}
    {{ control.gamepad }}
  </button>
  <button data-event-click="resetControls()">Reset</button>
  <button data-event-click="back()">Back</button>
</body>
```

Each `control` has `id`, `label`, `keyboard` (the key or mouse button) and `gamepad` (named as on the one connected: "A",
"Cross"); a text is empty when there is none. `data-if="controls.size > 0"` hides the way there in a game that binds no
actions. What can be chosen, and what happens to a key that is taken, is in
[Input](input.md#the-players-own-keys-and-buttons).

## Menus with a gamepad or the keyboard

A menu that keeps the input from the game (`blockInput`, the default) is used with a gamepad as well as with the mouse:

| Gamepad | Keyboard | What it does |
| --- | --- | --- |
| D-pad or left stick | Arrows | Moves to the nearest control that way, and again while it is held; left and right move a slider |
| Bottom button (A, Cross) | `Enter`, `Space` | Presses it |
| Right button (B, Circle) | `Escape` | Back, by the menu's `escape` option |
| Right stick | | Scrolls the part of the document around it that scrolls |
| Start | `Escape` | Opens the pause menu, if it is enabled, and closes it. A game with Start in an action or an axis keeps it: only the closing is left |
| | `Tab` | Moves to the next one in the document's order (the arrows stay inside a list that scrolls; the gamepad and `Tab` leave it) |

With a gamepad there is always something in focus: the first control of the screen, or the one with the `autofocus`
attribute. Going back lands on the button that led away. The cursor hides while the gamepad is what is being used, and
comes back when the mouse moves.

What can have the focus, and how it looks, is up to the document's style. The menus of a new project have these rules
in `pauseMenu.rcss`; a document with a style of its own needs them too:

```css
body, button, input { nav: auto; }             /* a direction moves to the nearest one */
button, input { tab-index: auto; }             /* these can have the focus */
button:focus-visible { box-shadow: #6db6ff 0 0 0 3dp; }
input.range:focus-visible sliderbar { box-shadow: #6db6ff 0 0 0 3dp; }
.row.disabled { focus: none; }                 /* skipped, with everything inside */
```

`nav-up`, `nav-down`, `nav-left` and `nav-right` send a direction to one element by its id (`nav-down: #back;`) where the
nearest one is not what you want. `:focus-visible` applies to the focus of a gamepad or the keyboard, and `:focus` to
that of a click too. Leave `tab-index` out of a HUD: a button clicked there would keep the focus, and take `Space` and
`Enter` from the game. A menu with `blockInput = false` leaves the gamepad to the game, and the keyboard too until
something in it is clicked.

`input.device()` tells what the player used last (`"keyboard"`, `"mouse"` or `"gamepad"`), for prompts that name a
button.

## Player settings

`PlayerSettings` (`engine.settings()` in C++, the `settings` table in Lua) owns every option a player can change. Each
one has a name, a type, a range and step or a list of choices, and is applied to the engine and kept in the save data
under the key it has always had, so saves from before keep working.

| Name | Type | Range or choices | Save key |
| --- | --- | --- | --- |
| `masterVolume`, `musicVolume`, `effectsVolume` | number | 0 to 1, step 0.01 | `engine.volume.master`, `.music`, `.effects` |
| `resolution` | choice | the window sizes that fit the display (`"1920 x 1080"`) and the window's own | `engine.window.width`, `engine.window.height` |
| `renderScale` | number | 0.5 to 2, step 0.05 | `engine.renderScale` |
| `dynamicResolution` | bool | | `engine.dynamicResolution` |
| `targetFps` | choice | `30`, `60`, `90`, `120`, `144`: dynamic resolution's frame rate | `engine.targetFps` |
| `msaa` | choice | `0`, `2`, `4`, `8` (`Off`, `MSAA 2x`...; a GPU without that count gives the next one it has) | `engine.msaa` |
| `fxaa`, `fsr` | bool | | `engine.fxaa`, `engine.fsr` |
| `fsrSharpness` | number | 0 to 2, step 0.05 | `engine.fsrSharpness` |
| `ssao` | bool | | `engine.ssao` |
| `ssaoQuality` | choice | `"low"`, `"medium"`, `"high"` | `engine.ssaoQuality` |
| `ssaoMethod` | choice | `"ssao"`, `"gtao"` | `engine.ssaoMethod` |
| `volumetricFog` | choice | `"off"`, `"low"`, `"medium"`, `"high"` | `engine.volumetricFog` |
| `ssr` | bool | | `engine.ssr` |
| `ssrQuality` | choice | `"low"`, `"medium"`, `"high"` | `engine.ssrQuality` |
| `ssrHalfResolution` | bool | | `engine.ssrHalfResolution` |
| `taa` | bool | | `engine.taa` |
| `lodBias` | number | 0 to 4, step 0.25 (0 is off) | `engine.lodBias` |
| `occlusionCulling` | bool | | `engine.occlusionCulling` |
| `fullscreen`, `vsync` | bool | | `engine.fullscreen`, `engine.vsync` |

```lua
settings.get("msaa")                -- 4
settings.set("msaa", 2)             -- also settings.set("msaa", "MSAA 2x"); false if it does not fit
settings.step("resolution", 1)      -- the next window size; -1 the previous (a boolean flips)
settings.label("renderScale")       -- "75%"
settings.choices("msaa")            -- { "Off", "MSAA 2x", "MSAA 4x", "MSAA 8x" }
settings.enabled("fsrSharpness")    -- whether it matters now
settings.kind("msaa")               -- "choice" ("number", "bool"); settings.range("renderScale") gives min, max, step
settings.names()                    -- every name
settings.reset("msaa")              -- back to the game's default, out of the save data; settings.reset() for all
```

```cpp
engine.settings().set("msaa", 4.0);              // Value is a variant of bool, double and std::string
engine.settings().step("resolution", 1);
std::string text = engine.settings().label("msaa");
```

A number is clamped and rounded to its step. `set` and `step` apply the value, then keep what took effect in the save data
(written when the pause menu closes and when the game quits). Adding an option is one entry in the registry in
`src/engine/playerSettings.cpp`; the pause menu, Lua and the saves pick it up from there.

**Start-up order.** The player's saved choices are applied when the game starts, whether or not any menu is used: first
the engine's defaults, then the game's (`project.json`'s `window` and `graphics`), then what the player saved, then the game's `setup` and `onStart`. The saved choice wins. The window's
size and place are restored with the window (see [Window and render resolution](display.md#window-and-render-resolution)). `reset` goes
back to the defaults of the second step. `--deterministic` runs do not read the player's save.
