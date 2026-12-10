// Engine: baked lighting (see components/lightProbeVolume.h). A bake fills each light probe volume's points with the
// light that reaches them: the scene drawn from the point onto a small cube (RenderSystem::captureLightProbe) with the
// static models alone and the mixed lights alone. What a capture sees is lit by direct light, so a point gets the sky
// and the first bounce; a second round, with the surfaces also lit by what the first one found, adds the next bounce.

#include "foundation/core/engine.h"

#include "components/animationStateMachine.h"
#include "components/hidden.h"
#include "components/lightProbeVolume.h"
#include "components/model.h"
#include "components/name.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "systems/lightSystem.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/transformSystem.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>

namespace {
constexpr int kBounces = 2;
constexpr float kFrameBudgetMs = 60.0f; // of baking in each frame of the editor

uint64_t hashBytes(const void *data, size_t size, uint64_t hash) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  return hash;
}
// To a thousandth, so a value that went through a scene file still counts as the same
void mix(uint64_t &hash, float value) {
  const int64_t rounded = std::isfinite(value) ? std::llround(std::clamp(value, -1e12f, 1e12f) * 1000.0) : 0;
  hash = hashBytes(&rounded, sizeof(rounded), hash);
}
void mix(uint64_t &hash, const glm::vec3 &value) {
  mix(hash, value.x);
  mix(hash, value.y);
  mix(hash, value.z);
}
void mix(uint64_t &hash, const std::string &text) { hash = hashBytes(text.data(), text.size(), hash); }
constexpr uint64_t kHashStart = 1469598103934665603ull;

std::string fileSafe(const std::string &name, const std::string &fallback) {
  std::string safe;
  for (unsigned char c : name)
    safe += (std::isalnum(c) || c == '-' || c == '_') ? static_cast<char>(c) : '_';
  return safe.empty() ? fallback : safe;
}
} // namespace

// Where a volume's file goes: its own bakedPath when the project chose one (absolute, or starting with ../), else
// lighting/<scene file name>/<entity name>.lightprobes relative to assets/
std::string Engine::lightingFile(Entity entity) {
  const std::string &current = m_componentManager.get<LightProbeVolume>(entity).bakedPath;
  if (std::filesystem::path(current).is_absolute() || current.compare(0, 3, "../") == 0)
    return current;
  std::string stem = "untitled";
  const int scene = m_entityManager.sceneOf(entity);
  if (const EntityManager::Scene *open = m_entityManager.findScene(scene))
    if (!open->path.empty())
      stem = fileSafe(std::filesystem::path(open->path).stem().string(), "scene");
  auto nameOf = [&](Entity volume) {
    const Name *name = m_componentManager.tryGet<Name>(volume);
    return fileSafe(name ? name->name : std::string(), "volume");
  };
  std::string name = nameOf(entity);
  m_componentManager.forEachComponent<LightProbeVolume>([&](Entity other, LightProbeVolume &) {
    if (other < entity && m_entityManager.sceneOf(other) == scene && nameOf(other) == name)
      name = nameOf(entity) + "_" + std::to_string(entity);
  });
  return "lighting/" + stem + "/" + name + ".lightprobes";
}

// Everything a bake of this volume depends on. The scene's part is a sum, so the order of the entities does not matter.
uint64_t Engine::lightingHash(Entity entity) {
  const Transform &place = m_componentManager.get<Transform>(entity);
  const LightProbeVolume &volume = m_componentManager.get<LightProbeVolume>(entity);
  uint64_t hash = kHashStart;
  mix(hash, place.position);
  mix(hash, volume.size);
  mix(hash, glm::vec3(volume.pointCounts()));
  uint64_t scene = 0;
  auto &resources = m_systemManager.getSystem<ResourceSystem>();
  m_componentManager.forEachComponent<Model>([&](Entity id, Model &model) {
    const Transform *transform = m_componentManager.tryGet<Transform>(id);
    if (!model.isStatic || !transform || has<Hidden>(id))
      return;
    uint64_t one = kHashStart;
    mix(one, transform->position);
    mix(one, transform->rotation);
    mix(one, transform->scale);
    mix(one, model.opacity);
    const Mesh &mesh = resources.getMesh(model.meshHandle);
    mix(one, mesh.getBoundsCenter());
    mix(one, mesh.getBoundsRadius());
    for (uint32_t handle : model.materialHandles) {
      const Material &material = resources.getMaterial(handle);
      mix(one, material.getDiffuseColor());
      mix(one, glm::vec3(material.getBaseColorFactor()));
      mix(one, material.getEmissionColor() * material.getEmissionStrength());
    }
    scene += one;
  });
  m_componentManager.forEachComponent<Light>([&](Entity id, Light &light) {
    if (light.mode != LightMode::Mixed)
      return;
    const Transform *transform = m_componentManager.tryGet<Transform>(id);
    uint64_t one = kHashStart + 1;
    mix(one, static_cast<float>(light.type));
    mix(one, LightSystem::worldPosition(light, transform));
    mix(one, LightSystem::worldDirection(light, transform));
    mix(one, light.color);
    mix(one, light.intensity);
    mix(one, glm::vec3(light.range, light.cutOff, light.outerCutOff));
    mix(one, glm::vec3(light.castShadows ? 1.0f : 0.0f, light.shadowRange, 0.0f));
    scene += one;
  });
  if (const Skybox *sky = findSceneSky()) {
    uint64_t one = kHashStart + 2;
    mix(one, sky->path);
    mix(one, sky->color);
    mix(one, sky->intensity);
    mix(one, sky->rotation);
    scene += one;
  }
  return hashBytes(&scene, sizeof(scene), hash);
}

bool Engine::startLightingBake() {
  if (m_lightingBake)
    return true;
  if (isTesting()) {
    LOG_W("[Lighting] Not baking while the game is testing in the editor: stop it first");
    return false;
  }
  LightingBake bake;
  m_componentManager.forEachComponent<LightProbeVolume>([&](Entity entity, LightProbeVolume &volume) {
    const Transform *transform = m_componentManager.tryGet<Transform>(entity);
    if (!transform || has<Hidden>(entity))
      return;
    LightingBake::Volume job;
    job.entity = entity;
    job.data.counts = volume.pointCounts();
    const glm::vec3 half = glm::max(volume.size, glm::vec3(0.01f)) * 0.5f;
    job.data.lo = transform->position - half;
    job.data.hi = transform->position + half;
    job.data.hash = lightingHash(entity);
    job.data.points.resize(static_cast<size_t>(job.data.counts.x) * job.data.counts.y * job.data.counts.z);
    bake.total += static_cast<int>(job.data.points.size()) * kBounces;
    bake.volumes.push_back(std::move(job));
  });
  if (bake.volumes.empty()) {
    LOG_W("[Lighting] Nothing to bake: the open scenes have no Light Probe Volume");
    return false;
  }
  bool anyStatic = false;
  m_componentManager.forEachComponent<Model>([&](Entity, Model &model) { anyStatic = anyStatic || model.isStatic; });
  if (!anyStatic)
    LOG_W("[Lighting] No model is marked Static, so the bake sees only the sky (Lighting > Mark Still Models as Static)");
  bake.start = std::chrono::steady_clock::now();
  m_lightingBake = std::move(bake);
  return true;
}

// Bakes points for about that long. True while there is more to do.
bool Engine::stepLightingBake(float milliseconds) {
  if (!m_lightingBake)
    return false;
  for (const LightingBake::Volume &volume : m_lightingBake->volumes)
    if (isTesting() || !isAlive(volume.entity) || !has<LightProbeVolume>(volume.entity) || !has<Transform>(volume.entity)) {
      LOG_W("[Lighting] The bake was stopped: %s", isTesting() ? "the game started" : "a volume is gone");
      cancelLightingBake();
      return false;
    }
  LightingBake &bake = *m_lightingBake;
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  auto &lights = m_systemManager.getSystem<LightSystem>();

  // Only what is static is in the picture, and only the mixed lights shine. Put back below, before anything else runs.
  std::vector<Entity> hidden;
  m_componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (!model.isStatic && !has<Hidden>(entity))
      hidden.push_back(entity);
  });
  for (Entity entity : hidden)
    m_componentManager.addInPlace<Hidden>(entity);
  renderSystem.markBatchesDirty();
  lights.setBaking(true);

  const auto start = std::chrono::steady_clock::now();
  bool roundDone = false, failed = false;
  while (!roundDone) {
    LightingBake::Volume &volume = bake.volumes[bake.volume];
    const std::optional<Sh9> light = renderSystem.captureLightProbe(
        m_systemManager, m_componentManager, volume.data.pointPosition(bake.point), bake.bounce > 0);
    if (!light) {
      failed = true;
      break;
    }
    LightProbeData::Point &point = volume.data.points[static_cast<size_t>(bake.point)];
    for (size_t i = 0; i < point.size(); ++i)
      point[i] = (*light)[i];
    ++bake.done;
    if (++bake.point >= static_cast<int>(volume.data.points.size())) {
      bake.point = 0;
      if (++bake.volume >= bake.volumes.size()) {
        bake.volume = 0;
        ++bake.bounce;
        roundDone = true;
      }
    }
    if (std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count() >= milliseconds)
      break;
  }

  lights.setBaking(false);
  for (Entity entity : hidden)
    m_componentManager.removeComponent<Hidden>(entity);
  renderSystem.markBatchesDirty();

  if (failed) { // rather than a file that says the room is black
    LOG_E("[Lighting] The bake failed: the scene could not be drawn from a light probe");
    cancelLightingBake();
    return false;
  }
  if (roundDone) {
    LightProbes &probes = renderSystem.lightProbes();
    const bool finished = bake.bounce >= kBounces;
    const bool undoable = finished && m_playMode == PlayMode::Editing && !hasOpenCheckpoint();
    if (undoable)
      beginCheckpoint();
    int written = 0;
    for (LightingBake::Volume &volume : bake.volumes) {
      LightProbeVolume &component = m_componentManager.get<LightProbeVolume>(volume.entity);
      if (finished) {
        const std::string path = lightingFile(volume.entity);
        if (!writeLightProbeFile(EngineConfig::resolveAsset(path), volume.data)) {
          LOG_E("[Lighting] Cannot write %s", EngineConfig::resolveAsset(path).c_str());
          probes.reload(volume.entity);
          continue;
        }
        ++written;
        if (component.bakedPath != path) {
          component.bakedPath = path;
          m_dirtyValid = false;
        }
      }
      probes.setData(volume.entity, volume.data, component.bakedPath);
    }
    probes.update(m_componentManager);
    if (undoable)
      endCheckpoint();
    if (finished) {
      LOG_I("[Lighting] Baked %d of %zu volumes (%d points, %d bounces) in %.1f s", written, bake.volumes.size(),
            bake.total / kBounces, kBounces,
            std::chrono::duration<double>(std::chrono::steady_clock::now() - bake.start).count());
      m_lastLightingBake = written;
      m_lightingBake.reset();
      return false;
    }
  }
  return true;
}

int Engine::bakeLighting() {
  cancelLightingBake();
  m_lastLightingBake = 0;
  if (!startLightingBake())
    return 0;
  while (stepLightingBake(std::numeric_limits<float>::max())) {
  }
  return m_lastLightingBake;
}

void Engine::cancelLightingBake() {
  if (!m_lightingBake)
    return;
  LightProbes &probes = m_systemManager.getSystem<RenderSystem>().lightProbes();
  for (const LightingBake::Volume &volume : m_lightingBake->volumes)
    probes.reload(volume.entity); // the round that was shown while baking the next
  m_lightingBake.reset();
}

float Engine::lightingBakeProgress() const {
  return m_lightingBake ? static_cast<float>(m_lightingBake->done) / static_cast<float>(std::max(m_lightingBake->total, 1))
                        : -1.0f;
}

void Engine::updateLightingBake() {
  if (m_lightingBake)
    stepLightingBake(kFrameBudgetMs);
}

int Engine::clearLighting() {
  if (isTesting()) {
    LOG_W("[Lighting] Not while the game is testing in the editor: stop it first");
    return 0;
  }
  cancelLightingBake();
  const bool undoable = m_playMode == PlayMode::Editing && !hasOpenCheckpoint();
  if (undoable)
    beginCheckpoint();
  int cleared = 0;
  m_componentManager.forEachComponent<LightProbeVolume>([&](Entity, LightProbeVolume &volume) {
    if (volume.bakedPath.empty())
      return;
    volume.bakedPath.clear(); // the file stays, for undo
    m_dirtyValid = false;
    ++cleared;
  });
  m_systemManager.getSystem<RenderSystem>().lightProbes().update(m_componentManager);
  if (undoable)
    endCheckpoint();
  return cleared;
}

bool Engine::isLightingStale(Entity entity) {
  if (!isAlive(entity) || !has<LightProbeVolume>(entity) || !has<Transform>(entity))
    return false;
  LightProbes &probes = m_systemManager.getSystem<RenderSystem>().lightProbes();
  probes.update(m_componentManager);
  const LightProbeData *data = probes.data(entity);
  return data && data->hash != lightingHash(entity);
}

int Engine::markStillModelsStatic() {
  // Anything that can move it, on it or on what it hangs from
  auto moves = [&](Entity entity) {
    for (int depth = 0; entity != -1 && depth < 1000; ++depth) {
      const RigidBody *body = m_componentManager.tryGet<RigidBody>(entity);
      if ((body && body->type != BodyType::Static) || has<Animator>(entity) || has<AnimationStateMachine>(entity) ||
          has<CharacterController>(entity) || has<Script>(entity) || has<Joint>(entity) || has<NavAgent>(entity))
        return true;
      const Parent *parent = m_componentManager.tryGet<Parent>(entity);
      entity = parent ? parent->entity : Entity(-1);
    }
    return false;
  };
  std::vector<Entity> still;
  m_componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (!model.isStatic && !moves(entity))
      still.push_back(entity);
  });
  if (still.empty())
    return 0;
  const bool undoable = m_playMode == PlayMode::Editing && !hasOpenCheckpoint();
  if (undoable)
    beginCheckpoint();
  for (Entity entity : still)
    m_componentManager.get<Model>(entity).isStatic = true;
  m_dirtyValid = false;
  if (undoable)
    endCheckpoint();
  LOG_I("[Lighting] Marked %zu models as Static", still.size());
  return static_cast<int>(still.size());
}
