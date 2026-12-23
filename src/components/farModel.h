#pragma once
// A simple stand-in for a group of models seen from far away (a village, a castle): one mesh with few triangles and
// one texture, so one draw instead of hundreds. EngineEditing::bakeFarModel makes it, as the entity's own Model; it is
// drawn instead of what it stands for when the camera is far, and also while the streaming area those are in is not
// loaded.

#include <cstdint>
#include <string>

struct FarModel {
  // What it stands for: the static models of this streaming area (its scene file), or, with none, those under this
  // entity's parent; without a parent, all the ones of the scene it is in
  std::string area;
  float distance = 150.0f; // how far from the camera it takes their place
  float detail = 0.1f;     // how much of their triangles it keeps, 0 to 1
  int textureSize = 1024;  // of its texture, along its longest side
  // The file made (relative to assets/; empty: not yet), and what it was made of, to tell when that has changed
  std::string bakedPath;
  uint64_t bakedHash = 0;

  bool shown = false; // in the last frame; not saved
};
