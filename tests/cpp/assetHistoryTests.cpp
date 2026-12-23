// The editor's asset history (editor/assetHistory.h): undo and redo of asset edits without ImGui, a drag as one
// step, and the order it shares with the scene's steps (EngineEditing::newestUndoSequence and newestRedoSequence).

#include "describe.h"
#include "editor/assetHistory.h"
#include "engine/engine.h"
#include "testing.h"
#include <string>

namespace {
AssetHistory::Step stepFrom(const std::string &before, const std::string &after, bool dirtyBefore) {
  AssetHistory::Step step;
  step.kind = "ragdoll";
  step.mesh = 7;
  step.asset = "";
  step.before = before;
  step.after = after;
  step.dirtyBefore = dirtyBefore;
  step.dirtyAfter = true;
  return step;
}

// What the editor's apply does: the state it holds, and the dirty flag
struct Editor {
  std::string state = "saved";
  bool dirty = false;
  AssetHistory::Apply apply() {
    return [this](const AssetHistory::Step &step, bool undo) {
      state = std::any_cast<std::string>(undo ? step.before : step.after);
      dirty = undo ? step.dirtyBefore : step.dirtyAfter;
    };
  }
};
} // namespace

TEST_CASE(asset_history_undo_and_redo_restore_the_state_and_the_dirty_flag) {
  AssetHistory history;
  Editor editor;
  history.push(stepFrom("saved", "edit 1", false), 0);
  editor.state = "edit 1";
  editor.dirty = true;
  CHECK_EQ(history.undoCount(), size_t(1));
  CHECK(history.undo(editor.apply()));
  CHECK_EQ(editor.state, std::string("saved"));
  CHECK(!editor.dirty); // back to what the file holds: no star
  CHECK_EQ(history.redoCount(), size_t(1));
  CHECK(history.redo(editor.apply()));
  CHECK_EQ(editor.state, std::string("edit 1"));
  CHECK(editor.dirty);
  CHECK_EQ(history.undoCount(), size_t(1));
  CHECK_EQ(history.redoCount(), size_t(0));
}

TEST_CASE(asset_history_a_drag_is_one_step) {
  AssetHistory history;
  Editor editor;
  history.beginEdit(stepFrom("saved", "", false));
  CHECK(history.editing());
  // Many frames of the drag: only the end is kept
  history.beginEdit(stepFrom("ignored", "ignored", true)); // a second begin during the drag changes nothing
  CHECK(history.commitEdit(std::string("dragged"), true, true, 0));
  CHECK(!history.editing());
  CHECK_EQ(history.undoCount(), size_t(1));
  CHECK(history.undo(editor.apply()));
  CHECK_EQ(editor.state, std::string("saved"));
  // A drag that changed nothing is no step
  history.beginEdit(stepFrom("saved", "", false));
  CHECK(!history.commitEdit(std::string("saved"), false, false, 0));
  CHECK_EQ(history.undoCount(), size_t(0));
}

TEST_CASE(asset_history_a_new_edit_clears_the_redo) {
  AssetHistory history;
  Editor editor;
  history.push(stepFrom("a", "b", false), 0);
  history.undo(editor.apply());
  CHECK_EQ(history.redoCount(), size_t(1));
  history.push(stepFrom("a", "c", false), 0); // another asset edit
  CHECK_EQ(history.redoCount(), size_t(0));
  CHECK(!history.redo(editor.apply()));
}

TEST_CASE(asset_history_a_scene_edit_clears_the_asset_redo) {
  AssetHistory history;
  Editor editor;
  history.push(stepFrom("a", "b", false), 1);
  history.undo(editor.apply());
  CHECK_EQ(history.redoCount(), size_t(1));
  history.sync(1); // no scene edit since: the redo stays
  CHECK_EQ(history.redoCount(), size_t(1));
  history.sync(2); // the scene took a new step
  CHECK_EQ(history.redoCount(), size_t(0));
}

TEST_CASE(asset_history_interleaves_with_scene_steps_newest_first) {
  // Scene edit S1 (engine number 1), ragdoll edit A (taken while the engine was at 1), scene edit S2 (number 2)
  AssetHistory history;
  Editor editor;
  history.push(stepFrom("a", "b", false), 1);
  CHECK(history.nextUndo(2) == AssetHistory::Next::Scene); // S2 is the newest: the scene undoes it
  CHECK(history.nextUndo(1) == AssetHistory::Next::Asset); // after S2 is undone, A is the newest
  CHECK(history.undo(editor.apply()));
  CHECK(history.nextUndo(1) == AssetHistory::Next::Scene); // then S1
  // Redo: the scene's redo of S2 (number 2) is undone last, so the asset step (undone before S2 came back) waits
  CHECK(history.nextRedo(2) == AssetHistory::Next::Asset);
  CHECK(history.redo(editor.apply()));
  CHECK(history.nextRedo(2) == AssetHistory::Next::Scene);
}

TEST_CASE(asset_history_three_edits_undo_newest_first) {
  // Scene S1, ragdoll R, scene S2: three Ctrl+Z, newest first
  AssetHistory history;
  Editor editor;
  uint64_t engineNewestUndo = 1; // S1 is on the scene's stack
  history.push(stepFrom("0", "1", false), 1);
  engineNewestUndo = 2; // S2 taken
  std::string order;
  for (int i = 0; i < 3; ++i) {
    if (history.nextUndo(engineNewestUndo) == AssetHistory::Next::Asset) {
      history.undo(editor.apply());
      order += "R";
    } else {
      order += "S";
      engineNewestUndo -= 1;
    }
  }
  CHECK_EQ(order, std::string("SRS"));
}

TEST_CASE(engine_undo_sequence_numbers_follow_the_scene_steps) {
  // Each scene step gets the next number; undo and redo keep it (the editor orders asset steps by these)
  CHECK_EQ(engine.editing().newestUndoSequence(), uint64_t(0));
  engine.editing().beginCheckpoint();
  engine.create("First", Desc("box"));
  engine.editing().endCheckpoint();
  const uint64_t first = engine.editing().newestUndoSequence();
  CHECK(first > 0);
  engine.editing().beginCheckpoint();
  engine.create("Second", Desc("box"));
  engine.editing().endCheckpoint();
  const uint64_t second = engine.editing().newestUndoSequence();
  CHECK(second > first);
  CHECK_EQ(engine.editing().undoSequence(), second);
  steps.step(1, [&engine]() { engine.editing().undo(); });
  steps.step(1, [&engine, first, second]() {
    CHECK_EQ(engine.editing().newestUndoSequence(), first);
    CHECK_EQ(engine.editing().newestRedoSequence(), second);
    CHECK_EQ(engine.editing().undoSequence(), second); // the counter never goes back
  });
  steps.step(1, [&engine]() { engine.editing().redo(); });
  steps.step(1, [&engine, second]() { CHECK_EQ(engine.editing().newestUndoSequence(), second); });
}
