#pragma once
// The editor's UI window: a .rml of the game drawn as the game draws it, with its elements in a tree, the selected
// one's content and style on the right, and boxes to drag on the canvas. It edits the text of the .rml and of the .rcss
// it links (editor/uiDocument.h), so a file is worked on here and by hand alike. Edits are steps of kind "ui" in the
// editor's asset history (Ctrl+Z); Save writes the files, and the game shows them at once (GameUISystem).

#include "editor/uiDocument.h"
#include "gpu/gpu.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class AssetHistory;
class EditorUISystem;
class Engine;
class UiPreview;

class UiWindow {
public:
  UiWindow(EditorUISystem &editor, AssetHistory &history) : m_editor(editor), m_history(history) {}

  void open(const std::string &asset); // asks first about unsaved edits of the one shown
  void close(Engine &engine);          // drops unsaved edits
  void toggle(Engine &engine);         // closes it (asking first about unsaved edits) or shows it
  bool save();
  bool shown() const { return m_shown; }
  // The canvas, before anything else of the frame is drawn
  void drawPreview(Engine &engine);
  void draw(Engine &engine, float uiScale);
  // Shown, or hidden with a question to ask
  bool wantsDrawing() const { return m_shown || m_ask != Ask::None; }
  void releaseKeys() { m_keys = false; } // not drawn this frame
  // The canvas or the tree has the keyboard (Delete, the arrows, Ctrl+C...): the editor's own shortcuts leave it alone
  bool ownsKeys() const { return m_keys; }
  // The document as an undo step, or a redo, leaves it
  void restore(const UiDocument::State &state) { m_document.restore(state); }

  UiDocument &document() { return m_document; }
  const UiDocument &document() const { return m_document; }
  // Where a point of the document is in the editor's window, as of the last draw
  glm::vec2 onScreen(glm::vec2 point) const { return m_origin + point * m_zoom; }

  // A new document in `folder` (relative to the assets), "New UI.rml" or a free name like it; its asset path, or ""
  // when it could not be written
  static std::string createFile(const std::string &folder);

  // A length with `pixels` more ("12dp", "50%"), in its own unit; `whole` is what 100% of it is. In dp for what is not
  // one number ("auto").
  static std::string lengthened(const std::string &length, float pixels, float density, float whole);

private:
  enum class Ask { None, Close, Open };
  enum class Copying { Copy, Cut };
  // A box being moved or resized: the properties that do it, as they were
  struct Edge {
    UiDocument::Place place;
    std::string property, value;
    int axis = 0;
    float sign = 1.0f;
    float whole = 0.0f;
  };
  struct Drag {
    bool on = false;
    bool moved = false; // past the few pixels that are still a click
    glm::vec2 from{0.0f};
    int clicked = -1; // what is selected if it was only a click
    std::vector<Edge> edges;
    UiDocument::State start;
  };

  bool load(const std::string &asset);
  void sync(Engine &engine); // the preview after an edit
  UiPreview *preview(Engine &engine) const;
  void watchFiles();
  std::vector<UiDocument::Place> rules(const UiPreview &preview, const std::string &state) const;
  bool shows(int element) const; // on the canvas: not hidden, and of the screen chosen

  void drawToolbar(Engine &engine);
  void drawTree(const UiPreview &preview);
  void drawTreeRow(int element);
  void drawAddMenu(int parent, int index, const std::string &style);
  void drawElementMenu(int element);
  void drawCanvas(UiPreview &preview);
  std::vector<std::pair<glm::ivec2, glm::vec2>> handles(glm::vec2 low, glm::vec2 high) const;
  void drawBoxes(UiPreview &preview, int hovered);
  void startDrag(const UiPreview &preview, glm::vec2 point, glm::ivec2 handle);
  void continueDrag(const UiPreview &preview, glm::vec2 point);
  void pressKeys(const UiPreview &preview);
  void copy(Copying how);
  void paste();
  void addPicture(int parent, int index, const std::string &asset);
  void drawInspector(UiPreview &preview);
  void drawElementFields(int element);
  void drawPlaces(const UiPreview &preview, int element);
  void drawProperties(const UiPreview &preview, int element);
  void drawDialogs(Engine &engine);
  float ui(float size) const { return size * m_uiScale; }

  EditorUISystem &m_editor;
  AssetHistory &m_history;
  UiDocument m_document;
  bool m_shown = false;
  bool m_focus = false; // to the front on its next draw
  bool m_keys = false;
  float m_uiScale = 1.0f; // as of the last draw
  Ask m_ask = Ask::None;
  std::string m_next; // the document an Open asked for
  double m_lookedAt = 0.0;
  bool m_changedOnDisk = false;

  UiDocument::State m_before; // the undo step's, before this frame's change
  unsigned m_beforeRevision = 0;

  // The preview: what it was loaded from
  bool m_stale = true;
  unsigned m_loaded = 0;
  int m_loadedSelection = -1;
  gpu::Texture m_texture;

  // The canvas: a point of the document is at m_origin + point * m_zoom
  int m_size = 0;    // of kSizes
  int m_density = 0; // of kDensities
  glm::vec3 m_background{0.16f, 0.17f, 0.19f};
  std::string m_screen; // of a menu
  glm::vec2 m_pan{0.0f}, m_origin{0.0f};
  float m_zoom = 1.0f;
  bool m_fit = true;
  glm::vec2 m_menuAt{0.0f}; // where the canvas's menu was asked for
  Drag m_drag;

  // The inspector
  std::string m_state;                      // the one looked at: "hover"; empty for none
  std::optional<UiDocument::Place> m_place; // chosen by hand for the selected element
  int m_placeOf = -1;
  std::string m_newRule, m_newName, m_newValue;
  std::string m_copied;  // the elements copied, as text
  bool m_reveal = false; // the selected one in the tree
};
