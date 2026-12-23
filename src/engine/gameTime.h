#pragma once
// The game API for time: the time scale, pausing, the game clock and timers. Lua's `time` table is this class (see
// scripting/lua), reached from C++ as engine.time().
//
// Game time is what frames advance by: the real frame time times the scale, and nothing while paused or while the
// editor has the game frozen. Timers run on it, so a paused game keeps its timers where they were.

#include "foundation/ecs/entityManager.h"
#include <functional>
#include <vector>

class Engine;

class GameTime {
public:
  explicit GameTime(Engine &engine) : m_engine(engine) {}

  // 1 is normal, 0.5 slow motion, 0 stands still (sounds follow the pitch); never negative
  float scale() const;
  void setScale(float scale);
  // The same pause as F7 and the pause menu
  bool isPaused() const;
  void setPaused(bool paused);
  // Seconds of game time since the game started, and the length of this frame in it
  float elapsed() const { return static_cast<float>(m_elapsed); }
  float delta() const { return m_delta; }

  // Calls `action` once after `seconds` of game time, or every `seconds`; returns a handle for cancel. Called
  // between frames, so an action can create and destroy entities. Timers belong to the game, not to a scene: they
  // outlive loadScene, and a stopped play session (the editor's Stop) cancels them.
  // `owner` is the entity whose script made the timer (-1: the game's, which nothing ends): cancelOwned drops its
  // timers when that entity goes away (see ScriptSystem).
  int after(float seconds, std::function<void()> action, Entity owner = -1);
  int every(float seconds, std::function<void()> action, Entity owner = -1);
  // A timer that has already run (or never existed) is not an error
  void cancel(int timer);

private:
  friend class Engine;
  friend class EngineEditing;
  friend class ScriptOwnership;

  // Cancels every timer made with that owner
  void cancelOwned(Entity owner);
  // Cancels every timer and restarts the clock, for a new play session
  void clear();
  // Once per frame, with the frame's game time
  void tick(float deltaTime);

  struct Timer {
    int id;
    float remaining;
    float interval; // 0: once
    std::function<void()> action;
    Entity owner = -1;
  };

  Engine &m_engine;
  std::vector<Timer> m_timers;
  int m_nextId = 1;
  double m_elapsed = 0.0; // a float would stop adding up short frames exactly after some hours
  float m_delta = 0.0f;
};
