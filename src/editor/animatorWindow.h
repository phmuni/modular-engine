#pragma once
// The editor's Animator window (View > Animator): a state machine file as a node graph, edited in place and saved to it
// (editor/animatorDocument.h). Its edits are steps of kind "animator" in the editor's asset history (Ctrl+Z).

#include "editor/animatorDocument.h"
#include "foundation/ecs/entityManager.h"
#include <nlohmann/json.hpp>
#include <string>

class AssetHistory;
class ComponentManager;
class Engine;
class SystemManager;
struct AnimatorFrame;

class AnimatorWindow {
public:
  explicit AnimatorWindow(AssetHistory &history) : m_history(history) {}

  // Opens a file, asking first about unsaved edits of the one shown; `preview` is the entity whose machine the canvas
  // follows (-1 none)
  void open(const std::string &asset, Entity preview);
  void toggle(); // closes it (asking first about unsaved edits) or shows it
  bool shown() const { return m_shown; }
  void draw(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void releaseKeys() { m_keys = false; } // not drawn this frame
  // The canvas or the window has the keyboard: the editor's own shortcuts leave Delete, Ctrl+C... alone
  bool ownsKeys() const { return m_keys; }
  // The running machines take each valid edit (the file's name is the key)
  void syncGraph(Engine &engine);
  // The document as an undo step, or a redo, leaves it
  void restore(const nlohmann::ordered_json &document);

  AnimatorView &view() { return m_view; }
  const AnimatorDocument &document() const { return m_document; }

private:
  void drawWindow(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager);
  void drawToolbar(AnimatorFrame &frame);
  void drawDialogs(Engine &engine); // the unsaved-changes and invalid-save questions (drawn even when hidden)
  void requestClose();
  void keepBefore(); // the document as it is, for the undo step of the next change
  void beginStep();  // when this frame changed it

  AssetHistory &m_history;
  AnimatorDocument m_document;
  AnimatorView m_view;
  bool m_shown = false;
  bool m_wasOpen = false;
  int m_focus = 0; // frames left of bringing it to the front
  bool m_keys = false;
  std::string m_error; // why the last edit, save or open was refused

  enum class Ask { None, Close, Open, Invalid };
  Ask m_ask = Ask::None; // a question the window asks (unsaved edits, an invalid save)
  std::string m_next;    // the file an Open asked for
  Entity m_nextPreview = -1;

  nlohmann::ordered_json m_before; // the document as the last undo step saw it (copied only on change)
  bool m_beforeDirty = false;
  int m_snapRevision = -1;    // the document revision m_before was taken at
  std::string m_invalid;      // what is wrong with the file ("" when it loads), see validate()
  int m_invalidRevision = -1; // the graph revision m_invalid was worked out at
  int m_liveRevision = -1;    // the graph revision the running machines were last given
};
