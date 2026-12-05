#include "systems/editor/assetHistory.h"

#include <algorithm>

// Timeline positions: an engine step numbered n sits at 2n, an asset step taken while the engine's counter was n at
// 2n + 1 (after that step, before the next one).
namespace {
uint64_t assetPosition(uint64_t engineCounter) { return 2 * engineCounter + 1; }
uint64_t scenePosition(uint64_t engineNumber) { return 2 * engineNumber; }
} // namespace

void AssetHistory::push(Step step, uint64_t engineCounter) {
  sync(engineCounter);
  step.position = assetPosition(engineCounter);
  m_undo.push_back(std::move(step));
  if (m_undo.size() > kMaxSteps)
    m_undo.erase(m_undo.begin());
  m_redo.clear();
}

void AssetHistory::beginEdit(Step step) {
  if (m_editing)
    return;
  m_pending = std::move(step);
  m_editing = true;
}

bool AssetHistory::commitEdit(std::any after, bool dirtyAfter, bool changed, uint64_t engineCounter) {
  if (!m_editing)
    return false;
  m_editing = false;
  if (!changed)
    return false;
  m_pending.after = std::move(after);
  m_pending.dirtyAfter = dirtyAfter;
  push(std::move(m_pending), engineCounter);
  return true;
}

void AssetHistory::sync(uint64_t engineCounter) {
  if (engineCounter != m_counter) {
    m_redo.clear(); // a scene edit happened: what was undone in the assets is no longer the next thing to redo
    m_counter = engineCounter;
  }
}

AssetHistory::Next AssetHistory::nextUndo(uint64_t engineNewestUndo) const {
  if (!m_undo.empty() && m_undo.back().position > scenePosition(engineNewestUndo))
    return Next::Asset;
  return Next::Scene;
}

AssetHistory::Next AssetHistory::nextRedo(uint64_t engineNewestRedo) const {
  if (m_redo.empty())
    return Next::Scene;
  // The scene's redo is the one undone last of the scene; the assets' is the one undone last of them. The one undone
  // first (smaller position) is the one that comes back first.
  if (engineNewestRedo == 0 || m_redo.back().position < scenePosition(engineNewestRedo))
    return Next::Asset;
  return Next::Scene;
}

bool AssetHistory::undo(const Apply &apply) {
  if (m_undo.empty())
    return false;
  Step step = std::move(m_undo.back());
  m_undo.pop_back();
  apply(step, true);
  m_redo.push_back(std::move(step));
  return true;
}

bool AssetHistory::redo(const Apply &apply) {
  if (m_redo.empty())
    return false;
  Step step = std::move(m_redo.back());
  m_redo.pop_back();
  apply(step, false);
  m_undo.push_back(std::move(step));
  if (m_undo.size() > kMaxSteps)
    m_undo.erase(m_undo.begin());
  return true;
}

void AssetHistory::clear() {
  m_undo.clear();
  m_redo.clear();
  m_editing = false;
}

void AssetHistory::removeKind(const std::string &kind) {
  auto same = [&kind](const Step &step) { return step.kind == kind; };
  m_undo.erase(std::remove_if(m_undo.begin(), m_undo.end(), same), m_undo.end());
  m_redo.erase(std::remove_if(m_redo.begin(), m_redo.end(), same), m_redo.end());
  if (m_editing && m_pending.kind == kind)
    m_editing = false;
}
