// Temporal antialiasing (see taa.h).

#include "rendering/taa.h"
#include "rendering/fullscreen.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int kMinShifts = 8;
constexpr int kMaxShifts = 64;
constexpr float kStill = 10000.0f; // in the picture of what moved: nothing did

// The Halton sequence: numbers from 0 to 1 that stay evenly spread however many are taken
float halton(int index, int base) {
  float result = 0.0f, share = 1.0f;
  for (; index > 0; index /= base) {
    share /= static_cast<float>(base);
    result += share * static_cast<float>(index % base);
  }
  return result;
}
} // namespace

void Taa::ensureShaders() {
  if (!m_resolveShader.isValid())
    m_resolveShader = fullscreenShader("taa.frag", {gpu::Format::RGBA16F});
}

glm::mat4 Taa::begin(const glm::mat4 &view, const glm::mat4 &projection, glm::ivec2 renderSize, glm::ivec2 displaySize,
                     int camera) {
  renderSize = glm::max(renderSize, 1);
  displaySize = glm::max(displaySize, 1);
  m_upscaling = glm::any(glm::lessThan(renderSize, displaySize));
  const glm::ivec2 historySize = m_upscaling ? displaySize : renderSize;

  ensureShaders();
  if (historySize != m_historySize) {
    invalidateHistory();
    m_historySize = historySize;
    for (gpu::OwnedTexture &color : m_color)
      color = makeTarget("taa picture", gpu::Format::RGBA16F, historySize, gpu::Filter::Linear);
  }
  if (renderSize != m_renderSize) {
    m_renderSize = renderSize;
    m_motion = makeTarget("taa motion", gpu::Format::RG16F, renderSize);
  }
  if (camera != m_camera)
    invalidateHistory();
  m_camera = camera;
  ++m_frame;

  const glm::vec2 scale = glm::vec2(renderSize) / glm::vec2(historySize);
  const int phases = m_upscaling
                         ? std::clamp(static_cast<int>(std::ceil(static_cast<float>(kMinShifts) / (scale.x * scale.y))),
                                      kMinShifts, kMaxShifts)
                         : kMinShifts;
  const int step = m_frame % phases + 1;
  m_shift = glm::vec2(halton(step, 2), halton(step, 3)) - 0.5f;
  glm::mat4 drawn = projection;
  // A perspective divides by -z, so what this adds to x and y comes out as the same share of the picture at any depth
  drawn[2][0] -= m_shift.x * 2.0f / static_cast<float>(renderSize.x);
  drawn[2][1] -= m_shift.y * 2.0f / static_cast<float>(renderSize.y);
  m_projection = drawn;
  m_beforeProjection = m_nextBeforeProjection;
  m_nextBeforeProjection = drawn;
  m_viewProjection = projection * view;
  m_drawnViewProjection = drawn * view;
  m_beforeViewProjection = m_nextBefore;
  m_nextBefore = m_viewProjection;
  return drawn;
}

void Taa::beginMotion() {
  gpu::Target motion{m_motion};
  motion.clear = glm::vec4(kStill, kStill, 0.0f, 0.0f);
  gpu::beginPass({{motion}, {}, "taa motion"});
}

void Taa::endMotion() {
  gpu::endPass();
  m_anyMotion = true;
}

shaders::MotionData Taa::motionData() const {
  shaders::MotionData data;
  data.viewProjection = m_viewProjection;
  data.beforeViewProjection = m_beforeViewProjection;
  return data;
}

gpu::Texture Taa::resolve(gpu::Texture scene, gpu::Texture depth, gpu::Texture previousDepth) {
  const int target = 1 - m_latest;
  shaders::TaaPush push;
  // In doubles: far from the world's origin the inverse loses too much of what is a difference between frames
  push.reproject = glm::mat4(glm::dmat4(m_beforeViewProjection) * glm::inverse(glm::dmat4(m_drawnViewProjection)));
  push.scene = scene;
  push.depth = depth;
  if (std::exchange(m_anyMotion, false))
    push.motion = m_motion;
  if (m_hasHistory) {
    push.history = m_color[m_latest];
    push.previousDepth = previousDepth;
  }
  push.depthInfo = glm::vec2(m_projection[2][2], m_projection[3][2]);
  push.previousDepthInfo = glm::vec2(m_beforeProjection[2][2], m_beforeProjection[3][2]);
  push.shift = m_shift;
  push.size = m_historySize;
  fullscreenPass("taa", m_color[target], m_resolveShader, push);
  m_latest = target;
  m_hasHistory = true;
  return m_color[target];
}

void Taa::shutdown() {
  invalidateHistory();
  for (gpu::OwnedTexture &color : m_color)
    color.reset();
  m_motion.reset();
  m_renderSize = m_historySize = glm::ivec2(0);
  m_resolveShader = Shader();
}
