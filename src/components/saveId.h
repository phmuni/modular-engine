#pragma once
// SaveId: what a scene entity is called in save games (see systems/gameProgress.h).
//
// Each entity a scene file holds has a short id, written next to its name ("id": "3f9c1a2b"), so a save slot can say
// "the chest 3f9c1a2b of scenes/castle.json was opened" and find that chest again whatever it is renamed or moved to.
// Ids are unique within their scene file. Loading gives one to an entity whose file has none (the same id every time
// the same file loads, from its name and how many before it share the name), and saving a scene writes it down; an
// entity the editor creates gets a random one when its scene is saved. Copies (duplicate, paste) get new ones. What
// the game creates while it runs has none, and save games do not track it.
//
// `respawns`: the entity comes back when the game calls GameProgress::respawn (resting at a bonfire): its destruction
// and its saved state are forgotten. Without it, an entity the game destroyed stays gone for good in that slot (a
// picked-up item, a boss).

#include <string>

struct SaveId {
  std::string id;
  bool respawns = false;
};
