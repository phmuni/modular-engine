// Engine: cubemaps, baking them to files and capturing them again (see components/cubemap.h).

#include "engine/engine.h"

#include "components/name.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/cubemaps.h"
#include "systems/render/renderSystem.h"
#include <algorithm>
#include <cctype>
#include <filesystem>

namespace {
// A name that is safe as a file name on every platform: letters, digits, '-' and '_'
std::string fileSafe(const std::string &name, const std::string &fallback) {
  std::string safe;
  for (unsigned char c : name)
    safe += (std::isalnum(c) || c == '-' || c == '_') ? static_cast<char>(c) : '_';
  return safe.empty() ? fallback : safe;
}

// A path the project chose itself: absolute, or relative to the executable like "../tests/..." (a plain path is
// relative to assets/, which bake fills in)
bool isExplicitPath(const std::string &path) {
  return std::filesystem::path(path).is_absolute() || path.compare(0, 3, "../") == 0;
}
} // namespace

// Where the probe's baked file goes: its own bakedPath when that is an absolute path or one starting with ../ (a
// project can put the files anywhere; only a .probe, so that a scene cannot have a bake write over some other file),
// else probes/<scene file name>/<entity name>.probe relative to assets/. Two probes of one scene with the same name are
// told apart by their entity numbers (the lower one keeps the plain name).
std::string Engine::cubemapFile(Entity entity) {
  const Cubemap &probe = m_componentManager.get<Cubemap>(entity);
  if (isExplicitPath(probe.bakedPath) && std::filesystem::path(probe.bakedPath).extension() == ".probe")
    return probe.bakedPath;
  std::string stem = "untitled";
  const int scene = m_entityManager.sceneOf(entity);
  if (const EntityManager::Scene *open = m_entityManager.findScene(scene))
    if (!open->path.empty())
      stem = fileSafe(std::filesystem::path(open->path).stem().string(), "scene");
  auto nameOf = [&](Entity probeEntity) {
    const Name *name = m_componentManager.tryGet<Name>(probeEntity);
    return fileSafe(name ? name->name : std::string(), "probe");
  };
  std::string name = nameOf(entity);
  m_componentManager.forEachComponent<Cubemap>([&](Entity other, Cubemap &) {
    if (other < entity && m_entityManager.sceneOf(other) == scene && nameOf(other) == name)
      name = nameOf(entity) + "_" + std::to_string(entity);
  });
  return "probes/" + stem + "/" + name + ".probe";
}

bool Engine::captureCubemap(Entity entity, bool write) {
  if (!m_entityManager.isAlive(entity) || !m_componentManager.has<Cubemap>(entity) ||
      !m_componentManager.has<Transform>(entity))
    return false;
  if (write && m_editing.isTesting()) {
    LOG_W("[Probes] Not baking while the game is testing in the editor: stop it first");
    return false;
  }
  auto &renderSystem = m_systemManager.getSystem<RenderSystem>();
  Cubemaps &probes = renderSystem.cubemaps();
  probes.update(m_componentManager); // it may have been added since the last frame
  std::optional<ProbeData> data = renderSystem.captureProbe(m_systemManager, m_componentManager, entity);
  if (!data) {
    LOG_W("[Probes] Capturing the probe of entity %d failed", static_cast<int>(entity));
    return false;
  }
  Cubemap &probe = m_componentManager.get<Cubemap>(entity);
  LOG_I("[Probes] Captured entity %d at %d x %d in %.1f ms", static_cast<int>(entity), data->resolution,
        data->resolution, renderSystem.lastCaptureMs());
  std::string source = probe.bakedPath;
  if (write) {
    const std::string path = cubemapFile(entity);
    if (!writeProbeFile(EngineConfig::resolveAsset(path), *data)) {
      LOG_E("[Probes] Cannot write %s", EngineConfig::resolveAsset(path).c_str());
      return false;
    }
    if (probe.bakedPath != path) {
      // The path is part of the scene (and of its undo history, like any edit of it)
      probe.bakedPath = path;
      m_editing.contentsChanged();
    }
    source = path;
  }
  probes.setData(entity, std::move(*data), source, true);
  probes.update(m_componentManager);
  return true;
}

bool Engine::bakeCubemap(Entity entity) {
  const bool undoable = m_editing.m_playMode == EngineEditing::PlayMode::Editing && !m_editing.hasOpenCheckpoint();
  if (undoable)
    m_editing.beginCheckpoint();
  const bool baked = captureCubemap(entity, true);
  if (undoable)
    m_editing.endCheckpoint();
  m_editing.m_bakeReport = baked ? EngineEditing::BakeReport{"Cubemap baked: save the scene to keep it", false}
                                 : EngineEditing::BakeReport{"The cubemap could not be baked: see the log", true};
  return baked;
}

int Engine::bakeCubemaps() {
  std::vector<Entity> all;
  m_componentManager.forEachComponent<Cubemap>([&](Entity entity, Cubemap &) { all.push_back(entity); });
  std::sort(all.begin(), all.end());
  const bool undoable = m_editing.m_playMode == EngineEditing::PlayMode::Editing && !m_editing.hasOpenCheckpoint();
  if (undoable)
    m_editing.beginCheckpoint();
  int baked = 0;
  for (Entity entity : all)
    if (captureCubemap(entity, true))
      ++baked;
  if (undoable)
    m_editing.endCheckpoint();
  LOG_I("[Probes] Baked %d of %d cubemaps", baked, static_cast<int>(all.size()));
  const std::string count = std::to_string(baked) + " of " + std::to_string(all.size());
  m_editing.m_bakeReport =
      all.empty() ? EngineEditing::BakeReport{"No cubemaps to bake in the open scenes", false}
      : baked < static_cast<int>(all.size())
          ? EngineEditing::BakeReport{"Cubemaps baked: " + count + "; see the log for the others", true}
          : EngineEditing::BakeReport{"Cubemaps baked: " + count + "; save the scene to keep them", false};
  return baked;
}

bool Engine::refreshCubemap(Entity entity) { return captureCubemap(entity, false); }

int Engine::cubemapCount() { return m_systemManager.getSystem<RenderSystem>().cubemaps().count(); }

int Engine::cubemapCaptures() { return m_systemManager.getSystem<RenderSystem>().cubemaps().captureCount(); }
