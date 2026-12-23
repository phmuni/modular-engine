// Screen-space reflections pass and depth-aware upsample (see ssr.h).

#include "rendering/ssr.h"
#include "foundation/profiler.h"
#include "rendering/fullscreen.h"
#include "rendering/shaderTypes.h"
#include <algorithm>

void Ssr::ensureShaders() {
  if (m_trace.isValid())
    return;
  m_trace = fullscreenShader("ssr.frag", {gpu::Format::RGBA16F, gpu::Format::RG16F});
  m_upsample = fullscreenShader("ssrUpsample.frag", {gpu::Format::RGBA16F});
}

void Ssr::compute(const Inputs &inputs, const SsrSettings &requested) {
  if (!inputs.depth || !inputs.surface)
    return;
  ensureShaders();
  const SsrSettings settings = requested.clamped();
  const glm::ivec2 size = sizeOf(inputs.depth);
  const bool historyValid = m_hasHistory && inputs.previousColor && inputs.camera == m_camera &&
                            inputs.sceneGeneration == m_sceneGeneration && m_final && sizeOf(m_final) == size;
  if (!m_final || sizeOf(m_final) != size)
    m_final = makeTarget("reflections", gpu::Format::RGBA16F, size);
  const int scale = settings.halfResolution ? 2 : 1;
  const glm::ivec2 rawSize = glm::max(size / scale, 1);
  if (!m_raw || sizeOf(m_raw) != rawSize) {
    m_raw = makeTarget("reflections traced", gpu::Format::RGBA16F, rawSize);
    m_rawDepth = makeTarget("reflections' depth", gpu::Format::RG16F, rawSize);
  }

  {
    PROFILE_GPU("ssr");
    shaders::SsrData data;
    data.projection = inputs.projection;
    // Computed in doubles so camera motion far from the world origin stays accurate
    if (historyValid) {
      data.viewToPreviousClip = glm::mat4(glm::dmat4(m_prevViewProjection) * glm::inverse(glm::dmat4(inputs.view)));
      data.previous = inputs.previousColor;
    }
    data.depth = inputs.depth;
    data.surface = inputs.surface;
    data.depthScale = scale;
    data.steps = ssrStepCount(settings.quality);
    data.reach = settings.maxDistance;
    data.thickness = settings.thickness;
    data.roughest = settings.maxRoughness;
    data.intensity = settings.intensity;
    data.near = std::max(inputs.nearPlane, 0.01f);
    data.frame = inputs.frame;
    gpu::Target color{m_raw}, depth{m_rawDepth};
    color.load = depth.load = gpu::Load::Discard;
    gpu::beginPass({{color, depth}, {}, "ssr"});
    drawFullscreen(m_trace, gpu::allocateValue(data));
    gpu::endPass();
  }
  {
    PROFILE_GPU("ssr upsample");
    shaders::SsrUpsamplePush push;
    push.reflections = m_raw;
    push.depthRoughness = m_rawDepth;
    push.depth = inputs.depth;
    push.depthInfo = glm::vec2(inputs.projection[2][2], inputs.projection[3][2]);
    push.depthScale = scale;
    push.roughest = settings.maxRoughness;
    fullscreenPass("ssr upsample", m_final, m_upsample, push);
  }

  m_prevViewProjection = inputs.unjitteredProjection * inputs.view;
  m_camera = inputs.camera;
  m_sceneGeneration = inputs.sceneGeneration;
  m_hasHistory = true;
}

void Ssr::drawDebug() {
  if (!m_final)
    return;
  if (!m_debug.isValid())
    m_debug = fullscreenShader("ssrDebug.frag", {gpu::Format::Screen});
  drawFullscreen(m_debug, shaders::TexturePush{m_final});
}

gpu::Texture Ssr::copyOpaqueColor(gpu::Texture scene) {
  PROFILE_GPU("opaque copy");
  const glm::ivec2 size = sizeOf(scene);
  if (!m_opaqueCopy || sizeOf(m_opaqueCopy) != size)
    m_opaqueCopy = makeTarget("opaque copy", gpu::Format::RGBA16F, size, gpu::Filter::Linear);
  gpu::copy(scene, m_opaqueCopy);
  return m_opaqueCopy;
}
