#pragma once
// The editor's Behavior Tree window: a .behavior.json drawn from left to right, the root first and the children of each
// node in the order they are tried, with the selected node's fields on the right. It edits a BehaviorDocument; each
// edit without problems runs at once in the characters that use the file (BehaviorSystem::setSource) without touching
// it, and closing without saving gives them the file's version back. While the game plays, the canvas shows where one
// of those characters is. A frame that changed the tree is one undo step of kind "behavior".

#include "editor/behaviorDocument.h"
#include "foundation/ecs/entityManager.h"
#include "systems/ai/behaviorSystem.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

class AssetHistory;
class EditorUISystem;
class Engine;

class BehaviorWindow {
public:
  BehaviorWindow(EditorUISystem &editor, AssetHistory &history) : m_editor(editor), m_history(history) {}

  void open(Engine &engine, const std::string &asset); // asks first about unsaved edits of the one shown
  void close(Engine &engine);                          // drops unsaved edits
  void toggle(Engine &engine);                         // closes it (asking first about unsaved edits) or shows it
  bool save(Engine &engine);
  bool shown() const { return m_shown; }
  void draw(Engine &engine, float uiScale);
  void releaseKeys() { m_keys = false; } // not drawn this frame
  // The canvas has the keyboard (Delete, the arrows, Ctrl+C...): the editor's own shortcuts leave it alone
  bool ownsKeys() const { return m_keys; }
  void restore(const BehaviorDocument::State &state) { m_document.restore(state); }

  BehaviorDocument &document() { return m_document; }
  const BehaviorDocument &document() const { return m_document; }
  // The character whose place in the tree is shown; -1: none runs it
  Entity watched() const { return m_watched; }
  // The middle of a node in the editor's window, and the + that adds a child to it, as of the last draw
  glm::vec2 onScreen(int node) const;
  glm::vec2 plusOnScreen(int node) const;

  // A new tree in `folder` (relative to the assets), "New Behavior.behavior.json" or a free name like it; its asset
  // path, or "" when it could not be written
  static std::string createFile(const std::string &folder);

private:
  enum class Ask { None, Close, Open };
  enum class Fit {
    None,
    Readable,
    Whole
  }; // Readable: from the root on, when the whole tree would be too small to read
  struct Drop { // where a node being dragged would go
    int parent = -1;
    int index = 0;
    int over = -1; // the node under the mouse
    int side = 0;  // -1 before it, 1 after it, 0 into it
  };

  bool load(Engine &engine, const std::string &asset);
  void watchFile(Engine &engine);
  void send(Engine &engine); // the edits, to the characters that run the file
  void watchCharacter(Engine &engine);
  void layOut();
  float place(int node, float x, float top); // returns the bottom of what is under it
  float heightOf(int node) const;

  void drawToolbar(Engine &engine);
  void drawCanvas(Engine &engine);
  void drawLinks();
  void drawNode(int node, bool hovered);
  void drawMenus(Engine &engine);
  Drop dropAt(glm::vec2 point) const;
  void drawDrop(const Drop &drop);
  void pressKeys();
  void drawInspector(Engine &engine);
  void drawField(Engine &engine, int node, const BehaviorField &field);
  bool drawNumber(const char *id, nlohmann::json &value, const std::string &reference);
  void drawSuggestions(Engine &engine, int node, const BehaviorField &field);
  std::vector<std::string> suggestions(Engine &engine, int node, const BehaviorField &field) const;
  void drawValues();
  void drawMemory(Engine &engine);
  void drawDialogs(Engine &engine);
  // An entity that runs the file, for the names of what it has: the one watched, or one of the scene
  Entity example(Engine &engine) const;

  void copy();
  void paste(int node);
  int nodeAt(glm::vec2 point) const;
  glm::vec2 toScreen(glm::vec2 point) const { return m_origin + (point + m_pan) * m_scale; }
  float ui(float size) const { return size * m_uiScale; }

  EditorUISystem &m_editor;
  AssetHistory &m_history;
  BehaviorDocument m_document;
  bool m_shown = false;
  bool m_focus = false; // to the front on its next draw
  bool m_keys = false;
  float m_uiScale = 1.0f; // as of the last draw
  Ask m_ask = Ask::None;
  std::string m_next; // the file an Open asked for
  double m_lookedAt = 0.0;
  bool m_changedOnDisk = false;

  BehaviorDocument::State m_before; // the undo step's, before this frame's change
  unsigned m_beforeRevision = 0;
  unsigned m_sent = 0;

  // The canvas: a point of it is at toScreen(point)
  std::vector<glm::vec2> m_places; // the corner of each node
  unsigned m_laidOut = 0;
  glm::vec2 m_pan{0.0f}, m_origin{0.0f}, m_size{0.0f};
  float m_zoom = 1.0f, m_scale = 1.0f;
  Fit m_fit = Fit::Readable;
  bool m_reveal = false; // brings the selected node in sight
  bool m_follow = true;  // keeps the node the watched character is at in sight
  int m_pressed = -1;    // the node under the mouse when its button went down
  bool m_dragging = false;
  glm::vec2 m_pressedAt{0.0f};
  unsigned m_pressedRevision = 0;
  int m_menuNode = -1;
  bool m_openAdd = false, m_openMenu = false;
  BehaviorDocument::Json m_copied;
  std::string m_newValue; // the name being typed for one

  Entity m_watched = -1;
  Entity m_lastSelected = -1; // the editor's selection, to follow it when it changes
  std::vector<BehaviorSystem::NodeView> m_views;
};
