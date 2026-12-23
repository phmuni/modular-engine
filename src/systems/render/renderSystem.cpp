#include "systems/render/renderSystem.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/light.h"
#include "components/model.h"
#include "components/skybox.h"
#include "components/terrain.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "rendering/lightBaker.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderFrame.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneSky.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>

int RenderSystem::drawLevel(const Model &model, const Mesh &mesh) const {
  if (m_capturing || !model.lod)
    return 0;
  return std::clamp(model.lodLevel, 0, mesh.lodCount() - 1);
}

void RenderSystem::updateLods(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                              TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection) {
  // Pixels that one unit across, at distance 1, takes on the render target (an orthographic view: at any distance)
  const float pixelsPerUnit = 0.5f * static_cast<float>(m_renderer.renderSize().y) * projection[1][1];
  const bool orthographic = projection[3][3] == 1.0f;
  const glm::vec3 viewPos = glm::vec3(glm::inverse(view)[3]);
  const float threshold = kLodPixelThreshold * m_lodBias;
  // A model goes to a coarser level only when it is well under the threshold, and back to a finer one as soon as it
  // is over, so one standing at a boundary does not change level every frame
  constexpr float kCoarserBelow = 0.8f;

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const int levels = mesh.lodCount();
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!model.lod || threshold <= 0.0f || levels < 2 || !transform || isHidden(componentManager, entity)) {
      model.lodLevel = 0;
      return;
    }
    const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    const float scale = maxScaleOf(modelMatrix);
    // The closest the model gets to the camera: its bounds' surface (an animated mesh's bounds are 1.5 times the
    // pose's)
    const float radius = mesh.getBoundsRadius() * (mesh.isSkinned() ? 1.0f / 1.5f : 1.0f) * scale;
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    const float distance = orthographic ? 1.0f : std::max(glm::length(center - viewPos) - radius, 1e-3f);
    auto pixels = [&](int level) { return mesh.lodError(level) * scale * pixelsPerUnit / distance; };

    int level = levels - 1;
    while (level > 0 && pixels(level) >= threshold)
      --level;
    const int current = std::clamp(model.lodLevel, 0, levels - 1);
    while (level > current && pixels(level) >= threshold * kCoarserBelow)
      --level;
    model.lodLevel = level;
  });
}

int RenderSystem::impostorFade(const Model &model) const {
  if (m_capturing || model.impostorFade <= 0.0f)
    return 0;
  if (model.impostorFade >= 1.0f)
    return kFadeSteps;
  return std::clamp(static_cast<int>(model.impostorFade * kFadeSteps), 1, kFadeSteps - 1);
}

void RenderSystem::updateImpostors(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                   TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                                   float deltaTime) {
  m_impostors.beginFrame();
  m_impostorModels.clear();
  const bool orthographic = projection[3][3] == 1.0f;
  const bool active = m_impostorsEnabled && m_lodBias > 0.0f && !orthographic;
  const float pixelsPerUnit = 0.5f * static_cast<float>(m_renderer.renderSize().y) * projection[1][1];
  const glm::vec3 viewPos = glm::vec3(glm::inverse(view)[3]);
  const float limit = kImpostorPixels * m_lodBias;
  // Becomes one only when well under the limit, so one standing there does not change every frame
  constexpr float kEnterBelow = 0.9f;
  // Becoming one or no longer takes this long (see impostorFade); at once when the size is far past the limit (a cut
  // to another view, something new)
  constexpr float kFadeSeconds = 0.5f, kCutBelow = 0.75f, kCutAbove = 1.25f;
  // A camera this far below one sees what the pictures do not show
  constexpr float kLowestView = -0.4f;

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const bool before = model.drawnAsImpostor;
    const float fadeBefore = model.impostorFade;
    model.drawnAsImpostor = false;
    model.impostorFade = 0.0f;
    if (!active || model.impostor == ImpostorMode::No || !model.lod || model.opacity < kSoftOpacityEnter)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || isHidden(componentManager, entity) || model.hasHiddenParts() || leftOut(model))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    if (mesh.isSkinned())
      return;
    const bool always = model.impostor == ImpostorMode::Yes;
    const uint32_t triangles = mesh.lodTriangles(drawLevel(model, mesh));
    if (!always && (triangles < kMinImpostorTriangles || m_lightmaps.surfaceOf(entity).w >= 0.0f))
      return;
    const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    const float radius = mesh.getBoundsRadius() * maxScaleOf(modelMatrix);
    const float distance = glm::length(viewPos - center);
    if (distance <= radius)
      return;
    const float size = 2.0f * radius * pixelsPerUnit / distance;
    const bool wanted = size <= limit * (before ? 1.0f : kEnterBelow);
    if (!wanted && (fadeBefore <= 0.0f || size > limit * kCutAbove))
      return;
    if (std::abs(glm::determinant(glm::mat3(modelMatrix))) < 1e-12f)
      return;
    const glm::vec3 eye = glm::vec3(glm::inverse(modelMatrix) * glm::vec4(viewPos, 1.0f)) - mesh.getBoundsCenter();
    if (eye.y < kLowestView * glm::length(eye))
      return;
    const Impostors::Atlas *atlas = m_impostors.request(model, resourceSystem, triangles, always);
    if (!atlas)
      return;
    model.drawnAsImpostor = wanted;
    const float step = deltaTime / kFadeSeconds;
    model.impostorFade = !wanted                                          ? std::max(fadeBefore - step, 0.0f)
                         : fadeBefore <= 0.0f && size < limit * kCutBelow ? 1.0f
                                                                          : std::min(fadeBefore + step, 1.0f);
    if (const int fade = impostorFade(model))
      m_impostorModels.push_back({entity, atlas, distance, fade});
  });
  // Drawn one atlas at a time, the near ones first, as they hide the ones behind
  std::sort(m_impostorModels.begin(), m_impostorModels.end(), [](const ImpostorModel &a, const ImpostorModel &b) {
    return std::tie(a.atlas, b.fade, a.distance, a.entity) < std::tie(b.atlas, a.fade, b.distance, b.entity);
  });

  if (active && m_impostors.hasWanted()) {
    PROFILE_GPU("impostor pictures");
    m_impostors.captureWanted(m_sceneShaders.get(SceneShader::ImpostorPictures), m_renderer, resourceSystem);
  }
}

SkySlots resolveSkySlots(const std::vector<SkyCandidate> &areas, const SkySlots &previous) {
  struct Entry {
    int key;
    int order; // -1 for scene, 0..N-1 for input order
    float coeff;
  };
  std::vector<Entry> coeffs;
  coeffs.push_back({-1, -1, 1.0f});

  struct Indexed {
    const SkyCandidate *candidate;
    int order;
  };
  std::vector<Indexed> sorted;
  sorted.reserve(areas.size());
  for (int i = 0; i < static_cast<int>(areas.size()); ++i) {
    if (areas[i].weight > 0.0f)
      sorted.push_back({&areas[i], i});
  }
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const Indexed &a, const Indexed &b) { return a.candidate->priority < b.candidate->priority; });

  for (const Indexed &item : sorted) {
    const float w = std::clamp(item.candidate->weight, 0.0f, 1.0f);
    if (w <= 0.0f)
      continue;
    for (Entry &e : coeffs)
      e.coeff *= (1.0f - w);
    auto it = std::find_if(coeffs.begin(), coeffs.end(), [&](const Entry &e) { return e.key == item.candidate->key; });
    if (it != coeffs.end())
      it->coeff += w;
    else
      coeffs.push_back({item.candidate->key, item.order, w});
  }

  std::vector<Entry> positive;
  for (const Entry &e : coeffs) {
    if (e.coeff > 1e-6f)
      positive.push_back(e);
  }
  std::sort(positive.begin(), positive.end(), [](const Entry &a, const Entry &b) {
    if (a.coeff != b.coeff)
      return a.coeff > b.coeff;
    if (a.key == -1)
      return true;
    if (b.key == -1)
      return false;
    return a.order < b.order;
  });

  SkySlots out;
  if (positive.empty())
    return out;
  if (positive.size() == 1) {
    out.a = positive[0].key;
    out.b = -2;
    out.blend = 0.0f;
    return out;
  }

  const Entry &first = positive[0];
  const Entry &second = positive[1];
  const float sum = first.coeff + second.coeff;
  if (previous.a == second.key && previous.b == first.key) {
    out.a = previous.a;
    out.b = previous.b;
    out.blend = sum > 0.0f ? first.coeff / sum : 0.0f;
  } else {
    out.a = first.key;
    out.b = second.key;
    out.blend = sum > 0.0f ? second.coeff / sum : 0.0f;
  }
  return out;
}

ResolvedAreaEnvironment evaluateAreaEnvironment(const SceneWorld &world, const glm::vec3 &point) {
  ResolvedAreaEnvironment out;
  struct Candidate {
    const SceneArea *area;
    int index;
    float weight;
  };
  std::vector<Candidate> active;
  for (int i = 0; i < static_cast<int>(world.areas.size()); ++i) {
    const SceneArea &area = world.areas[i];
    if (!area.environment.enabled || !area.hasBounds)
      continue;
    const glm::vec3 clamped = glm::clamp(point, area.min, area.max);
    const float dist = glm::length(point - clamped);
    float weight = 0.0f;
    if (dist <= 0.0f) {
      weight = 1.0f;
    } else if (area.environment.blendDistance > 0.0f && dist < area.environment.blendDistance) {
      const float t = 1.0f - dist / area.environment.blendDistance;
      weight = t * t * (3.0f - 2.0f * t); // smoothstep
    }
    if (weight > 0.0f)
      active.push_back({&area, i, weight});
  }
  if (active.empty())
    return out;

  std::stable_sort(active.begin(), active.end(), [](const Candidate &a, const Candidate &b) {
    return a.area->environment.priority < b.area->environment.priority;
  });

  for (const Candidate &c : active) {
    const AreaEnvironment &env = c.area->environment;
    const float w = c.weight;
    if (env.overrideSkyColor) {
      out.skyColor = out.skyColorWeight > 0.0f ? glm::mix(out.skyColor, env.skyColor, w) : env.skyColor;
      out.skyColorWeight = std::max(out.skyColorWeight, w);
    }
    if (env.overrideSky && !env.skyPath.empty()) {
      out.skies.push_back({c.index, env.priority, w, env.skyPath, env.skyIntensity, env.skyRotation});
    }
    if (env.overrideAmbient) {
      if (out.ambientWeight > 0.0f) {
        out.ambientColor = glm::mix(out.ambientColor, env.ambientColor, w);
        out.ambientIntensity = glm::mix(out.ambientIntensity, env.ambientIntensity, w);
        out.environmentIntensity = glm::mix(out.environmentIntensity, env.environmentIntensity, w);
      } else {
        out.ambientColor = env.ambientColor;
        out.ambientIntensity = env.ambientIntensity;
        out.environmentIntensity = env.environmentIntensity;
      }
      out.ambientWeight = std::max(out.ambientWeight, w);
    }
    if (env.overrideFog) {
      if (out.fogWeight > 0.0f) {
        out.fogColor = glm::mix(out.fogColor, env.fogColor, w);
        out.fogStart = glm::mix(out.fogStart, env.fogStart, w);
        out.fogFinish = glm::mix(out.fogFinish, env.fogFinish, w);
        out.fogDensity = glm::mix(out.fogDensity, env.fogDensity, w);
        if (w >= 0.5f) {
          out.fogEnabled = env.fogEnabled;
          out.fogMode = env.fogMode;
        }
      } else {
        out.fogEnabled = env.fogEnabled;
        out.fogMode = env.fogMode;
        out.fogColor = env.fogColor;
        out.fogStart = env.fogStart;
        out.fogFinish = env.fogFinish;
        out.fogDensity = env.fogDensity;
      }
      out.fogWeight = std::max(out.fogWeight, w);
    }
    if (env.overrideSun) {
      const glm::vec3 dir =
          glm::length(env.sunDirection) > 1e-4f ? glm::normalize(env.sunDirection) : glm::vec3(0.0f, -1.0f, 0.0f);
      if (out.sunWeight > 0.0f) {
        out.sunColor = glm::mix(out.sunColor, env.sunColor, w);
        out.sunIntensity = glm::mix(out.sunIntensity, env.sunIntensity, w);
        const glm::vec3 blended = glm::mix(out.sunDirection, dir, w);
        out.sunDirection = glm::length(blended) > 1e-4f ? glm::normalize(blended) : dir;
      } else {
        out.sunColor = env.sunColor;
        out.sunIntensity = env.sunIntensity;
        out.sunDirection = dir;
      }
      out.sunWeight = std::max(out.sunWeight, w);
      out.sunShadows = env.sunShadows;
    }
    if (env.overrideMusic && !env.music.empty() && w >= 0.5f) {
      out.music = env.music;
      out.musicPriority = env.priority;
      out.musicVolume = env.musicVolume;
      out.musicFade = env.musicFade;
    }
  }
  return out;
}

RenderSystem::~RenderSystem() {
  for (auto &[path, entry] : m_areaSkyCache) {
    if (entry.decodeFuture.valid())
      entry.decodeFuture.wait();
  }
}

void RenderSystem::shutdown() {
  for (auto &[path, entry] : m_areaSkyCache)
    if (entry.decodeFuture.valid())
      entry.decodeFuture.wait();
  m_areaSkyCache.clear();
  m_areaSkySceneId = -1;
  m_areaSkyScenePaths.clear();
  m_activeSlotAPath.clear();
  m_activeSlotBPath.clear();
  m_lastSkySlots = SkySlots{};
  m_lastSkyFadeTime = -1.0f;
  m_skyboxPath.clear();
  m_skyboxTexture = {};

  m_sceneShaders = {};
  m_depthPrepass.shutdown();
  m_ssao.shutdown();
  m_ssr.shutdown();
  m_taa.shutdown();
  m_fog.shutdown();
  m_ibl.shutdown();
  m_cubemaps.shutdown();
  m_lightProbes.shutdown();
  m_lightmaps.shutdown();
  m_impostors.clear();
  m_decals.shutdown();
  m_terrains.shutdown();
  m_occlusionDebugTexture.reset();
  m_renderer.shutdown();
}

int RenderSystem::areaSkyCount(AreaSkyState state) const {
  int count = 0;
  for (const auto &[path, entry] : m_areaSkyCache) {
    if (entry.state == state)
      ++count;
  }
  return count;
}

int RenderSystem::areaSkyDecodesInFlight() const {
  int count = 0;
  for (const auto &[path, entry] : m_areaSkyCache)
    if (entry.decodeFuture.valid())
      ++count;
  return count;
}

AreaSkyState RenderSystem::areaSkyState(const std::string &path) const {
  if (path.empty())
    return AreaSkyState::None;
  if (auto it = m_areaSkyCache.find(path); it != m_areaSkyCache.end())
    return it->second.state;
  const std::string resolved = EngineConfig::resolveAsset(path);
  if (auto it = m_areaSkyCache.find(resolved); it != m_areaSkyCache.end())
    return it->second.state;
  return AreaSkyState::None;
}

bool RenderSystem::areaSkyReady(const std::string &path) const { return areaSkyState(path) == AreaSkyState::Ready; }

void RenderSystem::evictAreaSkyCache() {
  if (m_areaSkyCache.size() <= kMaxAreaSkyEntries)
    return;
  // Every sky the focus is near is kept, not only the two in the slots: evicting one would decode and build it again
  // the next frame, over and over. The cache then holds more than kMaxAreaSkyEntries until the focus moves on.
  std::unordered_set<std::string> inUse{m_activeSlotAPath, m_activeSlotBPath};
  for (const SkyCandidate &cand : m_areaEnv.skies)
    inUse.insert(EngineConfig::resolveAsset(cand.path));
  while (m_areaSkyCache.size() > kMaxAreaSkyEntries) {
    auto victim = m_areaSkyCache.end();
    for (auto it = m_areaSkyCache.begin(); it != m_areaSkyCache.end(); ++it) {
      if (it->second.state != AreaSkyState::Ready || it->second.decodeFuture.valid())
        continue;
      if (inUse.count(it->first))
        continue;
      if (victim == m_areaSkyCache.end() || it->second.lastUsedFrame < victim->second.lastUsedFrame)
        victim = it;
    }
    if (victim == m_areaSkyCache.end())
      break;
    m_areaSkyCache.erase(victim);
  }
}

void RenderSystem::updateAreaSkyCache(ResourceSystem &resourceSystem, bool gammaCorrect) {
  ++m_areaSkyFrame;
  // Advance 0.5 s appear fade for entries that became ready while the focus was in their blend zone
  const auto nowWall = std::chrono::steady_clock::now();
  float fadeDt = 0.0f;
  if (m_lastSkyFadeTime >= 0.0f) {
    const float shaderDt = m_shaderTime >= m_lastSkyFadeTime ? (m_shaderTime - m_lastSkyFadeTime) : 0.0f;
    const float wallDt = std::chrono::duration<float>(nowWall - m_lastSkyFadeWall).count();
    fadeDt = std::clamp(shaderDt > 0.0f ? shaderDt : wallDt, 0.0f, 0.1f);
  }
  m_lastSkyFadeTime = m_shaderTime;
  m_lastSkyFadeWall = nowWall;
  m_areaSkySceneShownTime += fadeDt;
  if (fadeDt > 0.0f) {
    for (auto &[path, entry] : m_areaSkyCache) {
      if (entry.state == AreaSkyState::Ready && entry.appear < 1.0f)
        entry.appear = std::min(1.0f, entry.appear + fadeDt / 0.5f);
    }
  }

  // Queues the decode; it starts below when fewer than kMaxAreaSkyDecodes run
  auto kickPath = [&](const std::string &relPath) {
    if (relPath.empty())
      return;
    const std::string resolved = EngineConfig::resolveAsset(relPath);
    if (m_areaSkyCache.find(resolved) != m_areaSkyCache.end())
      return;
    AreaSkyEntry entry;
    entry.state = AreaSkyState::Decoding;
    entry.lastUsedFrame = m_areaSkyFrame;
    entry.panorama = resourceSystem.loadTexture(resolved);
    m_areaSkyCache.emplace(resolved, std::move(entry));
  };

  // Start background decoding for every area sky listed in the active scene
  if (m_entityManager) {
    const int activeScene = m_entityManager->activeScene();
    if (activeScene != m_areaSkySceneId) {
      for (auto it = m_areaSkyCache.begin(); it != m_areaSkyCache.end();) {
        if (it->second.state == AreaSkyState::Failed)
          it = m_areaSkyCache.erase(it);
        else
          ++it;
      }
      m_areaSkySceneId = activeScene;
      m_areaSkySceneShownTime = 0.0f;
      m_areaSkyScenePaths.clear();
    }
    std::vector<std::string> currentPaths;
    if (const EntityManager::Scene *scene = m_entityManager->findScene(activeScene)) {
      for (const SceneArea &area : scene->world.areas) {
        if (area.environment.enabled && area.environment.overrideSky && !area.environment.skyPath.empty())
          currentPaths.push_back(area.environment.skyPath);
      }
    }
    if (currentPaths != m_areaSkyScenePaths) {
      m_areaSkyScenePaths = std::move(currentPaths);
      for (const std::string &relPath : m_areaSkyScenePaths)
        kickPath(relPath);
    }
  }
  for (const SkyCandidate &cand : m_areaEnv.skies)
    kickPath(cand.path);

  // Maps built with the other gamma setting are rebuilt (the scene sky is too, see Ibl::update); they stay in use
  // until the new ones are made, so the sky does not drop out meanwhile
  std::vector<std::string> waiting; // queued paths, those the focus is near first
  for (const SkyCandidate &cand : m_areaEnv.skies) {
    const std::string resolved = EngineConfig::resolveAsset(cand.path);
    auto it = m_areaSkyCache.find(resolved);
    if (it != m_areaSkyCache.end() && std::find(waiting.begin(), waiting.end(), resolved) == waiting.end() &&
        !it->second.decodeFuture.valid() &&
        (it->second.state == AreaSkyState::Decoding ||
         (it->second.state == AreaSkyState::Ready && it->second.gamma != gammaCorrect)))
      waiting.push_back(resolved);
  }
  // Then first loads before rebuilds of skies far from the focus
  for (const bool rebuilds : {false, true})
    for (const auto &[path, entry] : m_areaSkyCache)
      if (!entry.decodeFuture.valid() &&
          (rebuilds ? entry.state == AreaSkyState::Ready && entry.gamma != gammaCorrect
                    : entry.state == AreaSkyState::Decoding) &&
          std::find(waiting.begin(), waiting.end(), path) == waiting.end())
        waiting.push_back(path);
  int running = areaSkyDecodesInFlight();
  if (!waiting.empty() && running < kMaxAreaSkyDecodes) {
    const int maxSize = gpu::limits().maxTextureSize;
    for (const std::string &path : waiting) {
      if (running >= kMaxAreaSkyDecodes)
        break;
      m_areaSkyCache.find(path)->second.decodeFuture = std::async(std::launch::async, Ibl::decode, path, maxSize);
      ++running;
    }
    m_areaSkyPeakDecodes = std::max(m_areaSkyPeakDecodes, running);
  }

  // At most one GPU map build per frame, outside any render pass
  for (auto &[path, entry] : m_areaSkyCache) {
    if ((entry.state != AreaSkyState::Decoding && entry.state != AreaSkyState::Ready) || !entry.decodeFuture.valid())
      continue;
    if (entry.decodeFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      continue;
    const bool rebuild = entry.state == AreaSkyState::Ready;
    Ibl::DecodedImage decoded = entry.decodeFuture.get();
    if (!decoded.ok()) {
      LOG_W("[Ibl] Cannot read the area sky image %s: %s", path.c_str(), decoded.error.c_str());
      if (rebuild)
        entry.gamma = gammaCorrect; // keeps the maps it has; not tried again until the setting changes
      else
        entry.state = AreaSkyState::Failed;
      continue;
    }
    Ibl::Maps maps = m_ibl.buildMaps(decoded, gammaCorrect);
    if (!maps.ok()) {
      LOG_W("[Ibl] Cannot read the area sky image %s: failed to build maps", path.c_str());
      if (rebuild)
        entry.gamma = gammaCorrect;
      else
        entry.state = AreaSkyState::Failed;
      break;
    }
    entry.maps = std::move(maps);
    entry.gamma = gammaCorrect;
    entry.state = AreaSkyState::Ready;
    entry.lastUsedFrame = m_areaSkyFrame;
    ++m_areaSkyBuildCount;
    if (rebuild) {
      LOG_I("[Ibl] Area sky lighting from %s rebuilt for the gamma setting", path.c_str());
      break;
    }
    bool inBlendZone = false;
    for (const SkyCandidate &cand : m_areaEnv.skies) {
      if (EngineConfig::resolveAsset(cand.path) == path) {
        inBlendZone = true;
        break;
      }
    }
    const bool partOfLoad = m_areaSkySceneShownTime < kAreaSkyLoadWindow;
    entry.appear = inBlendZone && !partOfLoad ? 0.0f : 1.0f;
    LOG_I("[Ibl] Area sky lighting from %s: decoded %dx%d in %.1f ms", path.c_str(), decoded.width, decoded.height,
          decoded.decodeMs);
    evictAreaSkyCache();
    break;
  }
}

namespace {
struct AreaSkyAtPoint {
  std::string path;
  float intensity = 1.0f;
  float rotation = 0.0f;
};

// Returns the highest-priority area sky containing `point` at full weight (inside its box), or nullopt.
std::optional<AreaSkyAtPoint> findAreaSkyAt(const EntityManager *entityManager, const glm::vec3 &point) {
  if (!entityManager)
    return std::nullopt;
  const EntityManager::Scene *scene = entityManager->findScene(entityManager->activeScene());
  if (!scene || scene->world.areas.empty())
    return std::nullopt;
  const ResolvedAreaEnvironment env = evaluateAreaEnvironment(scene->world, point);
  for (auto it = env.skies.rbegin(); it != env.skies.rend(); ++it) {
    if (it->weight >= 1.0f - 1e-6f && !it->path.empty())
      return AreaSkyAtPoint{it->path, it->intensity, it->rotation};
  }
  return std::nullopt;
}
} // namespace

void RenderSystem::renderPipeline(SystemManager &systemManager, ComponentManager &componentManager) {
  updateAreaSkyCache(systemManager.getSystem<ResourceSystem>(),
                     systemManager.getSystem<StateSystem>().isToggled(Toggle::GammaCorrect));
  auto areaSkyPathAt = [this](const glm::vec3 &pos) -> std::string {
    const auto info = findAreaSkyAt(m_entityManager, pos);
    return info ? info->path : std::string();
  };
  // The probes of the open scenes: their baked files are read now, and those with none are captured before this frame
  // is drawn (the capture draws the scene itself)
  if (!m_bakedLightWaits) {
    PROFILE_SCOPE("cubemaps");
    m_cubemaps.update(componentManager, areaSkyPathAt);
  }
  if (!m_bakedLightWaits) {
    PROFILE_SCOPE("light probes");
    m_lightProbes.update(componentManager);
  }
  {
    PROFILE_SCOPE("lightmaps");
    m_lightmaps.update(componentManager, systemManager.getSystem<ResourceSystem>());
  }
  m_decals.update(componentManager, systemManager.getSystem<ResourceSystem>(), m_shaderTime, m_decalSurfaces,
                  m_decalRunning);
  m_lightProbes.updateFlickers(componentManager, m_shaderTime);
  m_lightmaps.updateFlickers(componentManager, m_shaderTime);
  systemManager.getSystem<LightSystem>().setTime(m_shaderTime);
  systemManager.getSystem<LightSystem>().setLightmaps(m_lightmaps.empty() ? nullptr : &m_lightmaps);
  bool captured = false;
  for (Entity entity : m_cubemaps.takePendingCaptures()) {
    // A probe inside an area with a sky waits until that area sky is Ready (do not capture with the wrong sky)
    if (const Transform *t = componentManager.tryGet<Transform>(entity)) {
      if (const auto areaSky = findAreaSkyAt(m_entityManager, t->position)) {
        const AreaSkyState st = areaSkyState(areaSky->path);
        if (st == AreaSkyState::None || st == AreaSkyState::Decoding) {
          m_cubemaps.requeueCapture(entity);
          continue;
        }
      }
    }
    PROFILE_GPU("probe capture");
    if (std::optional<ProbeData> data = captureProbe(systemManager, componentManager, entity)) {
      const Cubemap *probe = componentManager.tryGet<Cubemap>(entity);
      m_cubemaps.setData(entity, std::move(*data), probe ? probe->bakedPath : std::string(), true);
      captured = true;
    }
  }
  if (captured)
    m_cubemaps.update(componentManager, areaSkyPathAt);
  if (m_preparedSamples != -1 && m_preparedSamples != m_renderer.getMsaa())
    prepareSceneShaders(componentManager, systemManager.getSystem<ResourceSystem>());
  Frame(*this, systemManager, componentManager, nullptr).draw();
}

void RenderSystem::bakeSky(ComponentManager &componentManager, bool gammaCorrect, LightBakeScene &scene) {
  const Skybox *sky = findSceneSky(componentManager, m_entityManager);
  const float strength = sky ? std::max(sky->environmentIntensity, 0.0f) : 0.0f;
  if (strength <= 0.0f)
    return;
  m_ibl.update(sky->path.empty() ? std::string() : EngineConfig::resolveAsset(sky->path), gammaCorrect);
  if (!m_ibl.hasMaps()) {
    scene.skyColor = (gammaCorrect ? glm::pow(sky->color, glm::vec3(2.2f)) : sky->color) * strength;
    return;
  }
  scene.skyColor = glm::vec3(sky->intensity * strength);
  scene.skyRotation = glm::radians(sky->rotation);
  scene.skySize = Ibl::kPrefilterSize;
  for (int face = 0; face < 6; ++face) {
    const std::vector<uint8_t> pixels = gpu::read(m_ibl.maps().prefiltered, 0, face); // half floats
    std::vector<glm::vec4> texels(pixels.size() / sizeof(glm::u16vec4));
    for (size_t i = 0; i < texels.size(); ++i) {
      glm::u16vec4 halves;
      std::memcpy(&halves, pixels.data() + i * sizeof(halves), sizeof(halves));
      texels[i] = glm::unpackHalf(halves);
    }
    scene.skyFaces[face].assign(texels.begin(), texels.end());
  }
}

std::optional<ProbeData> RenderSystem::captureProbe(SystemManager &systemManager, ComponentManager &componentManager,
                                                    Entity entity) {
  const Cubemap *probe = componentManager.tryGet<Cubemap>(entity);
  const Transform *transform = componentManager.tryGet<Transform>(entity);
  if (!probe || !transform || m_capturing)
    return std::nullopt;
  ProbeCapture capture;
  capture.position = transform->position;
  capture.resolution = Cubemap::clampResolution(probe->resolution);
  if (const auto areaSky = findAreaSkyAt(m_entityManager, transform->position)) {
    capture.areaSkyPath = areaSky->path;
    capture.areaSkyIntensity = areaSky->intensity;
    capture.areaSkyRotation = areaSky->rotation;
  }
  capture.result.hash = probeHash(transform->position, *probe, capture.areaSkyPath);
  capture.result.resolution = capture.resolution;
  m_capturing = true;
  Frame(*this, systemManager, componentManager, &capture).draw();
  m_capturing = false;
  if (!capture.ok)
    return std::nullopt;
  return std::move(capture.result);
}

void RenderSystem::setTaaSharpness(float amount) {
  m_taaSharpness = std::isfinite(amount) ? std::clamp(amount, 0.0f, 1.0f) : AntialiasingSettings().taaSharpness;
}

void RenderSystem::setSsrEnabled(bool enabled) {
  if (m_ssrEnabled && !enabled) {
    m_ssr.releaseReflections();
  }
  m_ssrEnabled = enabled;
}

void RenderSystem::setTaaEnabled(bool enabled) {
  if (m_taaEnabled && !enabled) {
    m_taa.shutdown();
    m_renderer.postProcess().replaceScene({});
    m_ssr.invalidateHistory();
    m_drawnModels.clear();
    m_beforeJoints = {};
  }
  m_taaEnabled = enabled;
}

void RenderSystem::prepareSceneShaders(ComponentManager &componentManager, ResourceSystem &resourceSystem) {
  m_preparedSamples = m_renderer.getMsaa();
  // The passes a shader may draw in: the scene's, the depth alone (shadows, the prepass), the prepass that keeps the
  // surfaces too, and the TAA's of what moved
  const gpu::PipelineDesc scene = m_renderer.postProcess().sceneFormats();
  gpu::PipelineDesc depth, surfaces, motion;
  depth.depth = surfaces.depth = gpu::Format::Depth;
  surfaces.colors[0] = gpu::Format::RGBA16F;
  motion.colors[0] = gpu::Format::RG16F;
  bool reflections = false, air = false, panorama = false;
  componentManager.forEachComponent<Skybox>([&](Entity, Skybox &sky) {
    reflections = reflections || (m_ssrEnabled && sky.ssrEnabled);
    air = air || sky.volumetricFog.density > 0.0f;
    panorama = panorama || !sky.path.empty();
  });
  const gpu::PipelineDesc &prepass = reflections ? surfaces : depth;
  const bool smooth = scene.samples > 1;
  const auto prepare = [](const Shader &shader, gpu::PipelineDesc desc, gpu::Blend blend = gpu::Blend::None,
                          bool coverage = false, gpu::Topology topology = gpu::Topology::Triangles) {
    desc.blends[0] = blend;
    desc.alphaToCoverage = coverage;
    desc.topology = topology;
    shader.prepare(desc);
  };

  // Each way a surface is drawn, once: which it is, whether its material's alpha cuts it out, whether it blends
  std::set<std::tuple<uint32_t, bool, bool>> looks;
  bool impostors = false;
  componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    // The same models updateImpostors may turn into pictures when far (by the full mesh here: maybe one too many)
    if (!impostors && model.impostor != ImpostorMode::No) {
      const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
      impostors = model.impostor == ImpostorMode::Yes ||
                  (model.lod && !mesh.isSkinned() && mesh.lodTriangles(0) >= kMinImpostorTriangles);
    }
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resourceSystem.getMaterial(handle);
      const AlphaMode mode = material.getAlphaMode();
      const bool blends = mode == AlphaMode::Blend || model.opacity < kSoftOpacityEnter;
      looks.emplace(material.getSurface(), mode == AlphaMode::Mask, blends);
    }
  });
  componentManager.forEachComponent<FarModel>([&](Entity, FarModel &) { impostors = true; });
  impostors = impostors && m_impostorsEnabled;
  if (impostors) // they show through each other as one becomes the other
    for (const auto &look : std::set(looks))
      looks.emplace(std::get<0>(look), std::get<1>(look), true);

  for (const auto &[surface, cutOut, blends] : looks) {
    const uint32_t drawnAs = surface; // a lambda cannot capture a structured binding in C++17
    const auto shaderOf = [&, drawnAs](SurfacePass pass) -> const Shader & {
      return resourceSystem.surfaceShader(drawnAs, pass);
    };
    const CustomShader *custom = resourceSystem.customShader(surface);
    prepare(shaderOf(SurfacePass::Depth), depth);
    if (m_taaEnabled)
      prepare(shaderOf(SurfacePass::Motion), motion);
    if (blends) {
      prepare(shaderOf(cutOut ? SurfacePass::LitCutOut : SurfacePass::Transparent), scene, gpu::Blend::Alpha);
      continue;
    }
    if (reflections || cutOut || (custom && custom->code.cutsHoles))
      prepare(shaderOf(cutOut ? SurfacePass::PrepassCutOut : SurfacePass::Prepass), prepass);
    if (cutOut && surface == 0 && m_cutOutDepthFirst) {
      prepare(shaderOf(SurfacePass::PrepassCutOut), scene, gpu::Blend::Off, smooth);
      prepare(shaderOf(SurfacePass::Lit), scene);
    } else {
      prepare(shaderOf(cutOut ? SurfacePass::LitCutOut : SurfacePass::Lit), scene, gpu::Blend::None,
              smooth && (cutOut || (custom && custom->code.cutout)));
    }
  }

  const auto any = [&](auto kind) {
    bool found = false;
    componentManager.forEachComponent<decltype(kind)>([&](Entity, auto &) { found = true; });
    return found;
  };
  if (any(Skybox()))
    prepare(m_sceneShaders.get(SceneShader::Sky), scene);
  if (any(Terrain())) {
    prepare(m_sceneShaders.get(SceneShader::Terrain), scene);
    prepare(m_sceneShaders.get(SceneShader::TerrainDepth), depth);
    if (reflections)
      prepare(m_sceneShaders.get(SceneShader::TerrainPrepass), prepass);
  }
  componentManager.forEachComponent<Decal>([&](Entity, Decal &decal) {
    const bool multiply = decal.blend == DecalBlend::Multiply;
    prepare(m_sceneShaders.get(multiply ? SceneShader::DecalMultiply : SceneShader::Decal), scene,
            multiply ? gpu::Blend::Multiply : gpu::Blend::Alpha);
  });
  if (impostors) {
    const Shader &impostor = m_sceneShaders.get(SceneShader::Impostor);
    prepare(impostor, scene, gpu::Blend::None, smooth, gpu::Topology::TriangleStrip);
    prepare(impostor, scene, gpu::Blend::Alpha, false, gpu::Topology::TriangleStrip);
    prepare(m_sceneShaders.get(SceneShader::ImpostorPrepass), prepass, gpu::Blend::None, false,
            gpu::Topology::TriangleStrip);
    m_impostors.prepare(m_sceneShaders.get(SceneShader::ImpostorPictures));
  }
  if (panorama || any(Cubemap()))
    m_ibl.ensureShaders();
  if (m_taaEnabled)
    m_taa.ensureShaders();
  if (reflections)
    m_ssr.ensureShaders();
  if (m_ssaoEnabled)
    m_ssao.ensureShaders(m_ssaoSettings.method);
  if (air && m_fogQuality != VolumetricFogQuality::Off)
    m_fog.ensureShaders();
}

void RenderSystem::setVolumetricFogQuality(VolumetricFogQuality quality) {
  if (quality == VolumetricFogQuality::Off)
    m_fog.shutdown();
  m_fogQuality = quality;
}
