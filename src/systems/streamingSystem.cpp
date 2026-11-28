// Streaming of scenes by distance: the world file, the per-frame decisions and the area states (see streamingSystem.h).

#include "systems/streamingSystem.h"

#include "components/camera.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "systems/cameraSystem.h"
#include "systems/editorUISystem.h"
#include "systems/sceneSerializer.h"
#include "systems/scriptSystem.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
using json = nlohmann::json;

// A box's nearest point to `point`, as a distance (0 inside it)
float distanceToBox(const glm::vec3 &point, const glm::vec3 &min, const glm::vec3 &max) {
  const glm::vec3 outside = glm::max(glm::max(min - point, point - max), glm::vec3(0.0f));
  return glm::length(outside);
}

bool readVec3(const json &object, const char *key, glm::vec3 &out) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_array() || found->size() != 3)
    return false;
  for (const json &value : *found)
    if (!value.is_number())
      return false;
  out = glm::vec3((*found)[0].get<float>(), (*found)[1].get<float>(), (*found)[2].get<float>());
  return std::isfinite(out.x + out.y + out.z);
}

struct World {
  std::vector<std::string> always;
  std::vector<std::pair<std::string, StreamingArea>> areas; // the scene key is made by the caller
};

// Fills `world` from the file's text; the reason in `error` when it is not a world
bool parseWorld(const json &file, World &world, std::string &error) {
  if (!file.is_object()) {
    error = "it is not a JSON object";
    return false;
  }
  const auto number = [&](const json &object, const char *key, float &out, const std::string &where) {
    const auto found = object.find(key);
    if (found == object.end())
      return true;
    if (!found->is_number() || !std::isfinite(found->get<float>()) || found->get<float>() < 0.0f) {
      error = where + "\"" + key + "\" must be a number, 0 or more";
      return false;
    }
    out = found->get<float>();
    return true;
  };
  float defaultLoad = -1.0f, defaultUnload = -1.0f;
  if (!number(file, "loadDistance", defaultLoad, "") || !number(file, "unloadDistance", defaultUnload, ""))
    return false;

  if (const auto always = file.find("always"); always != file.end()) {
    if (!always->is_array()) {
      error = "\"always\" must be a list of scene files";
      return false;
    }
    for (const json &scene : *always) {
      if (!scene.is_string() || scene.get<std::string>().empty()) {
        error = "\"always\" must be a list of scene files";
        return false;
      }
      world.always.push_back(scene.get<std::string>());
    }
  }

  const auto areas = file.find("areas");
  if (areas == file.end() || !areas->is_array()) {
    error = "it has no \"areas\" list";
    return false;
  }
  for (size_t i = 0; i < areas->size(); ++i) {
    const json &entry = (*areas)[i];
    const std::string where = "area " + std::to_string(i) + ": ";
    if (!entry.is_object() || !entry.contains("scene") || !entry["scene"].is_string() ||
        entry["scene"].get<std::string>().empty()) {
      error = where + "it needs a \"scene\" file";
      return false;
    }
    StreamingArea area;
    area.scene = entry["scene"].get<std::string>();
    const std::string named = "area " + area.scene + ": ";
    const auto bounds = entry.find("bounds");
    if (bounds == entry.end() || !bounds->is_object() || !readVec3(*bounds, "min", area.min) ||
        !readVec3(*bounds, "max", area.max)) {
      error = named + "\"bounds\" needs \"min\" and \"max\", each three numbers";
      return false;
    }
    if (area.min.x > area.max.x || area.min.y > area.max.y || area.min.z > area.max.z) {
      error = named + "bounds min is above max";
      return false;
    }
    area.loadDistance = defaultLoad;
    area.unloadDistance = defaultUnload;
    if (!number(entry, "loadDistance", area.loadDistance, named) ||
        !number(entry, "unloadDistance", area.unloadDistance, named))
      return false;
    if (area.loadDistance < 0.0f || area.unloadDistance < 0.0f) {
      error = named + "no \"loadDistance\" or \"unloadDistance\" (here or at the top of the file)";
      return false;
    }
    if (area.unloadDistance <= area.loadDistance) {
      error = named + "unloadDistance (" + std::to_string(area.unloadDistance) + ") must be greater than loadDistance (" +
              std::to_string(area.loadDistance) + "), or the area would load and unload at the same spot";
      return false;
    }
    world.areas.emplace_back(SceneSerializer::sceneKey(area.scene), std::move(area));
  }
  // A scene is one thing: one area, or an always scene, not both
  std::vector<std::string> keys;
  for (const std::string &scene : world.always)
    keys.push_back(SceneSerializer::sceneKey(scene));
  for (const auto &[key, area] : world.areas)
    keys.push_back(key);
  std::sort(keys.begin(), keys.end());
  if (std::adjacent_find(keys.begin(), keys.end()) != keys.end()) {
    error = "a scene is listed twice (in \"always\" and \"areas\", or in two areas)";
    return false;
  }
  for (const std::string &scene : world.always)
    if (!std::filesystem::exists(EngineConfig::resolveAsset(scene))) {
      error = "the scene " + scene + " does not exist";
      return false;
    }
  for (const auto &[key, area] : world.areas)
    if (!std::filesystem::exists(EngineConfig::resolveAsset(area.scene))) {
      error = "the scene " + area.scene + " does not exist";
      return false;
    }
  return true;
}
} // namespace

const char *streamingStateName(StreamingState state) {
  switch (state) {
  case StreamingState::Unloaded:
    return "unloaded";
  case StreamingState::Loading:
    return "loading";
  case StreamingState::Loaded:
    return "loaded";
  case StreamingState::Unloading:
    return "unloading";
  }
  return "unloaded";
}

bool StreamingSystem::start(std::string_view worldPath, Entity focus) {
  const std::string resolved = EngineConfig::resolveAsset(worldPath);
  const auto refuse = [&](const std::string &why) {
    m_error = std::string(worldPath) + ": " + why;
    LOG_E("[Streaming] %s", m_error.c_str());
    return false;
  };
  std::ifstream stream(resolved);
  if (!stream)
    return refuse("could not open " + resolved);
  json file = json::parse(stream, nullptr, false);
  if (file.is_discarded())
    return refuse("it is not valid JSON");
  World world;
  std::string why;
  if (!parseWorld(file, world, why))
    return refuse(why);

  m_error.clear();
  m_active = true;
  m_focus = focus;
  m_worldPath = std::string(worldPath);
  m_always = world.always;
  m_areas.clear();
  m_warned.clear();
  for (auto &[key, info] : world.areas) {
    Area area;
    area.info = std::move(info);
    area.key = key;
    m_areas.push_back(std::move(area));
  }
  for (const std::string &scene : m_always)
    m_engine.loadSceneAdditive(scene); // does nothing for one that is open or already asked for
  sync();                              // the areas that are open already
  LOG_I("[Streaming] %s: %zu areas, %zu always loaded", m_worldPath.c_str(), m_areas.size(), m_always.size());
  return true;
}

void StreamingSystem::stop(bool unloadAreas) {
  if (!m_active)
    return;
  if (unloadAreas) {
    for (Area &area : m_areas)
      if (area.info.state == StreamingState::Loaded && !isProtected(area) &&
          m_engine.queueStreamed(Engine::PendingScene::Kind::Unload, area.info.scene, area.info.min, area.info.max))
        area.info.state = StreamingState::Unloading;
  }
  m_active = false;
  m_areas.clear();
  m_always.clear();
  m_warned.clear();
}

void StreamingSystem::reset() {
  m_active = false;
  m_areas.clear();
  m_always.clear();
  m_warned.clear();
  m_focus = -1;
}

bool StreamingSystem::focusPosition(glm::vec3 &position) const {
  if (m_focus != -1 && m_engine.getEntityManager().isAlive(m_focus))
    if (const Transform *transform = m_engine.getComponentManager().tryGet<Transform>(m_focus)) {
      position = transform->position;
      return true;
    }
  auto &cameraSystem = m_engine.getSystemManager().getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  if (cameraEntity == -1)
    return false;
  if (const Camera *camera = m_engine.getComponentManager().tryGet<Camera>(cameraEntity)) {
    position = camera->position;
    return true;
  }
  return false;
}

std::vector<StreamingArea> StreamingSystem::areas() const {
  std::vector<StreamingArea> result;
  glm::vec3 focus;
  const bool measured = focusPosition(focus);
  for (const Area &area : m_areas) {
    result.push_back(area.info);
    result.back().distance = measured ? distanceToBox(focus, area.info.min, area.info.max) : -1.0f;
  }
  return result;
}

bool StreamingSystem::isProtected(const Area &area) {
  const EntityManager &entities = m_engine.getEntityManager();
  const int id = entities.findSceneByKey(area.key);
  if (id == -1)
    return false;
  if (id == entities.activeScene())
    return true;
  if (m_focus != -1 && entities.isAlive(m_focus) && entities.sceneOf(m_focus) == id)
    return true;
  // Unsaved edits of the editor are not thrown away. Only while it is open and the game is not a test: what a running
  // game does to its scenes is not an edit (and Stop puts it all back).
  if (m_engine.getSystemManager().getSystem<EditorUISystem>().m_renderUI && !m_engine.isTesting() &&
      m_engine.isSceneDirty(area.info.scene)) {
    if (m_warned.insert(area.key).second)
      LOG_W("[Streaming] %s stays loaded: it has unsaved changes (save the scene to let it stream out)",
            area.info.scene.c_str());
    return true;
  }
  m_warned.erase(area.key);
  return false;
}

void StreamingSystem::announce(const std::vector<Listener> &listeners, const std::string &scene, bool loaded) {
  for (const Listener &listener : listeners)
    listener(scene);
  auto &scripts = m_engine.getSystemManager().getSystem<ScriptSystem>();
  if (loaded)
    scripts.areaLoaded(scene);
  else
    scripts.areaUnloaded(scene);
}

// Brings each area's state in line with the scenes that are open and the requests still waiting, telling the game
void StreamingSystem::sync() {
  const EntityManager &entities = m_engine.getEntityManager();
  for (Area &area : m_areas) {
    const bool open = entities.findSceneByKey(area.key) != -1;
    bool loadWaiting = false, unloadWaiting = false;
    for (const Engine::PendingScene &pending : m_engine.m_pendingScenes)
      if (SceneSerializer::sceneKey(pending.path) == area.key) {
        loadWaiting = loadWaiting || pending.kind == Engine::PendingScene::Kind::Additive;
        unloadWaiting = unloadWaiting || pending.kind == Engine::PendingScene::Kind::Unload;
      }
    StreamingState &state = area.info.state;
    switch (state) {
    case StreamingState::Unloaded:
      if (open) {
        state = StreamingState::Loaded;
        announce(m_loaded, area.info.scene, true);
      } else if (loadWaiting) {
        state = StreamingState::Loading;
      }
      break;
    case StreamingState::Loading:
      if (open) {
        state = StreamingState::Loaded;
        announce(m_loaded, area.info.scene, true);
      } else if (!loadWaiting) {
        state = StreamingState::Unloaded; // the file could not be read: the log says why
        area.failed = true;
      }
      break;
    case StreamingState::Loaded:
      if (!open) {
        state = StreamingState::Unloaded;
        announce(m_unloaded, area.info.scene, false);
      } else if (unloadWaiting) {
        state = StreamingState::Unloading;
      }
      break;
    case StreamingState::Unloading:
      if (!open) {
        state = StreamingState::Unloaded;
        announce(m_unloaded, area.info.scene, false);
      } else if (!unloadWaiting) {
        state = StreamingState::Loaded; // it was refused
      }
      break;
    }
  }
}

void StreamingSystem::update(bool frozen) {
  if (!m_active)
    return;
  sync();
  glm::vec3 focus;
  if (frozen || !focusPosition(focus))
    return;

  // Which to load: the nearest of those in range; which to unload: the farthest of those out of range
  Area *toLoad = nullptr, *toUnload = nullptr;
  float nearest = 0.0f, farthest = 0.0f;
  for (Area &area : m_areas) {
    const float distance = distanceToBox(focus, area.info.min, area.info.max);
    if (distance > area.info.loadDistance)
      area.failed = false; // out of range: a next visit tries again
    if (area.info.state == StreamingState::Unloaded && !area.failed && distance <= area.info.loadDistance &&
        (!toLoad || distance < nearest)) {
      toLoad = &area;
      nearest = distance;
    } else if (area.info.state == StreamingState::Loaded && distance > area.info.unloadDistance &&
               (!toUnload || distance > farthest) && !isProtected(area)) {
      toUnload = &area;
      farthest = distance;
    }
  }
  if (toLoad) {
    if (m_engine.queueStreamed(Engine::PendingScene::Kind::Additive, toLoad->info.scene, toLoad->info.min,
                               toLoad->info.max))
      toLoad->info.state = StreamingState::Loading;
    else
      toLoad->failed = true;
  } else if (toUnload) {
    if (m_engine.queueStreamed(Engine::PendingScene::Kind::Unload, toUnload->info.scene, toUnload->info.min,
                               toUnload->info.max))
      toUnload->info.state = StreamingState::Unloading;
  }
}
