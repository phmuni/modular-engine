#pragma once
// The game API for what stays between runs: the saved values and the numbered save slots with their autosave. Lua's
// `save` table is this class (see scripting/lua), reached from C++ as engine.save().

#include "foundation/ecs/entityManager.h"
#include <string>

class Engine;
class GameProgress;
class SaveData;

class GameSave {
public:
  explicit GameSave(Engine &engine) : m_engine(engine) {}

  // Progress and settings that stay between runs, whatever the slot (see SaveData and Engine::setGameName)
  SaveData &values();

  // Save games (engine/gameProgress.h): one playthrough per numbered slot, with the slot's own values, the scene
  // entities the game destroyed (recorded by GameEntity::destroy while the game runs; scenes loaded later come without
  // them) and per-entity state (GameEntity::setSavedState). slots() is the slot in use. Until a game picks a slot
  // nothing is recorded.
  GameProgress &slots();

  // Picks the slot (from 1) and reads it; with autosave the one in use is written first if it changed, without it
  // its unsaved changes are dropped. With the game running, the
  // entities the slot says were destroyed leave the open scenes too (pick the slot before loading the level: the
  // ones another slot destroyed do not come back). False for a slot below 1.
  bool useSlot(int slot);

  // Autosave, on by default: the slot saves itself as in Dark Souls, written within kAutosaveSeconds (real time,
  // while the game runs) of a change, and when the game quits. Off: only write() writes it (bonfires,
  // checkpoints), and quitting or switching slots without saving loses what changed since. An editor test session
  // (Play) never autosaves: Stop throws its progress away.
  static constexpr float kAutosaveSeconds = 1.0f;
  void setAutosave(bool enabled) { m_autosave = enabled; }
  bool autosave() const { return m_autosave; }

  // Writes the saved data (save.json) and the slot in use, noting the active scene in the slot; true if both worked
  // (no slot in use counts as worked)
  bool write();

private:
  friend class Engine; // autosaves each frame and when the game quits
  friend class EngineEditing;
  friend class GameEntity; // GameEntity::setSavedState and savedState

  // The name scenes have in save slots: the active scene's file, relative to the executable's folder ("" for none)
  std::string sceneName() const;
  // The same for the scene an entity belongs to ("" for a runtime entity, or a scene with no file yet)
  std::string sceneNameOf(Entity entity) const;

  void updateAutosave(); // once a frame
  void writeOnQuit();

  Engine &m_engine;
  float m_autosaveWait = 0.0f; // real seconds since the slot changed, toward the next autosave
  bool m_autosave = true;
};
