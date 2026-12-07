#pragma once
// Save games: the progress of one playthrough, in numbered slots.
//
// SaveData (save.json) holds what belongs to the game as a whole (best score, options). A slot holds one playthrough:
//  - values the game puts there (souls, the last bonfire, the player's position): set/get;
//  - which scene entities the game destroyed (an enemy killed, an item picked up): Engine::destroyEntity records it
//    on its own while the game runs, for entities with a SaveId, and a scene loaded later comes without them;
//  - a little state per entity that scripts keep (a door opened, a lever pulled): GameEntity::setSavedState, by SaveId.
// respawn() (resting at a bonfire) forgets the destruction and state of the entities marked `respawns`; the game
// loads the scene again to bring them back.
//
// Slot n is the file slot_<n>.json next to save.json (the preferences folder of the game, see SaveData), written
// atomically like it. useSlot picks one and reads it. With Engine::autosave (the default) the engine writes the slot
// by itself about a second after it changes and when the game quits; without it only write() does. Until a slot is chosen nothing is recorded (the engine checks slot() before it does), so a game
// that does not use slots loads its scenes as their files have them, as before. Deterministic runs keep every slot in
// memory.
// Scenes are named in the file by their path relative to the executable's folder (as the game spells them), so the
// files survive the game being moved.

#include "foundation/ecs/systemManager.h"
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class SaveData;

// What save.slots() lists: a slot that has a file (or, in memory only, was written)
struct SaveSlotInfo {
  int slot = 0;
  std::string scene;     // the active scene when it was written
  double savedAt = 0.0;  // seconds since 1970 (UTC)
  double playTime = 0.0; // seconds played in it
};

class GameProgress : public BaseSystem {
public:
  explicit GameProgress(SaveData &saveData);
  ~GameProgress() override;

  // Picks slot n (1 or more) and reads it; a slot with no file yet starts empty. Changes not written to the slot in
  // use before are dropped (Engine::useSaveSlot writes them first). False for a slot below 1.
  bool useSlot(int slot);
  // The slot in use, 0 for none
  int slot() const;
  // The slots that exist, by number
  std::vector<SaveSlotInfo> slots() const;
  // Deletes the slot's file; when it is the one in use, its progress starts over (still in that slot)
  bool deleteSlot(int slot);
  // Throws away what changed since the slot was last read or written and reads it again (the editor's Stop)
  void reload();
  // Back to `slot` (0: none) as last written, whatever slot is in use now (the editor's Stop, after a switch)
  void reopen(int slot);

  // The slot's own values
  void set(const std::string &key, const nlohmann::json &value);
  nlohmann::json get(const std::string &key) const; // null when missing
  bool has(const std::string &key) const;
  void remove(const std::string &key);

  // Scene entities, by scene (as named in the file) and SaveId
  void markDestroyed(const std::string &scene, const std::string &id, bool respawns);
  bool isDestroyed(const std::string &scene, const std::string &id) const;
  std::vector<std::string> destroyedIn(const std::string &scene) const;
  void setState(const std::string &scene, const std::string &id, bool respawns, const std::string &key,
                const nlohmann::json &value); // null forgets the key
  nlohmann::json state(const std::string &scene, const std::string &id, const std::string &key) const;
  // Forgets the destruction and state of every entity marked `respawns`
  void respawn();

  // Time played, counted by the engine while the game runs; kept with the slot
  void addPlayTime(double seconds);
  double playTime() const;

  // Writes the slot in use (nothing, returning false, when none is chosen); `scene` is noted as where it was saved
  bool write(const std::string &scene);
  void writeIfChanged(const std::string &scene);
  bool isDirty() const;

  // The whole slot as it would be written, for tests and tools
  const nlohmann::json &data() const;

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};
