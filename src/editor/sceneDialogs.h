#pragma once
// What the editor does with scene files (new, open, save, rename, duplicate, take an area out) and the questions it
// asks on the way: about unsaved changes, about names, and before the window closes. None of it does anything while a
// test is running: the play snapshot owns the scene then.

#include "foundation/ecs/entityManager.h"
#include <string>
#include <vector>

class AssetBrowser;
class AssetHistory;
class EditorUISystem;
class Engine;

class SceneDialogs {
public:
  SceneDialogs(EditorUISystem &editor, AssetHistory &history, AssetBrowser &assets)
      : m_editor(editor), m_history(history), m_assets(assets) {}

  static constexpr const char *kTestingTip = "Not while a test is running: Stop first (the scene is restored then)";

  // New and Open replace every open scene; Add opens one more next to them (nothing is lost, so nothing is asked);
  // Unload closes one open scene, asking first if it has unsaved changes.
  struct Action {
    enum class Kind { None, New, Open, Add, Unload } kind = Kind::None;
    std::string path; // relative to the executable, as scene lists write it
  };
  // One that would lose unsaved changes asks first
  void request(Engine &engine, Action::Kind kind, const std::string &path = std::string());
  bool pending() const { return m_pending.kind != Action::Kind::None; }
  void askOpen() { m_openRequest = true; } // the Open Scene dialog

  // Writes every scene with unsaved changes to its file, and the active one always; an active scene without a file
  // opens Save As
  void save(Engine &engine);
  void askSaveAs() { m_saveAs.request = true; }
  // Save As: names a scene with no file yet, or saves a copy of a saved one under another name (and opens it)
  void askSaveAsOrCopy(Engine &engine);
  // Writes assets/scenes/<name>.json (see sceneFiles::fileName); false, with the reason in `error`, when the name is
  // not a plain file name or the write fails. The file is overwritten: the dialog asks before.
  bool saveAs(Engine &engine, const std::string &name, std::string *error);
  // Saves the active scene under another name in its folder, and goes on with that copy; false if the name is taken
  bool duplicate(Engine &engine, const std::string &name, std::string *error);
  // The dialog that asks for the new name of a scene (or an area), or of the copy of the active scene
  void askRename(const std::string &path) { m_name.open(path, false); }
  void askDuplicate(const std::string &path) { m_name.open(path, true); }
  bool naming() const { return !m_name.path.empty(); }

  // Takes an area out of the active scene and unloads it (asking about unsaved changes first). Its file stays.
  void deleteArea(Engine &engine, const std::string &scene);
  void deleteAreaLater(const std::string &scene) { m_areaToDelete = scene; } // the list of areas is being drawn
  void deleteRequestedArea(Engine &engine);

  // The last scenes opened or saved, newest first (kept in imgui.ini)
  std::vector<std::string> &recent() { return m_recent; }
  const std::vector<std::string> &recent() const { return m_recent; }
  void remember(const std::string &path);

  // The engine's quit guard: with something unsaved (and Quit not chosen yet) opens the "Quit without saving?" question
  // and returns true, so the window stays open
  bool askBeforeQuit(Engine &engine);
  bool quitPromptOpen() const { return m_quitPrompt; }

  void editingAreaOf(const std::string &parent) { m_editingAreaParent = parent; } // the next Open is one of its areas
  // The name of the scene the active one is an area of, for the title; "" when it is a scene of its own
  std::string parentOfActive(const EntityManager::Scene *active);

  void draw(Engine &engine);

private:
  static std::string findParentScene(const std::string &areaPath);
  void forgetParent();
  void perform(Engine &engine, const Action &action);
  // Saves every open scene with unsaved changes that has a file; false if one has no file yet, or a write failed
  bool saveDirty(Engine &engine);
  bool saveOne(Engine &engine, const std::string &scene);
  void removeArea(Engine &engine, const std::string &scene);
  void drawUnsavedQuestion(Engine &engine);
  void drawQuit(Engine &engine);
  void drawOpen(Engine &engine);
  void drawOpenArea(Engine &engine);
  void drawSaveAs(Engine &engine);
  void drawName(Engine &engine);

  EditorUISystem &m_editor;
  AssetHistory &m_history;
  AssetBrowser &m_assets;

  Action m_pending;     // asked for while the scene has unsaved changes: the dialog decides
  Action m_afterSaveAs; // what to do once Save As has written the file (it was "Save and ...")
  std::vector<std::string> m_recent;

  bool m_openRequest = false;
  std::vector<std::string> m_openFiles; // the Open Scene dialog's list, read as it opens
  struct {
    std::string path;   // an area file opened directly: asks whether to open its parent scene
    std::string parent; // the scene that lists it
  } m_openArea;

  std::string m_editingAreaParent; // the parent scene's stem when editing an area alone
  std::string m_parentKey;         // the active scene m_parentStem was looked up for
  std::string m_parentStem;        // from findParentScene (forgotten on save and open)

  struct {
    bool request = false; // to be opened at the next frame
    char name[128] = "";
    std::string overwrite; // the name waiting for the overwrite confirmation
    std::string error;
  } m_saveAs;

  struct NameDialog {
    std::string path; // "" while it is closed
    bool duplicate = false;
    bool request = false;             // to be opened
    std::vector<std::string> scripts; // after a rename: those with the old name, shown until OK
    char name[128] = "";
    std::string error;

    void open(const std::string &scene, bool copy) {
      *this = NameDialog();
      path = scene;
      duplicate = copy;
      request = true;
    }
  } m_name;

  std::string m_deletingArea; // deleteArea: goes from the scene's list once its unload goes ahead
  std::string m_areaToDelete; // see deleteAreaLater

  bool m_quitPrompt = false; // the question is open
  bool m_quitConfirmed = false;
};
