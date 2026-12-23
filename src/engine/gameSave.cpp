// The game API for what stays between runs: see gameSave.h.

#include "engine/gameSave.h"

#include "engine/engine.h"
#include "engine/gameProgress.h"
#include "foundation/config.h"
#include "foundation/logger.h"

#include "systems/app/timeSystem.h"
#include "systems/scene/saveData.h"

SaveData &GameSave::values() { return m_engine.getSystemManager().getSystem<SaveData>(); }
GameProgress &GameSave::slots() { return m_engine.getSystemManager().getSystem<GameProgress>(); }

bool GameSave::useSlot(int slot) {
  GameProgress &progress = slots();
  if (slot < 1) {
    LOG_W("[Save] useSlot(%d): slots are numbered from 1", slot);
    return false;
  }
  if (slot == progress.slot())
    return true;
  if (m_autosave)
    progress.writeIfChanged(sceneName()); // without autosave, what was not saved is dropped
  if (!progress.useSlot(slot))
    return false;
  m_engine.applySavedProgress();
  return true;
}

bool GameSave::write() {
  const bool data = values().write();
  GameProgress &progress = slots();
  const bool slot = progress.slot() < 1 || progress.write(sceneName());
  return data && slot;
}

std::string GameSave::sceneName() const {
  const EntityManager &entities = m_engine.getEntityManager();
  const EntityManager::Scene *scene = entities.findScene(entities.activeScene());
  return scene && !scene->key.empty() ? EngineConfig::relativePath(scene->key) : std::string();
}

std::string GameSave::sceneNameOf(Entity entity) const {
  const EntityManager &entities = m_engine.getEntityManager();
  const EntityManager::Scene *scene = entities.findScene(entities.sceneOf(entity));
  return scene && !scene->key.empty() ? EngineConfig::relativePath(scene->key) : std::string();
}

void GameSave::updateAutosave() {
  // The save slot writes itself shortly after it changes (Dark Souls style); a test session in the editor does not
  if (!m_autosave || m_engine.editing().isFrozen() || m_engine.editing().isTesting() || slots().slot() < 1 ||
      !slots().isDirty()) {
    m_autosaveWait = 0.0f;
    return;
  }
  m_autosaveWait += m_engine.getSystemManager().getSystem<TimeSystem>().getUnscaledDeltaTime();
  if (m_autosaveWait >= kAutosaveSeconds) {
    slots().write(sceneName());
    m_autosaveWait = 0.0f;
  }
}

void GameSave::writeOnQuit() {
  // Not what an editor test session did (Stop would have thrown that away). With autosave, always (the time played
  // changes without marking the slot changed); without it, quitting is not saving: the game saves at its bonfires
  if (!m_engine.editing().isTesting() && m_autosave && slots().slot() >= 1)
    slots().write(sceneName());
}
