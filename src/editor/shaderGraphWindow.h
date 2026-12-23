#pragma once
// The editor's Shader Graph window: a .shadergraph.json drawn as nodes, with the selected node's fields, the graph's
// settings and a preview sphere on the right. Edits run live in the scene (ResourceSystem::previewCustomShader) until
// the window closes, and are steps of kind "shadergraph" in the editor's asset history (Ctrl+Z).

#include "editor/shaderGraphView.h"
#include "foundation/ecs/entityManager.h"
#include <string>

class AssetBrowser;
class AssetHistory;
class ComponentManager;
class EditorUISystem;
class Engine;
class SystemManager;

class ShaderGraphWindow {
public:
  ShaderGraphWindow(EditorUISystem &editor, AssetHistory &history, AssetBrowser &assets)
      : m_editor(editor), m_history(history), m_assets(assets) {}

  void open(Engine &engine, const std::string &asset); // asks first about unsaved edits of the one shown
  void close(Engine &engine);                          // drops unsaved edits: the scene goes back to the file
  void toggle(Engine &engine);                         // closes it (asking first about unsaved edits) or shows it
  bool save(Engine &engine);
  bool shown() const { return m_shown; }
  void draw(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager, float uiScale);
  // Shown, or hidden with a question to ask
  bool wantsDrawing() const { return m_shown || m_view.ask != ShaderGraphView::Ask::None; }
  void releaseKeys() { m_keys = false; } // not drawn this frame
  // The canvas has the keyboard (Delete): the editor's own shortcuts leave it alone
  bool ownsKeys() const { return m_keys; }
  // The graph as an undo step, or a redo, leaves it (it compiles and runs again on the window's next draw)
  void restore(const std::string &json);
  bool showing(const std::string &asset) const { return m_view.isOpen() && m_view.asset == asset; }

  ShaderGraphView &view() { return m_view; }
  const ShaderGraphView &view() const { return m_view; }

  // A new graph file in `folder` (relative to the assets), "New Shader Graph.shadergraph.json" or a free name like it;
  // its asset path, or "" when it could not be written
  static std::string createFile(const std::string &folder);

private:
  bool load(Engine &engine, const std::string &asset);
  void sendPreview(Engine &engine, bool now);
  void drawCanvas();
  void drawSidebar(SystemManager &systemManager, ComponentManager &componentManager);
  void drawDialogs(Engine &engine);
  float ui(float size) const { return size * m_uiScale; }

  EditorUISystem &m_editor;
  AssetHistory &m_history;
  AssetBrowser &m_assets;
  ShaderGraphView m_view;
  bool m_shown = false;
  bool m_focus = false; // to the front on its next draw
  bool m_keys = false;
  float m_uiScale = 1.0f; // as of the last draw
};
