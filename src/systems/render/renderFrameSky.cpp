// The sky of a frame: its color and picture, the fog, and the light they give the scene, with what the areas around the
// camera change. See renderFrame.h.

#include "components/skybox.h"
#include "rendering/fullscreen.h"
#include "systems/render/renderFrame.h"
#include "systems/render/sceneSky.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

// The first Skybox's color is the sky behind everything (shown as written: the scene target is linear). The
// panorama, if it has one, draws over it.
void RenderSystem::Frame::readSky() {
  if (!capture && cameraSystem.activeCameraGeneration() != system.m_lastActiveCameraGen) {
    system.m_lastActiveCameraGen = cameraSystem.activeCameraGeneration();
    system.invalidateTemporalHistory();
  }
  if (Skybox *sceneSky = findSceneSky(componentManager, system.m_entityManager)) {
    Skybox &skybox = *sceneSky;
    skyFound = true;
    skyColor = skybox.color;
    // Fog color and ambient go through the same conversion as the sky, so a fog that matches the sky matches exactly
    const Fog &mist = skybox.fog;
    if (mist.enabled) {
      fog.mode = mist.mode == FogMode::Exponential ? 2 : 1;
      fog.color = toScene(mist.matchSky ? skybox.color : mist.color);
      fog.start = mist.start;
      fog.end = std::max(mist.finish, mist.start + 1e-3f);
      fog.density = std::max(mist.density, 0.0f);
    }
    ambient = toScene(skybox.ambientColor) * std::max(skybox.ambientIntensity, 0.0f);
    air = skybox.volumetricFog.clamped();
    ssao.radius = skybox.ssaoRadius;
    ssao.intensity = skybox.ssaoIntensity;
    ssrEnabled = system.m_ssrEnabled && skybox.ssrEnabled;
    ssr = ssr.withScene(skybox.ssr);

    // Image-based lighting (see below): what the sky gives the scene's lighting
    iblStrength = std::max(skybox.environmentIntensity, 0.0f);
    if (iblStrength > 0.0f) {
      if (!skybox.path.empty())
        iblImage = EngineConfig::resolveAsset(skybox.path);
      iblColor = toScene(skybox.color);
    }
  }
  if (capture || system.m_fogQuality == VolumetricFogQuality::Off || !(air.density > 0.0f))
    air.enabled = false;
}

// Blend per-area environment overrides smoothly over the active scene's base environment
void RenderSystem::Frame::blendAreas() {
  if (capture)
    return;
  if (areas.skyColorWeight > 0.0f) {
    skyColor = glm::mix(skyColor, areas.skyColor, areas.skyColorWeight);
    if (iblImage.empty())
      iblColor = toScene(skyColor);
  }
  if (areas.ambientWeight > 0.0f) {
    const float w = areas.ambientWeight;
    const glm::vec3 targetAmbient = toScene(areas.ambientColor) * std::max(areas.ambientIntensity, 0.0f);
    ambient = glm::mix(ambient, targetAmbient, w);
    iblStrength = glm::mix(iblStrength, std::max(areas.environmentIntensity, 0.0f), w);
    if (iblStrength > 0.0f && iblImage.empty())
      iblColor = toScene(skyColor);
  }
  if (areas.fogWeight > 0.0f)
    blendAreaFog();
}

void RenderSystem::Frame::blendAreaFog() {
  const float w = areas.fogWeight;
  const glm::vec3 targetFogColor = toScene(areas.fogColor);
  if (areas.fogEnabled) {
    if (fog.mode == 0) {
      fog.mode = areas.fogMode == 1 ? 2 : 1;
      fog.color = targetFogColor;
      if (fog.mode == 2) {
        fog.density = std::max(areas.fogDensity, 0.0f) * w;
      } else {
        // Smoothly pull linear fog in from far away
        fog.start = glm::mix(500.0f, areas.fogStart, w);
        fog.end = std::max(glm::mix(1000.0f, areas.fogFinish, w), fog.start + 1e-3f);
      }
    } else {
      fog.color = glm::mix(fog.color, targetFogColor, w);
      fog.start = glm::mix(fog.start, areas.fogStart, w);
      fog.end = std::max(glm::mix(fog.end, areas.fogFinish, w), fog.start + 1e-3f);
      fog.density = glm::mix(fog.density, std::max(areas.fogDensity, 0.0f), w);
      if (w >= 0.5f)
        fog.mode = areas.fogMode == 1 ? 2 : 1;
    }
  } else if (fog.mode != 0) {
    if (w >= 0.99f) {
      fog.mode = 0;
    } else if (fog.mode == 2) {
      fog.density *= (1.0f - w);
    } else {
      fog.start = glm::mix(fog.start, 500.0f, w);
      fog.end = std::max(glm::mix(fog.end, 1000.0f, w), fog.start + 1e-3f);
    }
  }
}

// The sky lights the scene: from its image as cube maps (mode 2), or with its color from every direction (mode 1; an
// image that cannot be read leaves that). A black sky with no image adds nothing, and neither does an intensity of
// 0, so those scenes light exactly as without it.
void RenderSystem::Frame::lightFromSky() {
  system.m_ibl.update(iblImage, gammaCorrect);
  const Skybox *skybox = findSceneSky(componentManager, system.m_entityManager);
  const std::string picture = skybox ? skybox->path : std::string();
  if (picture.empty())
    system.m_skyboxTexture = {};
  else if (picture != system.m_skyboxPath)
    system.m_skyboxTexture = resourceSystem.loadTexture(EngineConfig::resolveAsset(picture));
  system.m_skyboxPath = picture;
  skyColor = toScene(skyColor);

  if (!capture) {
    blendSkies();
    return;
  }
  // A probe inside an area sees that area's sky alone, once it is ready; the others see the scene's
  skies[0] = sceneSky();
  if (!capture->areaSkyPath.empty()) {
    const auto found = system.m_areaSkyCache.find(EngineConfig::resolveAsset(capture->areaSkyPath));
    if (found != system.m_areaSkyCache.end() && found->second.state == AreaSkyState::Ready)
      skies[0] = areaSky(found->second, found->first, capture->areaSkyIntensity, capture->areaSkyRotation,
                         skyFound ? iblStrength : 1.0f);
  }
}

// The camera sees the skies of the areas around it, blended two at a time with the scene's
void RenderSystem::Frame::blendSkies() {
  std::vector<SkyCandidate> ready;
  std::unordered_map<int, const AreaSkyEntry *> entries;
  for (const SkyCandidate &each : areas.skies) {
    const std::string resolved = EngineConfig::resolveAsset(each.path);
    const auto found = system.m_areaSkyCache.find(resolved);
    if (found == system.m_areaSkyCache.end() || found->second.state != AreaSkyState::Ready)
      continue;
    found->second.lastUsedFrame = system.m_areaSkyFrame;
    const float weight = each.weight * found->second.appear;
    if (weight <= 0.0f)
      continue;
    ready.push_back({each.key, each.priority, weight, resolved, each.intensity, each.rotation});
    entries[each.key] = &found->second;
  }
  system.m_lastSkySlots = resolveSkySlots(ready, system.m_lastSkySlots);

  const float strength = (skyFound || areas.ambientWeight > 0.0f) ? iblStrength : 1.0f;
  // -1 is the scene's own sky, -2 is none
  const auto skyOf = [&](int key) {
    if (key == -1)
      return sceneSky();
    const auto each = std::find_if(ready.begin(), ready.end(), [&](const SkyCandidate &sky) { return sky.key == key; });
    return each == ready.end() ? SkySlot()
                               : areaSky(*entries[key], each->path, each->intensity, each->rotation, strength);
  };
  skies[0] = skyOf(system.m_lastSkySlots.a);
  skies[1] = skyOf(system.m_lastSkySlots.b);
  skyBlend = system.m_lastSkySlots.blend;
  system.m_activeSlotAPath = skies[0].areaPath;
  system.m_activeSlotBPath = skies[1].areaPath;
}

namespace {
// The cosine and sine of a rotation in degrees, as the shaders turn directions by it
glm::vec2 turnOf(float degrees) {
  const float angle = glm::radians(degrees);
  return {std::cos(angle), std::sin(angle)};
}
} // namespace

RenderSystem::Frame::SkySlot RenderSystem::Frame::sceneSky() const {
  SkySlot slot;
  const Skybox *skybox = findSceneSky(componentManager, system.m_entityManager);
  if (skybox && system.m_skyboxTexture)
    slot.drawn = {system.m_skyboxTexture, glm::vec3(skybox->intensity), glm::radians(skybox->rotation)};
  if (iblStrength <= 0.0f)
    return slot;
  if (skybox && system.m_ibl.hasMaps()) {
    slot.light = {2, system.m_ibl.maps().irradiance, system.m_ibl.maps().prefiltered, turnOf(skybox->rotation),
                  glm::vec3(skybox->intensity * iblStrength)};
  } else if (glm::any(glm::greaterThan(iblColor, glm::vec3(0.0f)))) {
    slot.light.mode = 1;
    slot.light.color = iblColor * iblStrength;
  }
  return slot;
}

RenderSystem::Frame::SkySlot RenderSystem::Frame::areaSky(const AreaSkyEntry &entry, const std::string &path,
                                                          float intensity, float rotation, float strength) {
  SkySlot slot;
  if (strength > 0.0f && intensity > 0.0f) {
    slot.light = {2, entry.maps.irradiance, entry.maps.prefiltered, turnOf(rotation), glm::vec3(intensity * strength)};
    slot.areaPath = path;
  }
  if (entry.panorama)
    slot.drawn = {entry.panorama, glm::vec3(intensity), glm::radians(rotation)};
  return slot;
}

// The light of the scene's own sky from everywhere, for the lit air
glm::vec3 RenderSystem::Frame::skyAverage() const {
  if (skies[0].light.mode != 2)
    return skies[0].light.mode == 1 ? skies[0].light.color : glm::vec3(0.0f);
  glm::vec3 sum(0.0f);
  for (int face = 0; face < 6; ++face)
    sum += system.m_ibl.irradianceFaceAverage(face) / 6.0f;
  return sum * skies[0].light.color;
}

// Fills what the opaque geometry left empty
void RenderSystem::Frame::drawSky() {
  const bool second = skyBlend > 0.0f;
  if (!skies[0].drawn.panorama && !(second && skies[1].drawn.panorama))
    return; // the color the pass was cleared to
  const Shader &shader = system.m_sceneShaders.get(SceneShader::Sky);
  shaders::SkyboxPush push;
  push.inverseViewProjection = glm::inverse(projection * glm::mat4(glm::mat3(view)));
  for (int i = 0; i < 2; ++i) {
    push.skies[i] = skies[i].drawn;
    if (!push.skies[i].panorama)
      push.skies[i].color = skyColor;
  }
  push.blend = skyBlend;
  push.gammaCorrect = gammaCorrect;
  gpu::setDepth(gpu::Compare::LessEqual, false);
  drawFullscreen(shader, push);
  renderer.countDraw();
  gpu::setDepth(gpu::Compare::LessEqual, true);
}

// The editor's
void RenderSystem::Frame::drawGrid() {
  shaders::EditorGridPush push;
  push.inverseViewProjection = glm::inverse(projection * view);
  push.eye = eye;
  push.gammaCorrect = gammaCorrect;
  gpu::setDepth(gpu::Compare::LessEqual, false);
  drawFullscreen(system.m_sceneShaders.get(SceneShader::Grid), push, gpu::Blend::Alpha);
  renderer.countDraw();
}
