#pragma once
// The game API for UI: changing the elements of the documents a game loaded, by id. Lua's `ui` table is this class
// (see scripting/lua), reached from C++ as engine.ui(). Anything not covered here is RmlUi itself:
// engine.uiContext() and engine.loadUIDocument() give the raw objects, and data models bind to those.
//
// Every call that names an element does nothing when there is none (a document not loaded yet, a typo).

#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "systems/ui/uiModel.h"
#include <functional>
#include <memory>
#include <string>

class Engine;
namespace Rml {
class ElementDocument;
}

class GameUI {
public:
  explicit GameUI(Engine &engine);
  ~GameUI();
  GameUI(const GameUI &) = delete;
  GameUI &operator=(const GameUI &) = delete;

  // Data binding for the game's own documents (see systems/ui/uiModel.h): a model named like the document's
  // <body data-model="hud"> lets it show `{{ score }}`, `data-if`, `data-class-*` and `data-for` over what the game
  // writes, and call the game's `events` (data-event-click="buy(item.id)"). `initial` is a record whose top-level
  // fields are the variables the documents may use. Make the model BEFORE loading the documents that use it: RmlUi
  // binds a document to its model while it loads, and a document that loaded first stays unbound (load() warns;
  // unload() and load() it again). Making a model that exists (a game script that runs again after Stop) puts the new
  // values and handlers in the same model, which the documents already bound to it keep using. Null, with a warning, if
  // the name is taken by a menu's or another's model, or there is no UI.
  std::shared_ptr<UiModel> model(const std::string &name, const ModelValue &initial, UiModel::Events events = {});
  // The model of that name that model() made, or null
  std::shared_ptr<UiModel> findModel(const std::string &name) const;
  // Removes a model: the documents bound to it keep what they show but stop updating (close them first). Whatever
  // still holds the UiModel finds it empty of effect; false if there is no such model.
  bool removeModel(const std::string &name);

  // Loads an RML document (path relative to assets/) and shows it. A document is loaded once: loading it again just
  // shows the same one, so a game script that runs again (after Stop) does not stack copies. False if it failed.
  bool load(const std::string &path);
  // Closes a document load() opened and forgets it (loading it again reads it anew); false if it was not open. For a
  // game whose scene goes away, its HUD with it.
  bool unload(const std::string &path);
  // Whether load() opened the document and unload() has not closed it
  bool isLoaded(const std::string &path) const;

  // Loads a font file (path relative to assets/); documents use it by the family name inside the file. With `fallback`
  // it also serves glyphs the other fonts lack (symbols, other scripts). False if the file could not be read.
  bool loadFont(const std::string &path, bool fallback = false);

  // Sets an element's content: a string, or a number written plainly (12, 1.5)
  void text(const std::string &id, const std::string &value);
  void text(const std::string &id, int value);
  void text(const std::string &id, double value);
  // Shows or hides it (display: none), keeping its place in the document
  void show(const std::string &id, bool visible);
  // Adds or removes a CSS class, to restyle it from the document's RCSS
  void setClass(const std::string &id, const std::string &name, bool on);
  // One RCSS property ("color", "#ff0000"; "width", "50%"); an empty value goes back to the stylesheet's
  void style(const std::string &id, const std::string &property, const std::string &value);
  // An attribute ("src" of an image, "value" of an input)
  void attribute(const std::string &id, const std::string &name, const std::string &value);
  // Calls the handler whenever the element is clicked; false if there is no such element
  // `owner` is the entity whose script added the handler (-1: the game's): dropClicks removes its handlers when that
  // entity goes away (see ScriptSystem).
  bool onClick(const std::string &id, std::function<void()> handler, int owner = -1);
  // Clicks the first element that is shown and matches an RCSS selector ("button.quit", "#play",
  // "[data-event-click*=options]"), as if the player had: its data-event-click runs. For driving a game's menus from a
  // script (smoke tests); false if nothing shown matches.
  bool click(const std::string &selector);
  // Whether an element that is shown (not hidden, nor in a hidden document) matches the selector
  bool isVisible(const std::string &selector);

  // The pause menu (see engine/pauseMenu.h): a document of the project's, which Escape opens once enabled. It is a
  // Menu (named "pause"): pauseMenu().open("options"), pauseMenu().isOpen(), close(); that works without Escape being
  // enabled. With no argument nothing about it changes. pauseMenu(true) takes the defaults; the options choose the
  // document, whether it pauses the game, frees the cursor, blocks the game's input, and whether Escape opens it.
  // Each also returns the Menu, whose onOpened, onClosed and onAction take the game's callbacks for this menu
  // (pauseMenu().onAction(...)); onMenuAction below gets it too, with "pause".
  Menu &pauseMenu();
  Menu &pauseMenu(bool enabled);
  Menu &pauseMenu(const PauseMenuOptions &options);

  // Menus (see engine/menu.h): any document of the project shown over the game, with options for pausing, the cursor,
  // the game's input and Escape. Makes the menu for that document (calling it again with other options changes them),
  // opens it, and returns it: close(), isOpen(), show("screen"), open() again later. A button of the document with
  // action('name') reaches the game's callback below, or onMenuAction(menu, name) in a Lua game script. The menu's
  // name is the file's without its extension unless options.name says otherwise.
  Menu &menu(const std::string &path, const MenuOptions &options = {});
  // The game's callbacks for every menu, with the menu's name (Lua scripts define onMenuOpened(menu),
  // onMenuClosed(menu) and onMenuAction(menu, name) instead)
  void onMenuOpened(std::function<void(const std::string &)> callback);
  void onMenuClosed(std::function<void(const std::string &)> callback);
  void onMenuAction(std::function<void(const std::string &, const std::string &)> callback);

  // The loading screen (see engine/loadingScreen.h): a document shown when loadScene takes more than a moment, with
  // the load's progress in its data model. loadingScreen(false) turns it off again.
  void loadingScreen(const LoadingScreenOptions &options);
  void loadingScreen(bool enabled = true);

private:
  friend class Engine;
  friend class ScriptOwnership;

  // Once a frame: finishes the removals of models that were removed inside their own event handlers
  void update();
  // What the game did by id to a document, again: its file was saved, and its elements are new ones
  void reapply(Rml::ElementDocument &document);
  // Removes every click handler added with that owner
  void dropClicks(int owner);

  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
