#include "rendering/dynamicResolution.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kEpsilon = 1e-4f;
constexpr int kMaxDropSteps = 4;        // the most one drop takes, so one bad reading cannot ruin the picture
constexpr float kRaiseFit = 0.95f;      // of the budget, what a climb must be predicted to fit in
constexpr float kUselessRange = 0.1f;   // after dropping this much...
constexpr float kUselessRatio = 0.95f;  // ... the frame should take less than this share of what it took

// The step at or below a scale, the player's own scale (which need not be one) left as it is
float stepsBelow(float scale, int steps) {
  const float onStep = std::floor(scale / DynamicResolution::kStep + kEpsilon) * DynamicResolution::kStep;
  const bool between = scale - onStep > kEpsilon;
  return onStep - static_cast<float>(between ? steps - 1 : steps) * DynamicResolution::kStep;
}
} // namespace

void DynamicResolution::reset(float maxScale) {
  *this = DynamicResolution();
  m_scale = m_max = maxScale;
}

void DynamicResolution::change(float scale) {
  m_scale = scale;
  m_sinceChange = 0;
  m_window.clear();
}

float DynamicResolution::sample(float milliseconds, float drawnScale, float maxScale,
                                const DynamicResolutionSettings &requested) {
  const DynamicResolutionSettings settings = requested.clamped();
  if (std::abs(maxScale - m_max) > kEpsilon) // the player chose another scale
    reset(maxScale);
  const float minScale = std::min(settings.minScale, maxScale);
  if (m_scale < minScale - kEpsilon)
    change(minScale);
  ++m_sinceChange;
  m_giveUp = std::max(m_giveUp - 1, 0);
  if (!std::isfinite(milliseconds) || milliseconds <= 0.0f || std::abs(drawnScale - m_scale) > kEpsilon)
    return m_scale;
  m_window.push_back(milliseconds);
  if (static_cast<int>(m_window.size()) < kWindow)
    return m_scale;
  std::nth_element(m_window.begin(), m_window.begin() + kWindow / 2, m_window.end());
  const float median = m_window[kWindow / 2];
  m_window.clear();

  const float budget = 1000.0f / settings.targetFps * kHeadroom;
  if (median > budget) {
    if (m_dropFrom > 0.0f && m_dropFrom - m_scale >= kUselessRange - kEpsilon && median > m_dropMs * kUselessRatio) {
      change(m_dropFrom); // fewer pixels changed nothing: not worth the blur
      m_dropFrom = 0.0f;
      m_giveUp = kGiveUpFrames;
      return m_scale;
    }
    if (m_giveUp > 0 || m_scale <= minScale + kEpsilon)
      return m_scale;
    if (m_dropFrom <= 0.0f) {
      m_dropFrom = m_scale;
      m_dropMs = median;
    }
    const float wanted = m_scale * std::sqrt(budget / median);
    int steps = 1;
    while (steps < kMaxDropSteps && stepsBelow(m_scale, steps) > wanted + kEpsilon)
      ++steps;
    change(std::max(stepsBelow(m_scale, steps), minScale));
    return m_scale;
  }

  m_dropFrom = 0.0f;
  if (m_scale < maxScale - kEpsilon && m_sinceChange >= kRaiseWait) {
    const float fits = m_scale * std::sqrt(budget * kRaiseFit / median);
    const float next = fits >= maxScale ? maxScale : stepsBelow(fits, 0);
    if (next > m_scale + kEpsilon)
      change(next);
  }
  return m_scale;
}
