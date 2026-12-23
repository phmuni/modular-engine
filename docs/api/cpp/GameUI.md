<!-- Written by tools/generate_api_docs.py from src/engine/gameUI.h, src/engine/menu.h: edit the comments there, not this file. -->

# GameUI

Declared in [`engine/gameUI.h`](../../../src/engine/gameUI.h).

The game API for UI: changing the elements of the documents a game loaded, by id. Lua's `ui` table is this class (see scripting/lua), reached from C++ as engine.ui(). Anything not covered here is RmlUi itself: engine.uiContext() and engine.loadUIDocument() give the raw objects, and data models bind to those.

Every call that names an element does nothing when there is none (a document not loaded yet, a typo).

### `model`

Data binding for the game's own documents (see systems/ui/uiModel.h): a model named like the document's &lt;body data-model="hud"> lets it show `{{ score }}`, `data-if`, `data-class-*` and `data-for` over what the game writes, and call the game's `events` (data-event-click="buy(item.id)"). `initial` is a record whose top-level fields are the variables the documents may use. Make the model BEFORE loading the documents that use it: RmlUi binds a document to its model while it loads, and a document that loaded first stays unbound (load() warns; unload() and load() it again). Making a model that exists (a game script that runs again after Stop) puts the new values and handlers in the same model, which the documents already bound to it keep using. Null, with a warning, if the name is taken by a menu's or another's model, or there is no UI.

```cpp
std::shared_ptr<UiModel> model(const std::string &name, const ModelValue &initial, UiModel::Events events = {});
```

### `findModel`

The model of that name that model() made, or null

```cpp
std::shared_ptr<UiModel> findModel(const std::string &name) const;
```

### `removeModel`

Removes a model: the documents bound to it keep what they show but stop updating (close them first). Whatever still holds the UiModel finds it empty of effect; false if there is no such model.

```cpp
bool removeModel(const std::string &name);
```

### `load`

Loads an RML document (path relative to assets/) and shows it. A document is loaded once: loading it again just shows the same one, so a game script that runs again (after Stop) does not stack copies. False if it failed.

```cpp
bool load(const std::string &path);
```

### `unload`

Closes a document load() opened and forgets it (loading it again reads it anew); false if it was not open. For a game whose scene goes away, its HUD with it.

```cpp
bool unload(const std::string &path);
```

### `isLoaded`

Whether load() opened the document and unload() has not closed it

```cpp
bool isLoaded(const std::string &path) const;
```

### `loadFont`

Loads a font file (path relative to assets/); documents use it by the family name inside the file. With `fallback` it also serves glyphs the other fonts lack (symbols, other scripts). False if the file could not be read.

```cpp
bool loadFont(const std::string &path, bool fallback = false);
```

### `text`

Sets an element's content: a string, or a number written plainly (12, 1.5)

```cpp
void text(const std::string &id, const std::string &value);
void text(const std::string &id, int value);
void text(const std::string &id, double value);
```

### `show`

Shows or hides it (display: none), keeping its place in the document

```cpp
void show(const std::string &id, bool visible);
```

### `setClass`

Adds or removes a CSS class, to restyle it from the document's RCSS

```cpp
void setClass(const std::string &id, const std::string &name, bool on);
```

### `style`

One RCSS property ("color", "#ff0000"; "width", "50%"); an empty value goes back to the stylesheet's

```cpp
void style(const std::string &id, const std::string &property, const std::string &value);
```

### `attribute`

An attribute ("src" of an image, "value" of an input)

```cpp
void attribute(const std::string &id, const std::string &name, const std::string &value);
```

### `onClick`

Calls the handler whenever the element is clicked; false if there is no such element `owner` is the entity whose script added the handler (-1: the game's): dropClicks removes its handlers when that entity goes away (see ScriptSystem).

```cpp
bool onClick(const std::string &id, std::function<void()> handler, int owner = -1);
```

### `click`

Clicks the first element that is shown and matches an RCSS selector ("button.quit", "#play", "[data-event-click\*=options]"), as if the player had: its data-event-click runs. For driving a game's menus from a script (smoke tests); false if nothing shown matches.

```cpp
bool click(const std::string &selector);
```

### `isVisible`

Whether an element that is shown (not hidden, nor in a hidden document) matches the selector

```cpp
bool isVisible(const std::string &selector);
```

### `pauseMenu`

The pause menu (see engine/pauseMenu.h): a document of the project's, which Escape opens once enabled. It is a Menu (named "pause"): pauseMenu().open("options"), pauseMenu().isOpen(), close(); that works without Escape being enabled. With no argument nothing about it changes. pauseMenu(true) takes the defaults; the options choose the document, whether it pauses the game, frees the cursor, blocks the game's input, and whether Escape opens it. Each also returns the Menu, whose onOpened, onClosed and onAction take the game's callbacks for this menu (pauseMenu().onAction(...)); onMenuAction below gets it too, with "pause".

```cpp
Menu &pauseMenu();
Menu &pauseMenu(bool enabled);
Menu &pauseMenu(const PauseMenuOptions &options);
```

### `menu`

Menus (see engine/menu.h): any document of the project shown over the game, with options for pausing, the cursor, the game's input and Escape. Makes the menu for that document (calling it again with other options changes them), opens it, and returns it: close(), isOpen(), show("screen"), open() again later. A button of the document with action('name') reaches the game's callback below, or onMenuAction(menu, name) in a Lua game script. The menu's name is the file's without its extension unless options.name says otherwise.

```cpp
Menu &menu(const std::string &path, const MenuOptions &options = {});
```

### `onMenuOpened`, `onMenuClosed`, `onMenuAction`

The game's callbacks for every menu, with the menu's name (Lua scripts define onMenuOpened(menu), onMenuClosed(menu) and onMenuAction(menu, name) instead)

```cpp
void onMenuOpened(std::function<void(const std::string &)> callback);
void onMenuClosed(std::function<void(const std::string &)> callback);
void onMenuAction(std::function<void(const std::string &, const std::string &)> callback);
```

### `loadingScreen`

The loading screen (see engine/loadingScreen.h): a document shown when loadScene takes more than a moment, with the load's progress in its data model. loadingScreen(false) turns it off again.

```cpp
void loadingScreen(const LoadingScreenOptions &options);
void loadingScreen(bool enabled = true);
```

## Menu

### `name`, `options`

```cpp
const std::string &name() const;
const MenuOptions &options() const;
```

### `configure`

The options at once (a document that changed is loaded again)

```cpp
void configure(const MenuOptions &options);
```

### `load`

Loads the document now, hidden (open() does it as well); false if it could not be loaded

```cpp
bool load();
```

### `open`

Opens it (on top of the menus open) on its first screen ("main" by default), or on one of the document's screens. Does nothing if it is open or its document could not be loaded.

```cpp
void open(const std::string &screen = {});
```

### `close`, `isOpen`

Closes it, with everything opened above it; the menu below it shows again

```cpp
void close();
bool isOpen() const;
```

### `show`

While open: goes to a screen of the document, as the document's own show('screen') does

```cpp
void show(const std::string &screen);
```

### `screen`

The screen shown now

```cpp
const std::string &screen() const;
```

### `documentPath`

The document in use, as it was given to the UI (empty until it is loaded)

```cpp
const std::string &documentPath() const;
```

### `onOpened`, `onClosed`, `onAction`

This menu's own callbacks, besides the game's (see MenuSystem)

```cpp
void onOpened(std::function<void()> callback);
void onClosed(std::function<void()> callback);
void onAction(std::function<void(const std::string &)> callback);
```

## MenuOptions

```cpp
// How callbacks call it (onMenuAction(menu, name)). Empty: the document's file name without its extension.
std::string name;
// The document, relative to assets/
std::string document;
// Opening pauses the game like F7 (physics, animation, scripts and time stand still); closing gives the pause back
// as it was. Off: the game keeps running underneath the menu.
bool pause = true;
// Opening frees the mouse (and shows the cursor), and closing gives it back to the game as it was
bool freeCursor = true;
// Keys and clicks do not reach the game while it is open
bool blockInput = true;
MenuEscape escape = MenuEscape::Close;
```
