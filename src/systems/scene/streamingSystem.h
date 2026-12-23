#pragma once
// Distance-based streaming of scenes: a game made of areas (scene files) next to each other loads the ones near the
// player and unloads the far ones while it runs, with no loading screen. It is built on the additive scenes
// (Engine::loadSceneAdditive and unloadScene), which read the file and its models on worker threads and make the
// entities at the end of a frame.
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
//
// Each frame, after the scripts and the scene switches, the distance from the focus (an entity, or the active camera)
// to each area's box decides: an unloaded area at most loadDistance away starts loading (the nearest first, at most one
// per frame), a loaded one more than unloadDistance away unloads (the farthest first, one per frame, and not in a frame
// that started a load, so the work spreads out). Never unloaded: the active scene, the scene the focus entity is in,
// and (with the editor open) a scene with unsaved changes, which is warned of once. Nothing starts while the game is
// frozen in the editor (editing or paused); what was asked for still finishes.
//
// A streamed load does not show the loading screen and is not counted by Engine::isLoadingScene. When the navigation
// map exists, the tiles under the area's bounds are built again once it loaded or unloaded.

#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include <functional>
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

class Engine;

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

class StreamingSystem : public BaseSystem {
public:
  using Listener = std::function<void(const std::string &scene)>;

  explicit StreamingSystem(Engine &engine) : m_engine(engine) {}

  // Reads the world file and starts: the `always` scenes are asked for, and areas are loaded as the focus nears them.
  // False, with the reason in error() and in the log, if the file cannot be read or is wrong (the previous world, if
  // any, keeps streaming). Starting while streaming replaces the world (what is loaded stays, and an area of the new
  // file that is already open counts as loaded).
  bool start(std::string_view worldPath, Entity focus);
  // Starts from the active scene's embedded area list (format version 3).
  bool startFromScene(const SceneWorld &sceneWorld, Entity focus);
  // Loads or unloads an area by path (used by streaming.load / streaming.unload for `script` areas).
  bool loadArea(std::string_view scene);
  bool unloadArea(std::string_view scene);
  // Registers an ad-hoc scene opened by loadSceneAdditive as a dynamic `script` area of the active scene.
  void registerScriptArea(std::string_view scene);
  // Stops looking at distances. What is loaded stays open as plain additive scenes, or with `unloadAreas` the loaded
  // areas (not the `always` scenes) are unloaded, the ones that can be: never the last scene or the active one.
  void stop(bool unloadAreas);
  // Forgets the world without touching any scene: for the engine, when the scenes were replaced or restored
  void reset();
  bool isActive() const { return m_active; }
  bool focusPosition(glm::vec3 &position) const;
  // A pinned area's scene is kept loaded by streaming (never unloaded for distance) until it is unpinned, by scene key.
  // Pinning an area that is unloading cancels that unload; one not loaded starts loading. Pins go with the area when it
  // leaves the world, and a start of another world forgets them (stop and reset too). The editor's Explorer pins the
  // areas it loads for editing.
  void pin(std::string_view scene, bool pinned);
  bool isPinned(std::string_view scene) const;
  // The entity distances are measured from; -1 (the default) is the active camera. An entity that is gone also falls
  // back to the camera.
  void setFocus(Entity focus) { m_focus = focus; }
  Entity focus() const { return m_focus; }
  const std::string &worldPath() const { return m_worldPath; }
  const std::string &error() const { return m_error; }
  std::vector<StreamingArea> areas() const;
  // The running world as the file says it (empty when not streaming) and its replacement: the areas and distances
  // change in place, an area that stays keeps its state, and a loaded one that goes stays open as a plain scene.
  // False, with the reason in `error`, for a world that is not valid or when nothing streams.
  StreamingWorld world() const;
  bool setWorld(const StreamingWorld &world, std::string *error);

  // A point held loaded (a teleport's destination, see Engine::teleport): the areas within their load distance of it
  // load as if the focus were there too (nearest first, one per frame), and none of them unloads while it is held,
  // whatever the focus. One point at a time; release() ends it.
  void hold(const glm::vec3 &point);
  void release() { m_holding = false; }
  bool isHolding() const { return m_holding; }
  const glm::vec3 &holdPoint() const { return m_hold; }
  // The areas the held point needs (within their load distance of it), and how many of those are done: loaded (their
  // entities made), or failed to load (the log says why). {0, 0} when nothing is held.
  std::pair<int, int> holdProgress() const;
  // Called when an area finishes loading and when it is gone (also for a scene opened or closed by someone else)
  void onAreaLoaded(Listener listener) { m_loaded.push_back(std::move(listener)); }
  void onAreaUnloaded(Listener listener) { m_unloaded.push_back(std::move(listener)); }

  // Once per frame by the engine, after the scene switches
  void update(bool frozen);

  // Whether the area of this scene key must stay loaded right now (pinned, the active scene, the focus's scene, or
  // unsaved in the editor). Checked again when a queued unload is applied: any of these can change in between.
  bool keepsLoaded(const std::string &key);

private:
  struct Area {
    StreamingArea info;
    std::string key;      // SceneSerializer::sceneKey
    bool failed = false;  // the load did not happen: not asked for again until the focus has left its load distance
    bool dynamic = false; // added at runtime via loadSceneAdditive (not listed in the scene file)
  };
  Engine &m_engine;
  bool m_active = false;
  Entity m_focus = -1;
  std::string m_worldPath, m_error;
  std::vector<std::string> m_always;
  std::vector<Area> m_areas;
  // Areas taken out of the world (setWorld) whose scene is open or still loading: unloaded once it is open, by the
  // same rules as an area out of range (not the active scene, the focus's or one with unsaved edits)
  std::vector<Area> m_removed;
  float m_defaultLoad = -1.0f, m_defaultUnload = -1.0f; // the top-level distances of the file
  std::unordered_set<std::string> m_pinned;             // keys of the pinned areas' scenes
  std::unordered_set<std::string> m_warned;             // scenes kept open because of unsaved changes, told once
  std::vector<Listener> m_loaded, m_unloaded;
  bool m_holding = false;
  glm::vec3 m_hold{0.0f};

  bool isProtected(const Area &area);
  void unloadRemoved();
  void prunePins();
  void sync();
  void announce(const std::vector<Listener> &listeners, const std::string &scene, bool loaded);
};
