// Undo and redo in the editor: the scene's own steps (Engine) and those of the asset files edited in its panels
// (editor/assetHistory.h), whichever is newer.

#include "editor/editorUISystem.h"

#include "engine/engine.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/render/resourceSystem.h"
#include <ImGuizmo.h>
#include <any>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

// An asset drag (or click) ends when no widget is held and no gizmo is dragged: that is its one undo step. Done once a
// frame, after every panel and gizmo, so it closes even when the panel that opened it is no longer drawn (another
// selection, the window closed), with the state of the asset the step is about. A new edit, like a new scene edit, is
// then the newest thing in the history: what was undone in the scene can no longer be redone.
void EditorUISystem::commitAssetEdit(Engine &engine) {
  if (!m_assetHistory.editing() || ImGui::IsAnyItemActive() || ImGuizmo::IsUsing())
    return;
  const AssetHistory::Step &step = m_assetHistory.pending();
  bool pushed = false;
  if (step.kind == "ragdoll") {
    auto &ragdolls = engine.getSystemManager().getSystem<RagdollSystem>();
    pushed = m_assetHistory.commitEdit(ragdolls.overridesOf(step.mesh, step.asset),
                                       m_ragdollDirty.count(ragdollKey(step.mesh, step.asset)) > 0, true,
                                       engine.editing().undoSequence());
  } else if (step.kind == "material") {
    auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    pushed = m_assetHistory.commitEdit(resources.materialFileJson(step.asset), m_materials.dirty(step.asset), true,
                                       engine.editing().undoSequence());
  } else if (step.kind == "animator" && m_animator.document().isOpen()) {
    pushed = m_assetHistory.commitEdit(m_animator.document().document(), m_animator.document().dirty(), true,
                                       engine.editing().undoSequence());
  } else if (step.kind == "shadergraph" && m_shaderGraph.showing(step.asset)) {
    pushed = m_assetHistory.commitEdit(m_shaderGraph.view().json(), m_shaderGraph.view().dirty(), true,
                                       engine.editing().undoSequence());
  } else if (step.kind == "ui" && m_ui.document().asset() == step.asset) {
    pushed = m_assetHistory.commitEdit(m_ui.document().state(), m_ui.document().dirty(),
                                       !(m_ui.document().state() == std::any_cast<UiDocument::State>(step.before)),
                                       engine.editing().undoSequence());
  } else if (step.kind == "behavior" && m_behavior.document().asset() == step.asset) {
    pushed = m_assetHistory.commitEdit(
        m_behavior.document().state(), m_behavior.document().dirty(),
        !(m_behavior.document().state() == std::any_cast<BehaviorDocument::State>(step.before)),
        engine.editing().undoSequence());
  } else {
    m_assetHistory.cancelEdit();
  }
  if (pushed)
    engine.editing().clearRedo();
}

// Ctrl+Z / Ctrl+Y and the Undo / Redo buttons: the newest of the asset edits and the scene's edits goes first
void EditorUISystem::undoOrRedo(Engine &engine, bool redo) {
  if (engine.editing().isTesting())
    return; // like the scene's undo: the snapshot taken at Play brings the scene back on Stop
  m_assetHistory.sync(engine.editing().undoSequence());
  const AssetHistory::Apply apply = [this, &engine](const AssetHistory::Step &step, bool undo) {
    applyAssetStep(engine, step, undo);
  };
  if (redo) {
    if (m_assetHistory.nextRedo(engine.editing().newestRedoSequence()) == AssetHistory::Next::Asset)
      m_assetHistory.redo(apply);
    else
      engine.editing().redo();
  } else if (m_assetHistory.nextUndo(engine.editing().newestUndoSequence()) == AssetHistory::Next::Asset) {
    m_assetHistory.undo(apply);
  } else {
    engine.editing().undo();
  }
}

// Puts an asset step's state back in memory (the files are not touched: Save writes them)
void EditorUISystem::applyAssetStep(Engine &engine, const AssetHistory::Step &step, bool undo) {
  const bool dirty = undo ? step.dirtyBefore : step.dirtyAfter;
  if (step.kind == "shadergraph") {
    if (m_shaderGraph.showing(step.asset))
      m_shaderGraph.restore(std::any_cast<std::string>(undo ? step.before : step.after));
    return;
  }
  if (step.kind == "ui") {
    if (m_ui.document().asset() == step.asset)
      m_ui.restore(std::any_cast<UiDocument::State>(undo ? step.before : step.after));
    return;
  }
  if (step.kind == "behavior") {
    if (m_behavior.document().asset() == step.asset)
      m_behavior.restore(std::any_cast<BehaviorDocument::State>(undo ? step.before : step.after));
    return;
  }
  if (step.kind == "animator") {
    m_animator.restore(std::any_cast<nlohmann::ordered_json>(undo ? step.before : step.after));
    return;
  }
  if (step.kind == "material") {
    // A material file's shared material, as it was in memory; every part using the file follows
    engine.getSystemManager().getSystem<ResourceSystem>().setMaterialFileJson(
        step.asset, std::any_cast<nlohmann::json>(undo ? step.before : step.after));
    m_materials.setDirty(step.asset, dirty);
    return;
  }
  if (step.kind == "ragdoll") {
    const nlohmann::json state = std::any_cast<nlohmann::json>(undo ? step.before : step.after);
    engine.getSystemManager().getSystem<RagdollSystem>().setOverrides(step.mesh, state, step.asset);
    const std::string key = ragdollKey(step.mesh, step.asset);
    if (dirty)
      m_ragdollDirty.insert(key);
    else
      m_ragdollDirty.erase(key);
  }
}
