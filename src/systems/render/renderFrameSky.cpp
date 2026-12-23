// The sky of a frame: its color and picture, the fog, and the light they give the scene, with what the areas around the
// camera change. See renderFrame.h.

#include "components/skybox.h"
#include "systems/render/renderFrame.h"
#include "systems/render/sceneSky.h"
#include <cmath>

// The first Skybox's color is the sky behind everything (shown as written: the scene target is linear). The
// panorama, if it has one, draws over it.
void RenderSystem::Frame::readSky() {
  environment = SceneEnvironment();
  if (!capture && cameraSystem.activeCameraGeneration() != system.m_lastActiveCameraGen) {
    system.m_lastActiveCameraGen = cameraSystem.activeCameraGeneration();
    system.invalidateTemporalHistory();
  }
  if (Skybox *sceneSky = findSceneSky(componentManager, system.m_entityManager)) {
    Skybox &skybox = *sceneSky;
    skyFound = true;
    skyColor = skybox.color;
    // Fog color and ambient go through the same conversion as the sky, so a fog that matches the sky matches exactly
    const Fog &fog = skybox.fog;
    if (fog.enabled) {
      environment.fogMode = fog.mode == FogMode::Exponential ? 2 : 1;
      environment.fogColor = toScene(fog.matchSky ? skybox.color : fog.color);
      environment.fogStart = fog.start;
      environment.fogFinish = std::max(fog.finish, fog.start + 1e-3f);
      environment.fogDensity = std::max(fog.density, 0.0f);
    }
    environment.ambient = toScene(skybox.ambientColor) * std::max(skybox.ambientIntensity, 0.0f);
    environment.air = skybox.volumetricFog.clamped();
    ssao.radius = skybox.ssaoRadius;
    ssao.intensity = skybox.ssaoIntensity;
    ssrEnabled = system.m_ssrEnabled && skybox.ssrEnabled;
    ssr = skybox.ssr;

    // Image-based lighting (see below): what the sky gives the scene's lighting
    iblStrength = std::max(skybox.environmentIntensity, 0.0f);
    if (iblStrength > 0.0f) {
      if (!skybox.path.empty())
        iblImage = EngineConfig::resolveAsset(skybox.path);
      iblSkyIntensity = skybox.intensity;
      iblRotation = glm::radians(skybox.rotation);
      iblColor = toScene(skybox.color);
    }
  }
  if (capture || system.m_fogQuality == VolumetricFogQuality::Off || !(environment.air.density > 0.0f))
    environment.air.enabled = false;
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
    environment.ambient = glm::mix(environment.ambient, targetAmbient, w);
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
    if (environment.fogMode == 0) {
      environment.fogMode = areas.fogMode == 1 ? 2 : 1;
      environment.fogColor = targetFogColor;
      if (environment.fogMode == 2) {
        environment.fogDensity = std::max(areas.fogDensity, 0.0f) * w;
      } else {
        // Smoothly pull linear fog in from far away
        environment.fogStart = glm::mix(500.0f, areas.fogStart, w);
        environment.fogFinish = std::max(glm::mix(1000.0f, areas.fogFinish, w), environment.fogStart + 1e-3f);
      }
    } else {
      environment.fogColor = glm::mix(environment.fogColor, targetFogColor, w);
      environment.fogStart = glm::mix(environment.fogStart, areas.fogStart, w);
      environment.fogFinish =
          std::max(glm::mix(environment.fogFinish, areas.fogFinish, w), environment.fogStart + 1e-3f);
      environment.fogDensity = glm::mix(environment.fogDensity, std::max(areas.fogDensity, 0.0f), w);
      if (w >= 0.5f)
        environment.fogMode = areas.fogMode == 1 ? 2 : 1;
    }
  } else if (environment.fogMode != 0) {
    if (w >= 0.99f) {
      environment.fogMode = 0;
    } else if (environment.fogMode == 2) {
      environment.fogDensity *= (1.0f - w);
    } else {
      environment.fogStart = glm::mix(environment.fogStart, 500.0f, w);
      environment.fogFinish = std::max(glm::mix(environment.fogFinish, 1000.0f, w), environment.fogStart + 1e-3f);
    }
  }
}

// The sky lights the scene: from its image as cube maps (mode 2), or with its color from every direction (mode 1; an
// image that cannot be read leaves that). A black sky with no image adds nothing, and neither does an intensity of
// 0, so those scenes light exactly as without it.
void RenderSystem::Frame::lightFromSky() {
  system.m_ibl.update(iblImage, gammaCorrect);
  const Skybox *sceneSkyComp = findSceneSky(componentManager, system.m_entityManager);
  sceneSkyPath = sceneSkyComp ? sceneSkyComp->path : std::string();
  sceneSkyIntensity = sceneSkyComp ? sceneSkyComp->intensity : 1.0f;
  sceneSkyRotation = sceneSkyComp ? glm::radians(sceneSkyComp->rotation) : 0.0f;
  if (!sceneSkyPath.empty() && sceneSkyPath != system.m_skyboxPath) {
    system.m_skyboxPath = sceneSkyPath;
    system.m_skyboxTexture = resourceSystem.loadTexture(EngineConfig::resolveAsset(sceneSkyPath));
    glBindTexture(GL_TEXTURE_2D, system.m_skyboxTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  } else if (sceneSkyPath.empty()) {
    system.m_skyboxPath.clear();
    system.m_skyboxTexture = 0;
  }
  if (iblStrength > 0.0f) {
    if (system.m_ibl.hasMaps()) {
      sceneMode = 2;
      sceneIblColor = glm::vec3(iblSkyIntensity * iblStrength);
      sceneIblRotation = iblRotation;
    } else if (iblColor.x > 0.0f || iblColor.y > 0.0f || iblColor.z > 0.0f) {
      sceneMode = 1;
      sceneIblColor = iblColor * iblStrength;
    }
  }

  system.m_drawSky = DrawSkyState{};
  if (capture)
    setCaptureSky();
  else
    setViewSky();
  if (environment.environmentMode != 0 || (environment.skyBlend > 0.0f && environment.environmentModeB != 0) ||
      !system.m_cubemaps.empty() || system.m_lightProbes.volumeCount() > 0 || !system.m_lightmaps.empty() ||
      (ssrEnabled && !capture))
    system.m_ibl.ensureBrdf();
  if (gammaCorrect)
    skyColor = glm::pow(skyColor, glm::vec3(2.2f));
  system.m_drawSky.clearColor = skyColor;
}

// A probe inside an area sees that area's sky alone, once it is ready; the others see the scene's
void RenderSystem::Frame::setCaptureSky() {
  const AreaSkyEntry *capEntry = nullptr;
  if (!capture->areaSkyPath.empty()) {
    const std::string resolved = EngineConfig::resolveAsset(capture->areaSkyPath);
    auto it = system.m_areaSkyCache.find(resolved);
    if (it != system.m_areaSkyCache.end() && it->second.state == AreaSkyState::Ready)
      capEntry = &it->second;
  }
  if (capEntry) {
    const float capEnvStrength = skyFound ? iblStrength : 1.0f;
    system.m_cubemaps.setSky(&capEntry->irradianceTexels, capEntry->prefiltered, capEntry->revision);
    system.m_cubemaps.setSkyB(nullptr, 0, -1);
    environment.environmentMode = (capEnvStrength > 0.0f && capture->areaSkyIntensity > 0.0f) ? 2 : 0;
    environment.environmentColor = glm::vec3(capture->areaSkyIntensity * capEnvStrength);
    environment.environmentRotation = glm::radians(capture->areaSkyRotation);
    system.m_drawSky.modeA = capEntry->panoramaTexture != 0 ? 1 : 0;
    system.m_drawSky.texA = capEntry->panoramaTexture;
    system.m_drawSky.intensityA = capture->areaSkyIntensity;
    system.m_drawSky.rotationA = glm::radians(capture->areaSkyRotation);
  } else {
    system.m_cubemaps.setSky(system.m_ibl.hasMaps() ? &system.m_ibl.irradianceTexels() : nullptr,
                             system.m_ibl.prefiltered(), system.m_ibl.generations());
    system.m_cubemaps.setSkyB(nullptr, 0, -1);
    environment.environmentMode = sceneMode;
    environment.environmentColor = sceneIblColor;
    environment.environmentRotation = sceneIblRotation;
    system.m_drawSky.modeA = (!sceneSkyPath.empty() && system.m_skyboxTexture != 0) ? 1 : 0;
    system.m_drawSky.texA = system.m_skyboxTexture;
    system.m_drawSky.intensityA = sceneSkyIntensity;
    system.m_drawSky.rotationA = sceneSkyRotation;
  }
  environment.environmentModeB = 0;
  environment.environmentColorB = glm::vec3(0.0f);
  environment.environmentRotationB = 0.0f;
  environment.skyBlend = 0.0f;
  system.m_drawSky.blend = 0.0f;
}

// The camera sees the skies of the areas around it, blended two at a time with the scene's
void RenderSystem::Frame::setViewSky() {
  std::vector<SkyCandidate> readySkies;
  std::unordered_map<int, const AreaSkyEntry *> readyEntries;
  for (const SkyCandidate &cand : areas.skies) {
    const std::string resolved = EngineConfig::resolveAsset(cand.path);
    auto it = system.m_areaSkyCache.find(resolved);
    if (it == system.m_areaSkyCache.end() || it->second.state != AreaSkyState::Ready)
      continue;
    it->second.lastUsedFrame = system.m_areaSkyFrame;
    const float w = cand.weight * it->second.appear;
    if (w <= 0.0f)
      continue;
    readySkies.push_back({cand.key, cand.priority, w, resolved, cand.intensity, cand.rotation});
    readyEntries[cand.key] = &it->second;
  }
  system.m_lastSkySlots = resolveSkySlots(readySkies, system.m_lastSkySlots);

  const float areaEnvStrength = (skyFound || areas.ambientWeight > 0.0f) ? iblStrength : 1.0f;
  // -1 is the scene's own sky, -2 is none
  auto slotOf = [&](int key) {
    if (key == -1)
      return sceneSlot();
    const auto entry = readyEntries.find(key);
    const auto sky =
        std::find_if(readySkies.begin(), readySkies.end(), [&](const SkyCandidate &each) { return each.key == key; });
    return entry == readyEntries.end() || sky == readySkies.end() ? SkySlot()
                                                                  : areaSlot(*sky, *entry->second, areaEnvStrength);
  };
  const SkySlot a = slotOf(system.m_lastSkySlots.a), b = slotOf(system.m_lastSkySlots.b);
  const float blend = system.m_lastSkySlots.blend;
  environment.environmentMode = a.mode;
  environment.environmentColor = a.color;
  environment.environmentRotation = a.rotation;
  environment.environmentModeB = b.mode;
  environment.environmentColorB = b.color;
  environment.environmentRotationB = b.rotation;
  environment.skyBlend = blend;
  system.m_activeSlotAPath = a.activePath;
  system.m_activeSlotBPath = b.activePath;
  DrawSkyState &sky = system.m_drawSky;
  sky.modeA = a.drawMode;
  sky.texA = a.drawTexture;
  sky.intensityA = a.drawIntensity;
  sky.rotationA = a.drawRotation;
  sky.modeB = b.drawMode;
  sky.texB = b.drawTexture;
  sky.intensityB = b.drawIntensity;
  sky.rotationB = b.drawRotation;
  sky.blend = blend;

  system.m_cubemaps.setSky(a.irradiance, a.prefiltered, a.revision);
  if (blend > 0.0f)
    system.m_cubemaps.setSkyB(b.irradiance, b.prefiltered, b.revision);
  else
    system.m_cubemaps.setSkyB(nullptr, 0, -1);
}

RenderSystem::Frame::SkySlot RenderSystem::Frame::sceneSlot() const {
  SkySlot slot;
  slot.mode = sceneMode;
  slot.color = sceneIblColor;
  slot.rotation = sceneIblRotation;
  if (system.m_ibl.hasMaps()) {
    slot.irradiance = &system.m_ibl.irradianceTexels();
    slot.prefiltered = system.m_ibl.prefiltered();
    slot.revision = system.m_ibl.generations();
  }
  if (!sceneSkyPath.empty() && system.m_skyboxTexture != 0) {
    slot.drawMode = 1;
    slot.drawTexture = system.m_skyboxTexture;
    slot.drawIntensity = sceneSkyIntensity;
    slot.drawRotation = sceneSkyRotation;
  }
  return slot;
}

RenderSystem::Frame::SkySlot RenderSystem::Frame::areaSlot(const SkyCandidate &sky, const AreaSkyEntry &entry,
                                                           float strength) {
  SkySlot slot;
  if (strength > 0.0f && sky.intensity > 0.0f) {
    slot.mode = 2;
    slot.color = glm::vec3(sky.intensity * strength);
    slot.rotation = glm::radians(sky.rotation);
    slot.irradiance = &entry.irradianceTexels;
    slot.prefiltered = entry.prefiltered;
    slot.revision = entry.revision;
    slot.activePath = sky.path;
  }
  if (entry.panoramaTexture != 0) {
    slot.drawMode = 1;
    slot.drawTexture = entry.panoramaTexture;
    slot.drawIntensity = sky.intensity;
    slot.drawRotation = glm::radians(sky.rotation);
  }
  return slot;
}
