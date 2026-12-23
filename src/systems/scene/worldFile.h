#pragma once
// World files: the scenes a streamed world is made of and where each one is. StreamingSystem runs one; the scene files
// of format v2 name one, which the serializer reads.
//
// A world file (assets/worlds/<name>.json) says which scenes there are and where:
//   { "loadDistance": 40, "unloadDistance": 60,
//     "always": ["scenes/hub.json"],
//     "areas": [ { "scene": "scenes/area_a.json",
//                  "bounds": { "min": [-20, -2, -60], "max": [20, 12, -20] },
//                  "loadDistance": 50, "unloadDistance": 70 } ] }
// `always` scenes are loaded when streaming starts and never streamed out. An area's distances default to the top-level
// ones; unloadDistance must be greater than loadDistance (the gap is the hysteresis that keeps an area from flickering
// at the edge). Engine::sceneBounds gives the bounds of a scene to put in `bounds`. With "autoBounds": true (and
// "margin", 2 by default) the editor fits the box to the scene while the scene is loaded, and writes it.

#include "foundation/ecs/entityManager.h" // AreaLoadMode
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <vector>

enum class StreamingState { Unloaded, Loading, Loaded, Unloading };
const char *streamingStateName(StreamingState state);

// An area of the scene/world as streaming sees it now
struct StreamingArea {
  std::string scene; // as the scene/world file spells it
  AreaLoadMode load = AreaLoadMode::Distance;
  StreamingState state = StreamingState::Unloaded;
  float distance = 0.0f; // from the focus to the box (0 inside it); -1 when there is no focus or no bounds
  bool hasBounds = true;
  glm::vec3 min{0.0f}, max{0.0f};
  float loadDistance = 0.0f, unloadDistance = 0.0f;
  bool ownDistances = false; // the file gives this area its own distances (else the top-level ones, as in loadDistance)
  // The editor keeps the box at the scene's content bounds plus `margin` while the scene is loaded (the file still
  // holds the box, so the game does not need the scene); a box set by hand has autoBounds off
  bool autoBounds = false;
  float margin = 2.0f;
};

// A world as the file says it, and as the editor edits it: what readWorldFile reads, writeWorldFile writes and
// StreamingSystem::setWorld applies to the running world. A state is not part of it.
struct StreamingWorld {
  float loadDistance = -1.0f, unloadDistance = -1.0f; // the top-level ones; -1 when the file has none
  std::vector<std::string> always;
  std::vector<StreamingArea> areas;
};
// The reason in `error` for a world that streaming would refuse (distances, bounds, scene files that do not exist)
bool validateWorld(const StreamingWorld &world, std::string &error);
// Reads and writes a world file (path relative to assets/, as Engine::startStreaming takes it). Writing validates
// first.
bool readWorldFile(std::string_view path, StreamingWorld &world, std::string &error);
bool writeWorldFile(std::string_view path, const StreamingWorld &world, std::string &error);
