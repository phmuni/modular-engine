<!-- Written by tools/generate_api_docs.py from templates/common/lua/types/engine.lua: edit the comments there, not this file. -->

# ui

RmlUi documents (.rml), changed by element id.

### `ui.load(path)`

Loads and shows a document (the same one when loaded again); false if it cannot be loaded. Loaded by an entity script, the document is that entity's and closes with it (unless the game script or another entity also holds it).

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |

Returns `boolean`.

### `ui.unload(path)`

Closes a document ui.load opened (loading it again reads it anew); false if it was not open.

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | The same path ui.load was given |

Returns `boolean`.

### UiModel

A data model's values, as a script holds them (what ui.model returns, and what reading a table in it gives). Reading a number, boolean or string gives it; reading a table gives another reference, so `hud.items[2].name` walks into the model. Writing a value changes the model and the documents that show it update at the next frame. `#` and `ipairs` work on arrays, `pairs` on records (over a copy), `table.insert` and `table.remove` on arrays; nil removes a record's field or an array's last element. A value is a number, boolean, string, a vec3 (the record x, y, z) or a table of them: a table with 1, 2, 3... is an array (an empty one too), one with names is a record. Using a reference after its model was removed is an error.

| Field | Type | |
| --- | --- | --- |
| `[string|integer]` | `any` |  |

### `ui.model(name, values)`

Makes a data model for documents (RmlUi's data binding) and returns it. `values`' fields are the variables the documents can use (`{{ score }}`, `data-if="lives > 0"`, `data-class-hot="hot"`, `data-style-width="fill"`, `data-for="item : items"` with `{{ item.name }}`, `{{ items.size }}`); a field that is a function is an event, called by `data-event-click="buy(item.id, 'pear')"` with the arguments the document gives (numbers, booleans, strings). The names the documents use must be declared here, at the top level; below it a record's fields and an array's elements can come and go freely. A document says `<body data-model="hud">` for the model `"hud"`.

MAKE THE MODEL BEFORE LOADING THE DOCUMENTS THAT USE IT: RmlUi binds a document to its model while it loads, so a document loaded first stays unbound (the engine warns in the log; ui.unload it and ui.load it again). Calling ui.model again for a name that exists (a game script that runs again after Stop) puts the new values and handlers in the same model, which the documents already bound to it keep using. Menus have their own models ("mainMenu", "pause_menu", "loading"): those names are taken (nil, with a warning).

A model an entity script makes goes with the entity, after the documents it opened close; the game script's stays until ui.removeModel. A document that another script keeps open while the model is removed keeps what it shows and stops updating.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |
| `values` | `table` |  |

Returns `UiModel|nil`.

### `ui.findModel(name)`

The model of that name that ui.model made, or nil.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `UiModel|nil`.

### `ui.removeModel(name)`

Removes a model (the documents bound to it keep what they show and stop updating, so close them first); references to it stop working. False if there is no such model.

| Argument | Type | |
| --- | --- | --- |
| `name` | `string` |  |

Returns `boolean`.

### `ui.snapshot(value)`

Copies a model's values (or a table in it) as plain Lua tables and values, with no link to the model.

| Argument | Type | |
| --- | --- | --- |
| `value` | `UiModel` |  |

Returns `any`.

### `ui.loadFont(path, fallback)`

Loads a font file; documents use it by the family name inside the file (Inter, Keep Round and LatoLatin are there already).

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |
| `fallback` | `boolean` (optional) | Also supplies glyphs the other fonts lack (symbols, other scripts). Defaults to false |

Returns `boolean` ok False if the file could not be read.

### PauseMenuOptions

| Field | Type | |
| --- | --- | --- |
| `enabled` | `boolean` (optional) | Escape opens it (default true) |
| `document` | `string` (optional) | The menu's document, relative to assets/. Default: the project's ui/pauseMenu.rml, else the engine's |
| `pause` | `boolean` (optional) | Opening pauses the game like F7 (default true); false: it keeps running under the menu |
| `freeCursor` | `boolean` (optional) | Opening frees the mouse and shows the cursor (default true) |
| `blockInput` | `boolean` (optional) | Keys and clicks do not reach the game while it is open (default true) |
| `escape` | `boolean` (optional) | Escape opens, steps back and closes it (default true); false: only code does |

### `ui.pauseMenu(options)`

The pause menu, as a Menu: `ui.pauseMenu():open("options")`, `ui.pauseMenu():isOpen()`, `ui.pauseMenu():close()`. Without an argument it only returns the Menu (opening works without Escape being enabled). With `true`/`false` it turns Escape on or off with the defaults, with a table it sets the options, and it returns the Menu as well. The document (assets/ui/pauseMenu.rml in a new project) is written against the data model "pause_menu": `settings.<name>`, `labels.<name>`, `enabled.<name>`, `screen`, and the events `set('name', value)`, `step('name', 1)`, `toggle('name')`, `show('screen')`, `back()`, `resume()`, `quit()` and `action('name')`. `action` calls the game script's `onMenuAction("pause", name)`, like any menu's, and the menu opening and closing call `onMenuOpened("pause")` and `onMenuClosed("pause")`. `open('ui/options.rml')` works in it too.

| Argument | Type | |
| --- | --- | --- |
| `options` | `boolean\|PauseMenuOptions` (optional) |  |

Returns `Menu`.

### Menu

A menu: a document shown over the game (see ui.menu).

### `Menu:open(screen)`

Opens it, on top of the menus that are open.

| Argument | Type | |
| --- | --- | --- |
| `screen` | `string` (optional) | The screen to start on, "main" by default |

### `Menu:close()`

Closes it, and everything opened over it; the menu below shows again.

### `Menu:isOpen()`

Returns `boolean`.

### `Menu:show(screen)`

Goes to a screen of the document while it is open (the document's `show('screen')`; `back()` returns).

| Argument | Type | |
| --- | --- | --- |
| `screen` | `string` |  |

### `Menu:name()`

The menu's name: the document's file name without its extension, or the `name` option (what onMenuAction gets).

Returns `string`.

### MenuOptions

screen and closes on the first; "back" only steps back; "quit" quits the game on the first screen; "none" (false) nothing

| Field | Type | |
| --- | --- | --- |
| `name` | `string` (optional) | What onMenuAction(menu, name) calls it. Default: the file's name without .rml |
| `pause` | `boolean` (optional) | Opening pauses the game like F7 (default true); closing gives the pause back as it was |
| `freeCursor` | `boolean` (optional) | Opening frees the mouse and shows the cursor (default true) |
| `blockInput` | `boolean` (optional) | Keys and clicks do not reach the game while it is open (default true) |
| `escape` | `"none"\|"back"\|"close"\|"quit"\|boolean` (optional) | What Escape does on top: "close" (default, true) steps back from a |

### `ui.menu(path, options)`

Makes the menu for a document of the project, opens it and returns it. The document starts with `<body data-model="mainMenu">`, the file's name without .rml (two menus cannot share a document), and has `settings.<name>`, `labels.<name>`, `enabled.<name>`, `screen` and the events `set('name', value)`, `step('name', 1)`, `toggle('name')`, `show('screen')`, `back()`, `close()`, `quit()`, `open('ui/other.rml')` (another menu on top; `back()` returns) and `action('name')`, which calls `onMenuAction(menu, name)` in the game script. Only the menu opened last takes input. Calling it again with other options changes them. Elements are changed by id with ui.text and the rest, once it is opened. Opened by an entity script, the menu is closed when the entity goes (unless the game script or another entity also holds it).

| Argument | Type | |
| --- | --- | --- |
| `path` | `string` | Relative to assets/ |
| `options` | `MenuOptions` (optional) |  |

Returns `Menu`.

### LoadingScreenOptions

| Field | Type | |
| --- | --- | --- |
| `document` | `string` (optional) | Relative to assets/. Default "ui/loading.rml" |
| `delay` | `number` (optional) | Seconds a load takes before the screen appears (default 0.2); a load over by then never shows it |
| `minimumTime` | `number` (optional) | Seconds it stays once shown (default 0.5) |

### `ui.loadingScreen(options)`

Shows a document while a scene loads (engine.loadScene) when that takes more than a moment. `true` takes the defaults, `false` turns it off. The document's data model "loading" has `progress` (0 to 1: the share of the scene's models read, so coarse for a scene with few) and `percent` (0 to 100).

| Argument | Type | |
| --- | --- | --- |
| `options` | `boolean\|LoadingScreenOptions` (optional) | Defaults to true |

### `ui.text(id, value)`

Sets an element's content (the value goes through tostring).

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `value` | `any` |  |

### `ui.show(id, visible)`

Shows or hides an element.

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `visible` | `boolean` |  |

### `ui.class(id, name, on)`

Adds or removes a CSS class of an element.

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `name` | `string` |  |
| `on` | `boolean` |  |

### `ui.style(id, property, value)`

Sets one style property of an element ("color", "#ff0000"; "width", "50%"); "" goes back to the stylesheet's.

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `property` | `string` |  |
| `value` | `string` |  |

### `ui.attribute(id, name, value)`

Sets an attribute of an element ("src" of an image, "value" of an input).

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `name` | `string` |  |
| `value` | `string` |  |

### `ui.onClick(id, handler)`

Calls a function when an element is clicked; false if there is no such element.

| Argument | Type | |
| --- | --- | --- |
| `id` | `string` |  |
| `handler` | `fun()` |  |

Returns `boolean`.

### `ui.click(selector)`

Clicks the first shown element that matches an RCSS selector (`"button.quit"`, `"#play"`, `"[data-event-click*=options]"`), as if the player had: its data-event-click runs. For driving menus from a script (a smoke test); false if nothing shown matches.

| Argument | Type | |
| --- | --- | --- |
| `selector` | `string` |  |

Returns `boolean`.

### `ui.isVisible(selector)`

Whether an element that is shown (not hidden, nor in a hidden document) matches the RCSS selector.

| Argument | Type | |
| --- | --- | --- |
| `selector` | `string` |  |

Returns `boolean`.
