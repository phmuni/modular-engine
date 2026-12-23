#pragma once
// The game API for streaming scenes by distance: the world that is streaming and its areas. Lua's `streaming` table is
// this class (see scripting/lua), reached from C++ as engine.streaming(). StreamingSystem does the work; this also
// starts and stops the world the active scene says it has.

#include "engine/streamingSystem.h"
#include "foundation/ecs/entityManager.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class Engine;

class GameStreaming {
public:
  explicit GameStreaming(Engine &engine) : m_engine(engine) {}

  // Loads or unloads an area of the active scene (used for `script` areas: streaming.load / streaming.unload).
  bool load(std::string_view scene);
  bool unload(std::string_view scene);

  // Streaming of scenes by distance (see streamingSystem.h and the README): a world file lists areas (scene files
  // with a bounding box), and while it is on, the areas near the focus are loaded (as additive scenes, in the
  // background, with no loading screen) and the far ones unloaded. `worldPath` is relative to assets/ like a scene
  // path (worlds/demo.json). The focus is an entity, or the active camera when -1. False, with the reason in
  // error() and in the log, when the file is not a valid world (the world that was streaming goes on).
  // App::onSceneLoaded is not called for a streamed area (onAreaLoaded is its callback).
  bool start(std::string_view worldPath, Entity focus = -1);

  // Stops. What is loaded stays open as plain additive scenes; with `unloadAreas` the streamed areas that are loaded go
  // (not the world's always scenes, and not the active scene)
  void stop(bool unloadAreas = false);
  bool isActive() const;

  // Measures distances from this entity from now on (-1: the active camera)
  void setFocus(Entity focus);

  // The world's areas now: their scene, state, distance from the focus, bounds and distances; empty when not streaming
  std::vector<StreamingArea> areas() const;

  // Why the last start failed ("" after one that worked)
  const std::string &error() const;

  // Calls `listener` with the area's scene when it finished loading (its entities are there), and when it is gone, in
  // the frame it happened. Also for an area opened or closed by someone else. Lua: onAreaLoaded(scene) and
  // onAreaUnloaded(scene) in the game script.
  void onAreaLoaded(std::function<void(const std::string &)> listener);
  void onAreaUnloaded(std::function<void(const std::string &)> listener);

private:
  friend class Engine;
  friend class EngineEditing;

  StreamingSystem &system() const;

  // Starts the active scene's world (or stops the streaming when it has none), as the scene becomes the active one;
  // syncSceneWorld does it when the active scene changed since the last look (a switch made without the engine's calls)
  void applySceneWorld();
  void syncSceneWorld();

  Engine &m_engine;
  int m_worldScene = -1;        // the active scene applySceneWorld last looked at
  std::string m_worldFocusName; // the active scene's focus, looked for again while missing
  unsigned m_worldFocusFrames = 0;
  // The world streaming now is the active scene's (not one a script or the editor started)
  bool m_worldFromScene = false;
};
