// Volumetric fog (see volumetricFog.h).

#include "rendering/volumetricFog.h"
#include "components/skybox.h"
#include "rendering/fullscreen.h"
#include <algorithm>
#include <cctype>
#include <string>

const char *volumetricFogQualityName(VolumetricFogQuality quality) {
  switch (quality) {
  case VolumetricFogQuality::Off:
    return "off";
  case VolumetricFogQuality::Low:
    return "low";
  case VolumetricFogQuality::High:
    return "high";
  default:
    return "medium";
  }
}

std::optional<VolumetricFogQuality> volumetricFogQualityFromName(std::string_view name) {
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  for (const VolumetricFogQuality quality :
       {VolumetricFogQuality::Off, VolumetricFogQuality::Low, VolumetricFogQuality::Medium, VolumetricFogQuality::High})
    if (lower == volumetricFogQualityName(quality))
      return quality;
  return std::nullopt;
}

shaders::AirData VolumetricFogRenderer::airOf(const VolumetricFog &fog) {
  return {fog.density, fog.height, fog.falloff, fog.distance};
}

void VolumetricFogRenderer::ensureShaders() {
  if (m_march.isValid())
    return;
  m_march = fullscreenShader("volumetricFog.frag", {gpu::Format::RGBA16F, gpu::Format::R32F});
  m_blur = fullscreenShader("volumetricFogBlur.frag", {gpu::Format::RGBA16F});
  gpu::PipelineDesc overScene;
  overScene.colors[0] = gpu::Format::RGBA16F;
  overScene.blends[0] = gpu::Blend::Premultiplied;
  m_blur.prepare(overScene);
}

void VolumetricFogRenderer::draw(const View &view, const VolumetricFog &fog, VolumetricFogQuality quality) {
  if (quality == VolumetricFogQuality::Off || !view.depth)
    return;
  ensureShaders();
  const glm::ivec2 size = glm::max(sizeOf(view.depth) / 2, 1);
  if (!m_depth || sizeOf(m_depth) != size) {
    m_depth = makeTarget("fog depth", gpu::Format::R32F, size);
    for (gpu::OwnedTexture &picture : m_fog)
      picture = makeTarget("fog", gpu::Format::RGBA16F, size);
  }

  shaders::VolumetricFogPush march;
  march.pass = view.pass;
  march.depth = view.depth;
  march.tiles = view.lamps.tiles;
  march.tileLamps = view.lamps.list;
  march.steps = quality == VolumetricFogQuality::Low    ? 16
                : quality == VolumetricFogQuality::High ? shaders::kMaxFogSteps
                                                        : 28;
  march.color = fog.color;
  march.forward = fog.anisotropy;
  march.ambient = view.ambient * fog.ambient;
  march.turn = view.frame;
  gpu::Target picture{m_fog[0]}, depth{m_depth};
  picture.load = depth.load = gpu::Load::Discard;
  gpu::beginPass({{picture, depth}, {}, "fog"});
  drawFullscreen(m_march, march);
  gpu::endPass();

  // The steps' pattern averaged out, at half size; then onto the scene: what it adds, over what it leaves of it
  shaders::VolumetricFogBlurPush blur;
  blur.fog = m_fog[0];
  blur.fogDepth = m_depth;
  blur.depthInfo = glm::vec2(view.projection[2][2], view.projection[3][2]);
  fullscreenPass("fog blur", m_fog[1], m_blur, blur);
  blur.fog = m_fog[1];
  blur.sceneDepth = view.depth;
  fullscreenPass("fog over the scene", view.color, m_blur, blur, gpu::Blend::Premultiplied);
}
