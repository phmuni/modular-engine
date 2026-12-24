// The game API for time: see gameTime.h.

#include "engine/gameTime.h"

#include "engine/engine.h"
#include "systems/app/timeSystem.h"
#include <algorithm>

float GameTime::scale() const { return m_engine.getSystemManager().getSystem<TimeSystem>().getTimeScale(); }

void GameTime::setScale(float scale) { m_engine.getSystemManager().getSystem<TimeSystem>().setTimeScale(scale); }

bool GameTime::isPaused() const { return m_engine.isToggled(Toggle::Paused); }

void GameTime::setPaused(bool paused) { m_engine.setToggle(Toggle::Paused, paused); }

// In the calls to std::max below the seconds come second: NaN then gives the other, not a timer kept for good
int GameTime::after(float seconds, std::function<void()> action, Entity owner) {
  m_timers.push_back({m_nextId, std::max(0.0f, seconds), 0.0f, std::move(action), owner});
  return m_nextId++;
}

int GameTime::every(float seconds, std::function<void()> action, Entity owner) {
  // Not 0: that would run it every frame, and more than once if the clock allowed
  const float interval = std::max(0.001f, seconds);
  m_timers.push_back({m_nextId, interval, interval, std::move(action), owner});
  return m_nextId++;
}

void GameTime::cancel(int timer) {
  m_timers.erase(std::remove_if(m_timers.begin(), m_timers.end(), [&](const Timer &t) { return t.id == timer; }),
                 m_timers.end());
}

void GameTime::cancelOwned(Entity owner) {
  if (owner == -1)
    return;
  m_timers.erase(std::remove_if(m_timers.begin(), m_timers.end(), [&](const Timer &t) { return t.owner == owner; }),
                 m_timers.end());
}

void GameTime::tick(float deltaTime) {
  m_delta = deltaTime;
  m_elapsed += deltaTime;
  if (m_timers.empty())
    return;
  std::vector<int> due;
  for (Timer &timer : m_timers) {
    timer.remaining -= deltaTime;
    if (timer.remaining <= 0.0f)
      due.push_back(timer.id);
  }
  // By handle, since an action may add or cancel timers (any of these included)
  for (int id : due) {
    auto it = std::find_if(m_timers.begin(), m_timers.end(), [&](const Timer &t) { return t.id == id; });
    if (it == m_timers.end())
      continue;
    std::function<void()> action = it->action;
    if (it->interval > 0.0f) {
      it->remaining += it->interval; // a long frame catches up one run per frame, not all at once
      if (it->remaining <= 0.0f)
        it->remaining = it->interval;
    } else
      m_timers.erase(it);
    action();
  }
}

void GameTime::clear() {
  m_timers.clear();
  m_elapsed = 0.0;
}
