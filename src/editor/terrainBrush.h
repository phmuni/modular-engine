#pragma once
// What the editor's terrain brush (Properties > Terrain) does to the ground, apart from the editor: pure functions of
// the data, so they are tested without a window.

#include "components/terrainData.h"

namespace terrainBrush {

enum class Tool { None, Raise, Lower, Smooth, Flatten, Paint };

struct Dab {
  Tool tool = Tool::None;
  glm::vec2 center{0.0f}; // in samples
  float radius = 8.0f;    // likewise
  float amount = 0.0f;    // Raise and Lower: how far the middle goes, in the data's units; the others: how much of the
                          // way there, 0 to 1
  float target = 0.0f;    // Flatten: the height to go to, in the data's units
  int layer = 0;          // Paint
};

// Changes the ground under the brush, the most in the middle, and touches what it changed. Whether it changed anything.
bool apply(TerrainData &data, const Dab &dab);

// How much of the brush is felt at `distance` from its middle, 0 to 1
float falloff(float distance, float radius);

} // namespace terrainBrush
