// Reading, checking and writing world files (see worldFile.h).

#include "systems/scene/worldFile.h"

#include "foundation/config.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
using json = nlohmann::json;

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

// Fills `world` from the file's text; the reason in `error` when it is not a world
bool parseWorld(const json &file, StreamingWorld &world, std::string &error) {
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
    world.areas.push_back(std::move(area));
  }
  // A scene is one thing: one area, or an always scene, not both
  std::vector<std::string> keys;
  for (const std::string &scene : world.always)
    keys.push_back(SceneSerializer::sceneKey(scene));
  for (const StreamingArea &area : world.areas)
    keys.push_back(SceneSerializer::sceneKey(area.scene));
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
  for (const StreamingArea &area : world.areas)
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
  StreamingWorld parsed;
  if (!parseWorld(file, parsed, error))
    return false;
  world = std::move(parsed);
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
