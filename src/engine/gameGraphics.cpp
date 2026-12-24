// The game API for how the scene looks: see gameGraphics.h.

#include "engine/gameGraphics.h"

#include "components/hidden.h"
#include "components/name.h"
#include "engine/engine.h"
#include "systems/render/renderSystem.h"
#include "systems/render/sceneSky.h"
#include <algorithm>

RenderSystem &GameGraphics::renderSystem() const { return m_engine.getSystemManager().getSystem<RenderSystem>(); }
Renderer &GameGraphics::renderer() const { return renderSystem().getRenderer(); }

Skybox &GameGraphics::sceneSky() {
  // The setters change the place's own sky: when only the Game layer has one, the place gets one of its own (starting
  // as a copy, so nothing changes on screen) rather than changing the Game layer's, which every later scene would keep
  SceneSkyRank rank = SceneSkyRank::None;
  const Entity found = findSceneSkyEntity(m_engine.getComponentManager(), &m_engine.getEntityManager(), false, &rank);
  if (found != -1 && rank != SceneSkyRank::GameLayer)
    return m_engine.getComponentManager().get<Skybox>(found);
  if (found != -1) {
    const Skybox copy = m_engine.getComponentManager().get<Skybox>(found);
    const Entity entity = m_engine.createEntity();
    m_engine.addComponent<Name>(entity, "Sky");
    return m_engine.addComponent<Skybox>(entity, copy);
  }
  const Entity entity = m_engine.createEntity();
  m_engine.addComponent<Name>(entity, "Sky");
  Skybox &created = m_engine.addComponent<Skybox>(entity);
  created.ssr = renderSystem().ssrSettings().scene();
  return created;
}

const Skybox *GameGraphics::findSceneSky() const {
  return ::findSceneSky(m_engine.getComponentManager(), &m_engine.getEntityManager());
}

void GameGraphics::setSkyColor(const glm::vec3 &color) { sceneSky().color = color; }
glm::vec3 GameGraphics::skyColor() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->color : glm::vec3(0.0f);
}

void GameGraphics::setFog(const Fog &fog) { sceneSky().fog = fog; }
Fog GameGraphics::fog() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->fog : Fog();
}

void GameGraphics::setVolumetricFog(const VolumetricFog &fog) { sceneSky().volumetricFog = fog; }
VolumetricFog GameGraphics::volumetricFog() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->volumetricFog : VolumetricFog();
}

void GameGraphics::setAmbient(const glm::vec3 &color, float intensity) {
  Skybox &sky = sceneSky();
  sky.ambientColor = color;
  sky.ambientIntensity = intensity;
}

glm::vec3 GameGraphics::ambientColor() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->ambientColor : glm::vec3(1.0f);
}

float GameGraphics::ambientIntensity() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->ambientIntensity : 0.0f;
}

void GameGraphics::setEnvironmentIntensity(float intensity) {
  sceneSky().environmentIntensity = std::max(intensity, 0.0f);
}
float GameGraphics::environmentIntensity() {
  const Skybox *sky = findSceneSky();
  return sky ? sky->environmentIntensity : 1.0f;
}

void GameGraphics::setRenderScale(float scale) { renderer().setRenderScale(scale); }

float GameGraphics::renderScale() { return renderer().getRenderScale(); }
float GameGraphics::currentRenderScale() { return renderer().getDrawScale(); }
void GameGraphics::setDynamicResolution(const DynamicResolutionSettings &settings) {
  const bool restart = settings.enabled != m_dynamicSettings.enabled;
  m_dynamicSettings = settings.clamped();
  if (!restart)
    return;
  renderer().setDrawScale(renderScale()); // on: it starts from the player's scale; off: back to it
  m_dynamicResolution.reset(renderScale());
}

glm::ivec2 GameGraphics::renderResolution() { return renderer().renderSize(); }

void GameGraphics::setMsaa(int samples) { renderer().setMsaa(samples); }
int GameGraphics::msaa() { return renderer().getMsaa(); }
void GameGraphics::setFxaa(bool enabled) { renderer().setFxaa(enabled); }
bool GameGraphics::fxaa() { return renderer().getFxaa(); }
void GameGraphics::setMaxDecals(int count) { renderSystem().decals().setMax(count); }
int GameGraphics::maxDecals() { return renderSystem().decals().max(); }
void GameGraphics::setTaa(bool enabled) { renderSystem().setTaaEnabled(enabled); }
bool GameGraphics::taa() { return renderSystem().taaEnabled(); }
void GameGraphics::setTaaSharpness(float amount) { renderSystem().setTaaSharpness(amount); }
float GameGraphics::taaSharpness() { return renderSystem().taaSharpness(); }
void GameGraphics::setVolumetricFogQuality(VolumetricFogQuality quality) {
  renderSystem().setVolumetricFogQuality(quality);
}

VolumetricFogQuality GameGraphics::volumetricFogQuality() { return renderSystem().volumetricFogQuality(); }

void GameGraphics::setFsr(bool enabled) { renderer().setFsr(enabled); }
bool GameGraphics::fsr() { return renderer().getFsr(); }
void GameGraphics::setFsrSharpness(float stops) { renderer().setFsrSharpness(stops); }
float GameGraphics::fsrSharpness() { return renderer().getFsrSharpness(); }
void GameGraphics::configure(const AntialiasingSettings &config) {
  if (m_engine.m_deterministic || Engine::s_deterministicRun)
    return;
  if (m_engine.m_initialized)
    apply(config);
  else
    m_config = config;
}

void GameGraphics::apply(const AntialiasingSettings &config) {
  setMsaa(config.msaa);
  setFxaa(config.fxaa);
  setTaa(config.taa);
  setTaaSharpness(config.taaSharpness);
  setFsr(config.fsr);
  setFsrSharpness(config.fsrSharpness);
  setDynamicResolution(config.dynamicResolution);
}

void GameGraphics::setSsao(bool enabled) { renderSystem().setSsaoEnabled(enabled); }
bool GameGraphics::ssao() { return renderSystem().ssaoEnabled(); }
void GameGraphics::setSsaoSettings(const SsaoSettings &settings) {
  const SsaoSettings clamped = settings.clamped();
  renderSystem().setSsaoSettings(clamped);
  m_engine.getComponentManager().forEachComponent<Skybox>([&](Entity entity, Skybox &skybox) {
    if (m_engine.has<Hidden>(entity))
      return;
    skybox.ssaoRadius = clamped.radius;
    skybox.ssaoIntensity = clamped.intensity;
  });
}

SsaoSettings GameGraphics::ssaoSettings() {
  SsaoSettings settings = renderSystem().ssaoSettings();
  if (const Skybox *sky = findSceneSky()) {
    settings.radius = sky->ssaoRadius;
    settings.intensity = sky->ssaoIntensity;
  }
  return settings.clamped();
}

void GameGraphics::setLodBias(float bias) { renderSystem().setLodBias(bias); }
float GameGraphics::lodBias() { return renderSystem().lodBias(); }
void GameGraphics::setSsr(bool enabled) { renderSystem().setSsrEnabled(enabled); }
bool GameGraphics::ssr() { return renderSystem().ssrEnabled(); }
bool GameGraphics::ssrActive() {
  const bool allowed = renderSystem().ssrEnabled();
  if (const Skybox *sky = findSceneSky())
    return allowed && sky->ssrEnabled;
  return false; // a scene without a Skybox does not ask for SSR
}

void GameGraphics::setSsrSettings(const SsrSettings &settings) {
  const SsrSettings clamped = settings.clamped();
  const Skybox *sky = findSceneSky();
  if (!sky) {
    renderSystem().setSsrSettings(clamped); // the scene's part waits for the Skybox a setter makes
    return;
  }
  // The scene's part goes into its Skybox alone, so that the next scene does not start from it. Only when it changes:
  // a player's choice of quality leaves the scene as it is, with values out of their limits too
  renderSystem().setSsrSettings(clamped.withScene(renderSystem().ssrSettings()));
  if (sky->ssr.clamped() != clamped.scene())
    sceneSky().ssr = clamped.scene();
}

SsrSettings GameGraphics::ssrSettings() {
  const SsrSettings settings = renderSystem().ssrSettings();
  if (const Skybox *sky = findSceneSky())
    return settings.withScene(sky->ssr).clamped();
  return settings.clamped();
}

void GameGraphics::setImpostors(bool enabled) { renderSystem().setImpostors(enabled); }
bool GameGraphics::impostors() { return renderSystem().impostorsEnabled(); }
void GameGraphics::setOcclusionCulling(bool enabled) { renderSystem().setOcclusionCulling(enabled); }

bool GameGraphics::occlusionCulling() { return renderSystem().occlusionCulling(); }

void GameGraphics::beginFrame() {
  // A deterministic run draws the same pixels every time
  m_timingFrame = m_dynamicSettings.enabled && !m_engine.m_deterministic;
  if (!m_timingFrame)
    return;
  if (const auto frame = m_frameTimer.poll())
    renderer().setDrawScale(
        m_dynamicResolution.sample(frame->milliseconds, frame->tag, renderScale(), m_dynamicSettings));
  m_frameTimer.begin(renderer().getDrawScale());
}

void GameGraphics::endFrame() {
  if (m_timingFrame)
    m_frameTimer.end();
}
