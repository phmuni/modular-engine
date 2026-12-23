// Streaming of scenes by distance: the world file, the per-frame decisions and the area states (see streamingSystem.h).

#include "systems/streamingSystem.h"

#include "components/camera.h"
#include "components/transform.h"
#include "editor/editorUISystem.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "scripting/scriptSystem.h"
#include "systems/cameraSystem.h"
#include "systems/sceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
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
  float loadDistance = -1.0f, unloadDistance = -1.0f;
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
  world.loadDistance = defaultLoad;
  world.unloadDistance = defaultUnload;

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
    area.ownDistances = entry.contains("loadDistance") || entry.contains("unloadDistance");
    if (entry.contains("autoBounds") && !entry["autoBounds"].is_boolean()) {
      error = named + "\"autoBounds\" must be true or false";
      return false;
    }
    area.autoBounds = entry.value("autoBounds", false);
    if (!number(entry, "margin", area.margin, named))
      return false;
    if (area.margin < 0.0f) {
      error = named + "\"margin\" must be 0 or more";
      return false;
    }
    if (!number(entry, "loadDistance", area.loadDistance, named) ||
        !number(entry, "unloadDistance", area.unloadDistance, named))
      return false;
    if (area.loadDistance < 0.0f || area.unloadDistance < 0.0f) {
      error = named + "no \"loadDistance\" or \"unloadDistance\" (here or at the top of the file)";
      return false;
    }
    if (area.unloadDistance <= area.loadDistance) {
      error = named + "unloadDistance (" + std::to_string(area.unloadDistance) +
              ") must be greater than loadDistance (" + std::to_string(area.loadDistance) +
              "), or the area would load and unload at the same spot";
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

// The checks of parseWorld for a world made in memory: distances, bounds, and the scene files
bool validateWorld(const StreamingWorld &world, std::string &error) {
  if (world.loadDistance >= 0.0f && world.unloadDistance >= 0.0f && world.unloadDistance <= world.loadDistance) {
    error = "the top-level unloadDistance must be greater than loadDistance";
    return false;
  }
  std::vector<std::string> keys;
  for (const StreamingArea &area : world.areas) {
    const std::string named = "area " + area.scene + ": ";
    if (area.scene.empty()) {
      error = "an area has no scene file";
      return false;
    }
    if (area.load == AreaLoadMode::Distance || area.hasBounds) {
      if (area.min.x > area.max.x || area.min.y > area.max.y || area.min.z > area.max.z) {
        error = named + "bounds min is above max";
        return false;
      }
    }
    if (!std::isfinite(area.margin) || area.margin < 0.0f) {
      error = named + "margin must be 0 or more";
      return false;
    }
    if (area.load == AreaLoadMode::Distance) {
      // Its own distances (per field), or the top-level ones it inherits
      const float load = (area.ownDistances && area.loadDistance >= 0.0f) ? area.loadDistance : world.loadDistance;
      const float unload =
          (area.ownDistances && area.unloadDistance >= 0.0f) ? area.unloadDistance : world.unloadDistance;
      if (!std::isfinite(load) || !std::isfinite(unload) || load < 0.0f || unload < 0.0f) {
        error = named + "no loadDistance or unloadDistance (here or at the top of the file)";
        return false;
      }
      if (unload <= load) {
        error = named + "unloadDistance (" + std::to_string(unload) + ") must be greater than loadDistance (" +
                std::to_string(load) + ")";
        return false;
      }
    }
    if (!std::filesystem::exists(EngineConfig::resolveAsset(area.scene))) {
      error = "the scene " + area.scene + " does not exist";
      return false;
    }
    keys.push_back(SceneSerializer::sceneKey(area.scene));
  }
  for (const std::string &scene : world.always) {
    if (!std::filesystem::exists(EngineConfig::resolveAsset(scene))) {
      error = "the scene " + scene + " does not exist";
      return false;
    }
    keys.push_back(SceneSerializer::sceneKey(scene));
  }
  std::sort(keys.begin(), keys.end());
  if (std::adjacent_find(keys.begin(), keys.end()) != keys.end()) {
    error = "a scene is listed twice (in \"always\" and \"areas\", or in two areas)";
    return false;
  }
  return true;
}

bool readWorldFile(std::string_view path, StreamingWorld &world, std::string &error) {
  const std::string resolved = EngineConfig::resolveAsset(path);
  std::ifstream stream(resolved);
  if (!stream) {
    error = "could not open " + resolved;
    return false;
  }
  json file = json::parse(stream, nullptr, false);
  if (file.is_discarded()) {
    error = "it is not valid JSON";
    return false;
  }
  World parsed;
  if (!parseWorld(file, parsed, error))
    return false;
  world = StreamingWorld();
  world.loadDistance = parsed.loadDistance;
  world.unloadDistance = parsed.unloadDistance;
  world.always = parsed.always;
  for (auto &[key, area] : parsed.areas)
    world.areas.push_back(area);
  return true;
}

bool writeWorldFile(std::string_view path, const StreamingWorld &world, std::string &error) {
  if (!validateWorld(world, error))
    return false;
  // The layout of assets/worlds/demo.json: the top-level distances, always, then one area per line
  // Rounded as typed: a float widened to double would be written as 0.10000000149011612
  auto round4 = [](float value) { return std::round(static_cast<double>(value) * 10000.0) / 10000.0; };
  auto number = [&](float value) { return json(round4(value)).dump(); };
  auto vector = [&](const glm::vec3 &value) {
    return json::array({round4(value.x), round4(value.y), round4(value.z)}).dump();
  };
  std::string text = "{\n";
  if (world.loadDistance >= 0.0f)
    text += " \"loadDistance\": " + number(world.loadDistance) + ",";
  if (world.unloadDistance >= 0.0f)
    text += " \"unloadDistance\": " + number(world.unloadDistance) + ",";
  text += "\n \"always\": " + json(world.always).dump() + ",\n \"areas\": [\n";
  for (size_t i = 0; i < world.areas.size(); ++i) {
    const StreamingArea &area = world.areas[i];
    text += "  {\"scene\": " + json(area.scene).dump() + ", \"bounds\": {\"min\": " + vector(area.min) +
            ", \"max\": " + vector(area.max) + "}";
    if (area.autoBounds)
      text += ", \"autoBounds\": true, \"margin\": " + number(area.margin);
    if (area.ownDistances)
      text +=
          ", \"loadDistance\": " + number(area.loadDistance) + ", \"unloadDistance\": " + number(area.unloadDistance);
    text += i + 1 < world.areas.size() ? "},\n" : "}\n";
  }
  text += " ]\n}\n";
  const std::string resolved = EngineConfig::resolveAsset(path);
  std::ofstream out(resolved);
  if (!out) {
    error = "cannot write " + resolved;
    return false;
  }
  out << text;
  return true;
}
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
  // Pins belong to the world they were made for: another world forgets them, the same one keeps the pins of its areas
  if (std::string(worldPath) != m_worldPath)
    m_pinned.clear();
  m_active = true;
  m_focus = focus;
  m_worldPath = std::string(worldPath);
  m_defaultLoad = world.loadDistance;
  m_defaultUnload = world.unloadDistance;
  m_always = world.always;
  // Carry dynamic script areas (loaded via loadSceneAdditive) across streaming restarts (fix 5)
  std::vector<Area> dynamicAreas;
  for (Area &old : m_areas)
    if (old.dynamic)
      dynamicAreas.push_back(std::move(old));
  m_areas.clear();
  m_warned.clear();
  m_removed.clear();
  for (const std::string &scene : m_always) {
    Area area;
    area.info.scene = scene;
    area.info.load = AreaLoadMode::Always;
    area.info.hasBounds = false;
    area.key = SceneSerializer::sceneKey(scene);
    m_areas.push_back(std::move(area));
  }
  for (auto &[key, info] : world.areas) {
    Area area;
    area.info = std::move(info);
    area.info.load = AreaLoadMode::Distance;
    area.info.hasBounds = true;
    area.key = key;
    m_areas.push_back(std::move(area));
  }
  for (Area &dyn : dynamicAreas)
    if (std::none_of(m_areas.begin(), m_areas.end(), [&](const Area &a) { return a.key == dyn.key; }))
      m_areas.push_back(std::move(dyn));
  prunePins();
  for (const std::string &scene : m_always)
    m_engine.queueAlwaysArea(scene); // non-streamed: loading screen waits, not registered as script area
  sync();                            // the areas that are open already
  LOG_I("[Streaming] %s: %zu areas, %zu always loaded", m_worldPath.c_str(), m_areas.size(), m_always.size());
  return true;
}

bool StreamingSystem::startFromScene(const SceneWorld &sceneWorld, Entity focus) {
  StreamingWorld sw;
  sw.loadDistance = sceneWorld.loadDistance;
  sw.unloadDistance = sceneWorld.unloadDistance;
  for (const SceneArea &sa : sceneWorld.areas) {
    StreamingArea area;
    area.scene = sa.scene;
    area.load = sa.load;
    area.hasBounds = sa.hasBounds;
    area.min = sa.min;
    area.max = sa.max;
    area.ownDistances = sa.ownDistances || sa.ownLoadDistance || sa.ownUnloadDistance;
    const bool hasOwnLoad = sa.ownLoadDistance || (sa.ownDistances && !sa.ownUnloadDistance && sa.loadDistance >= 0.0f);
    const bool hasOwnUnload =
        sa.ownUnloadDistance || (sa.ownDistances && !sa.ownLoadDistance && sa.unloadDistance >= 0.0f);
    area.loadDistance = (hasOwnLoad && sa.loadDistance >= 0.0f) ? sa.loadDistance : sceneWorld.loadDistance;
    area.unloadDistance = (hasOwnUnload && sa.unloadDistance >= 0.0f) ? sa.unloadDistance : sceneWorld.unloadDistance;
    area.autoBounds = sa.autoBounds;
    area.margin = sa.margin;
    sw.areas.push_back(std::move(area));
  }
  std::string why;
  if (!validateWorld(sw, why)) {
    m_error = why;
    LOG_E("[Streaming] %s", m_error.c_str());
    return false;
  }

  // Carry dynamic script areas (loaded via loadSceneAdditive) across streaming restarts (fix 5)
  std::vector<Area> dynamicAreas;
  for (Area &old : m_areas)
    if (old.dynamic)
      dynamicAreas.push_back(std::move(old));

  m_error.clear();
  m_active = true;
  m_focus = focus;
  m_worldPath = sceneWorld.world; // empty for v3 scenes, legacy path if migrated from v2
  m_defaultLoad = sw.loadDistance;
  m_defaultUnload = sw.unloadDistance;
  m_always.clear();
  m_areas.clear();
  m_warned.clear();
  m_removed.clear();
  for (const StreamingArea &info : sw.areas) {
    Area area;
    area.info = info;
    area.key = SceneSerializer::sceneKey(info.scene);
    if (info.load == AreaLoadMode::Always)
      m_always.push_back(info.scene);
    m_areas.push_back(std::move(area));
  }
  for (Area &dyn : dynamicAreas)
    if (std::none_of(m_areas.begin(), m_areas.end(), [&](const Area &a) { return a.key == dyn.key; }))
      m_areas.push_back(std::move(dyn));
  prunePins();
  for (const std::string &scene : m_always)
    m_engine.queueAlwaysArea(scene);
  sync();
  LOG_I("[Streaming] Scene areas: %zu total (%zu always)", m_areas.size(), m_always.size());
  return true;
}

bool StreamingSystem::loadArea(std::string_view scene) {
  const std::string key = SceneSerializer::sceneKey(std::string(scene));
  for (Area &area : m_areas) {
    if (area.key != key)
      continue;
    if (area.info.load != AreaLoadMode::Script) {
      LOG_W("[Streaming] load: %s has load mode \"%s\" (only \"script\" areas can be loaded by script)",
            area.info.scene.c_str(), areaLoadModeName(area.info.load));
      return false;
    }
    if (area.info.state == StreamingState::Loaded || area.info.state == StreamingState::Loading)
      return true;
    if (area.info.state == StreamingState::Unloading) {
      auto &pending = m_engine.m_pendingScenes;
      pending.erase(std::remove_if(pending.begin(), pending.end(),
                                   [&](const Engine::PendingScene &request) {
                                     return request.kind == Engine::PendingScene::Kind::Unload &&
                                            SceneSerializer::sceneKey(request.path) == key;
                                   }),
                    pending.end());
      area.info.state = StreamingState::Loaded;
      return true;
    }
    area.failed = false;
    if (m_engine.queueStreamed(Engine::PendingScene::Kind::Additive, area.info.scene, area.info.min, area.info.max)) {
      area.info.state = StreamingState::Loading;
      return true;
    }
    return false;
  }
  LOG_W("[Streaming] load: %s is not an area of the active scene", std::string(scene).c_str());
  return false;
}

bool StreamingSystem::unloadArea(std::string_view scene) {
  const std::string key = SceneSerializer::sceneKey(std::string(scene));
  for (Area &area : m_areas) {
    if (area.key != key)
      continue;
    if (area.info.load != AreaLoadMode::Script) {
      LOG_W("[Streaming] unload: %s has load mode \"%s\" (only \"script\" areas can be unloaded by script)",
            area.info.scene.c_str(), areaLoadModeName(area.info.load));
      return false;
    }
    if (area.info.state == StreamingState::Unloaded)
      return true;
    if (area.info.state == StreamingState::Loading) {
      auto &pending = m_engine.m_pendingScenes;
      pending.erase(std::remove_if(pending.begin(), pending.end(),
                                   [&](const Engine::PendingScene &request) {
                                     return request.kind == Engine::PendingScene::Kind::Additive &&
                                            SceneSerializer::sceneKey(request.path) == key;
                                   }),
                    pending.end());
      area.info.state = StreamingState::Unloaded;
      if (area.dynamic)
        m_areas.erase(std::remove_if(m_areas.begin(), m_areas.end(), [&](const Area &a) { return a.key == key; }),
                      m_areas.end());
      return true;
    }
    if (area.info.state == StreamingState::Unloading)
      return true;
    // Loaded: active scene cannot be unloaded
    const EntityManager &entities = m_engine.getEntityManager();
    const int id = entities.findSceneByKey(area.key);
    if (id == -1 || id == entities.activeScene())
      return false;
    if (m_engine.queueStreamed(Engine::PendingScene::Kind::Unload, area.info.scene, area.info.min, area.info.max)) {
      area.info.state = StreamingState::Unloading;
      return true;
    }
    return false;
  }
  // Not in m_areas: fall back to unloading an open non-active scene by key
  const EntityManager &entities = m_engine.getEntityManager();
  const int id = entities.findSceneByKey(key);
  if (id != -1 && id != entities.activeScene())
    return m_engine.unloadScene(entities.findScene(id)->path);
  return false;
}

void StreamingSystem::registerScriptArea(std::string_view scene) {
  const std::string key = SceneSerializer::sceneKey(std::string(scene));
  for (const Area &area : m_areas)
    if (area.key == key)
      return; // already listed in the scene's areas
  Area area;
  area.info.scene = std::string(scene);
  area.info.load = AreaLoadMode::Script;
  area.info.hasBounds = false;
  area.info.state = StreamingState::Loading;
  area.key = key;
  area.dynamic = true;
  m_areas.push_back(std::move(area));
}

StreamingWorld StreamingSystem::world() const {
  StreamingWorld result;
  if (!m_active)
    return result;
  result.loadDistance = m_defaultLoad;
  result.unloadDistance = m_defaultUnload;
  result.always = m_always;
  for (const Area &area : m_areas)
    if (!area.dynamic && area.info.load != AreaLoadMode::Always)
      result.areas.push_back(area.info);
  return result;
}

bool StreamingSystem::setWorld(const StreamingWorld &edited, std::string *error) {
  std::string why;
  if (!m_active) {
    why = "no world is streaming";
  }
  StreamingWorld next = edited;
  // An area without its own distances has the top-level ones, whatever it was given
  for (StreamingArea &area : next.areas)
    if (area.load == AreaLoadMode::Distance && !area.ownDistances) {
      area.loadDistance = edited.loadDistance;
      area.unloadDistance = edited.unloadDistance;
    }
  if (!m_active || !validateWorld(next, why)) {
    if (error)
      *error = why;
    return false;
  }
  // The areas that stay keep their state (a loaded one stays loaded); a removed one that is open or loading is
  // unloaded (unloadRemoved), unless the new world still loads its scene as an `always` one
  std::vector<Area> areas;
  for (const std::string &scene : next.always) {
    Area area;
    area.info.scene = scene;
    area.info.load = AreaLoadMode::Always;
    area.info.hasBounds = false;
    area.key = SceneSerializer::sceneKey(scene);
    for (const Area &old : m_areas)
      if (old.key == area.key) {
        area.info.state = old.info.state;
        area.failed = old.failed;
      }
    areas.push_back(std::move(area));
  }
  for (const StreamingArea &info : next.areas) {
    Area area;
    area.info = info;
    area.info.state = StreamingState::Unloaded;
    area.key = SceneSerializer::sceneKey(info.scene);
    for (const Area &old : m_areas)
      if (old.key == area.key) {
        area.info.state = old.info.state;
        area.failed = old.failed;
      }
    areas.push_back(std::move(area));
  }
  // Keep dynamic script areas (opened via loadSceneAdditive)
  for (const Area &old : m_areas)
    if (old.dynamic && std::none_of(areas.begin(), areas.end(), [&](const Area &area) { return area.key == old.key; }))
      areas.push_back(old);
  m_defaultLoad = next.loadDistance;
  m_defaultUnload = next.unloadDistance;
  m_always = next.always;
  for (const Area &old : m_areas) {
    const bool kept = std::any_of(areas.begin(), areas.end(), [&](const Area &area) { return area.key == old.key; });
    if (!kept && old.info.state != StreamingState::Unloaded)
      m_removed.push_back(old);
  }
  // One added back is streamed again, not unloaded
  m_removed.erase(std::remove_if(m_removed.begin(), m_removed.end(),
                                 [&](const Area &removed) {
                                   return std::any_of(areas.begin(), areas.end(),
                                                      [&](const Area &area) { return area.key == removed.key; });
                                 }),
                  m_removed.end());
  m_areas = std::move(areas);
  prunePins();
  for (const std::string &scene : m_always)
    m_engine.queueAlwaysArea(scene);
  sync();
  if (error)
    error->clear();
  return true;
}

void StreamingSystem::stop(bool unloadAreas) {
  if (!m_active)
    return;
  if (unloadAreas) {
    for (Area &area : m_areas)
      if (area.info.load == AreaLoadMode::Distance && area.info.state == StreamingState::Loaded && !isProtected(area) &&
          m_engine.queueStreamed(Engine::PendingScene::Kind::Unload, area.info.scene, area.info.min, area.info.max))
        area.info.state = StreamingState::Unloading;
  }
  m_active = false;
  m_areas.clear();
  m_always.clear();
  m_warned.clear();
  m_removed.clear();
  m_pinned.clear();
  m_holding = false;
}

void StreamingSystem::reset() {
  m_active = false;
  m_areas.clear();
  m_always.clear();
  m_pinned.clear();
  m_warned.clear();
  m_removed.clear();
  m_focus = -1;
  m_holding = false;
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
    result.back().distance =
        (measured && area.info.hasBounds) ? distanceToBox(focus, area.info.min, area.info.max) : -1.0f;
  }
  return result;
}

void StreamingSystem::pin(std::string_view scene, bool pinned) {
  const std::string key = SceneSerializer::sceneKey(std::string(scene));
  if (!pinned) {
    m_pinned.erase(key);
    return;
  }
  m_pinned.insert(key);
  // Kept loaded from now on: an unload waiting for the frame is cancelled (the scene is open all along), and an area
  // that is not loaded starts loading
  for (Area &area : m_areas) {
    if (area.key != key)
      continue;
    if (area.info.state == StreamingState::Unloading) {
      auto &pending = m_engine.m_pendingScenes;
      pending.erase(std::remove_if(pending.begin(), pending.end(),
                                   [&](const Engine::PendingScene &request) {
                                     return request.kind == Engine::PendingScene::Kind::Unload &&
                                            SceneSerializer::sceneKey(request.path) == key;
                                   }),
                    pending.end());
      area.info.state = StreamingState::Loaded;
    } else if (area.info.state == StreamingState::Unloaded &&
               m_engine.queueStreamed(Engine::PendingScene::Kind::Additive, area.info.scene, area.info.min,
                                      area.info.max)) {
      area.info.state = StreamingState::Loading;
    }
  }
}

// The pins of the areas the world has (an area that leaves the world takes its pin with it)
void StreamingSystem::prunePins() {
  for (auto it = m_pinned.begin(); it != m_pinned.end();) {
    const bool inWorld = std::any_of(m_areas.begin(), m_areas.end(), [&](const Area &area) { return area.key == *it; });
    it = inWorld ? std::next(it) : m_pinned.erase(it);
  }
}

bool StreamingSystem::isPinned(std::string_view scene) const {
  return m_pinned.count(SceneSerializer::sceneKey(std::string(scene))) > 0;
}

bool StreamingSystem::keepsLoaded(const std::string &key) {
  for (const Area &area : m_areas)
    if (area.key == key)
      return isProtected(area);
  return false;
}

bool StreamingSystem::isProtected(const Area &area) {
  const EntityManager &entities = m_engine.getEntityManager();
  const int id = entities.findSceneByKey(area.key);
  if (id == -1)
    return false;
  if (m_pinned.count(area.key))
    return true;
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
  const std::vector<Listener> copy = listeners; // a listener may register another
  for (const Listener &listener : copy)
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
  // The game is told after the areas are all brought in line: what it does then (streaming.start of another world,
  // stop) may replace the areas, which must not happen under this loop
  std::vector<std::pair<std::string, bool>> announcements; // scene, loaded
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
        announcements.emplace_back(area.info.scene, true);
      } else if (loadWaiting) {
        state = StreamingState::Loading;
      }
      break;
    case StreamingState::Loading:
      if (open) {
        state = StreamingState::Loaded;
        announcements.emplace_back(area.info.scene, true);
      } else if (!loadWaiting) {
        state = StreamingState::Unloaded; // the file could not be read: the log says why
        area.failed = true;
      }
      break;
    case StreamingState::Loaded:
      if (!open) {
        state = StreamingState::Unloaded;
        announcements.emplace_back(area.info.scene, false);
      } else if (unloadWaiting) {
        state = StreamingState::Unloading;
      }
      break;
    case StreamingState::Unloading:
      if (!open) {
        state = StreamingState::Unloaded;
        announcements.emplace_back(area.info.scene, false);
      } else if (!unloadWaiting) {
        state = StreamingState::Loaded; // it was refused
      }
      break;
    }
  }
  // Drop dynamic script areas (opened via loadSceneAdditive) once they have unloaded
  m_areas.erase(
      std::remove_if(m_areas.begin(), m_areas.end(),
                     [](const Area &area) { return area.dynamic && area.info.state == StreamingState::Unloaded; }),
      m_areas.end());
  for (const auto &[scene, loaded] : announcements)
    announce(loaded ? m_loaded : m_unloaded, scene, loaded);
}

// Removed areas: an open one is unloaded (a protected one stays open, now an ordinary scene), one still loading waits
// until it is open, one whose load failed is forgotten. Also while frozen: removing it was an edit, not streaming.
void StreamingSystem::unloadRemoved() {
  const EntityManager &entities = m_engine.getEntityManager();
  m_removed.erase(std::remove_if(m_removed.begin(), m_removed.end(),
                                 [&](const Area &area) {
                                   bool loadWaiting = false;
                                   for (const Engine::PendingScene &pending : m_engine.m_pendingScenes)
                                     if (SceneSerializer::sceneKey(pending.path) == area.key)
                                       loadWaiting =
                                           loadWaiting || pending.kind == Engine::PendingScene::Kind::Additive;
                                   if (entities.findSceneByKey(area.key) == -1)
                                     return !loadWaiting;
                                   if (!isProtected(area))
                                     m_engine.queueStreamed(Engine::PendingScene::Kind::Unload, area.info.scene,
                                                            area.info.min, area.info.max);
                                   return true;
                                 }),
                  m_removed.end());
}

void StreamingSystem::update(bool frozen) {
  if (!m_active) {
    if (!m_areas.empty())
      sync();
    return;
  }
  sync();
  unloadRemoved();
  glm::vec3 focus;
  const bool hasFocus = focusPosition(focus);
  if (frozen || (!hasFocus && !m_holding))
    return;

  // Which to load: the nearest of those in range; which to unload: the farthest of those out of range. A held point
  // counts as a second focus: the distance is the nearer of the two. Only `distance` areas participate.
  Area *toLoad = nullptr, *toUnload = nullptr;
  float nearest = 0.0f, farthest = 0.0f;
  for (Area &area : m_areas) {
    if (area.info.load != AreaLoadMode::Distance)
      continue;
    float distance = hasFocus ? distanceToBox(focus, area.info.min, area.info.max) : std::numeric_limits<float>::max();
    if (m_holding)
      distance = std::min(distance, distanceToBox(m_hold, area.info.min, area.info.max));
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

void StreamingSystem::hold(const glm::vec3 &point) {
  m_hold = point;
  m_holding = true;
  // Areas near the point that failed before get another try: a teleport there is a new visit
  for (Area &area : m_areas)
    if (area.info.load == AreaLoadMode::Distance &&
        distanceToBox(point, area.info.min, area.info.max) <= area.info.loadDistance)
      area.failed = false;
}

std::pair<int, int> StreamingSystem::holdProgress() const {
  if (!m_holding || !m_active)
    return {0, 0};
  int needed = 0, done = 0;
  for (const Area &area : m_areas) {
    if (area.info.load == AreaLoadMode::Script)
      continue;
    if (area.info.load == AreaLoadMode::Distance &&
        distanceToBox(m_hold, area.info.min, area.info.max) > area.info.loadDistance)
      continue;
    ++needed;
    if (area.info.state == StreamingState::Loaded || area.failed)
      ++done;
  }
  return {needed, done};
}
