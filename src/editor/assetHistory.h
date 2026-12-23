#pragma once
// Undo for the editor's asset edits (the ragdoll overrides of a model's file, and the World window's streaming world),
// interleaved with the scene's undo (EngineEditing::undo). The scene's steps are numbered by the engine
// (EngineEditing::newestUndoSequence); an asset step remembers the engine's counter when it was taken, so the newest of
// the two undoes first and redo follows the same order. Asset edits do not touch the files: undo restores the state in
// memory (and the dirty flag), Save writes it. Nothing here knows ImGui or the engine: the editor applies the steps
// through a callback, so tests can drive it on its own.

#include <any>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class AssetHistory {
public:
  static constexpr size_t kMaxSteps = 50; // like the scene's kMaxUndoSteps

  struct Step {
    std::string kind;                             // "ragdoll" or "world"
    uint32_t mesh = 0;                            // ragdoll: the model's mesh
    std::string asset;                            // ragdoll: the file in use ("" the model's own)
    std::any before, after;                       // the state either side of the edit, as the editor keeps it
    bool dirtyBefore = false, dirtyAfter = false; // whether the file had edits not saved yet
    uint64_t position = 0;                        // where it is in the timeline (set by the history; see nextUndo)
  };
  // Applies a step to the editor's state: undo restores `before`, redo `after`
  using Apply = std::function<void(const Step &step, bool undo)>;
  enum class Next { Scene, Asset };

  // Records an edit already made. `engineCounter` is EngineEditing::undoSequence() at that moment. Clears the asset
  // redo.
  void push(Step step, uint64_t engineCounter);

  // A widget drag is one step: beginEdit keeps the state before its first change, commitEdit (when the drag ends)
  // pushes one step if `changed`. Returns whether a step was pushed.
  void beginEdit(Step step);
  bool editing() const { return m_editing; }
  bool commitEdit(std::any after, bool dirtyAfter, bool changed, uint64_t engineCounter);
  void cancelEdit() { m_editing = false; }
  // The step a drag is building (valid while editing())
  const Step &pending() const { return m_pending; }

  // A scene edit (a new engine step) since the history last looked drops the asset redo, as it drops the scene's
  void sync(uint64_t engineCounter);

  // Which history Ctrl+Z / Ctrl+Y applies to, given the engine's newest undo and redo numbers (0: none)
  Next nextUndo(uint64_t engineNewestUndo) const;
  Next nextRedo(uint64_t engineNewestRedo) const;
  // Applies the newest asset step (undo or redo); false when there is none
  bool undo(const Apply &apply);
  bool redo(const Apply &apply);

  void clear();
  // Drops the steps of one kind (the Animator window's steps when another file opens or the window closes)
  void removeKind(const std::string &kind);
  size_t undoCount() const { return m_undo.size(); }
  size_t redoCount() const { return m_redo.size(); }

private:
  std::vector<Step> m_undo, m_redo; // newest last
  uint64_t m_counter = 0;           // the engine's counter as of the last look
  bool m_editing = false;
  Step m_pending;
};
