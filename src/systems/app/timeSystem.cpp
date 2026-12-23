// Time system implementation: how long each frame took, and the time scale and pause applied to it.

#include "systems/app/timeSystem.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>

namespace {
constexpr float kMaxDeltaTime = 0.25f;
} // namespace

void TimeSystem::begin() {
  m_lastFrameNs = SDL_GetTicksNS();
  m_deltaTime = 0.0f;
}

void TimeSystem::update() { update(SDL_GetTicksNS()); }

void TimeSystem::update(uint64_t nowNs) {
  // Whole nanoseconds until the difference is taken: seconds in a float lose the milliseconds after a few hours
  const float passed =
      nowNs > m_lastFrameNs ? static_cast<float>(static_cast<double>(nowNs - m_lastFrameNs) / 1e9) : 0.0f;
  // A long stall (loading, a debugger, the window held still) is not game time: capped, so nothing jumps afterwards
  m_unscaledDeltaTime = m_fixedStep > 0.0f ? m_fixedStep : std::min(passed, kMaxDeltaTime);
  m_deltaTime = m_paused ? 0.0f : m_unscaledDeltaTime * m_timeScale;
  m_lastFrameNs = nowNs;
}

float TimeSystem::getDeltaTime() const { return m_deltaTime; }

float TimeSystem::getUnscaledDeltaTime() const { return m_unscaledDeltaTime; }
