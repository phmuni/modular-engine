#include "rendering/resources/modelImport.h"

#include "foundation/jsonFile.h"
#include "foundation/logger.h"
#include "rendering/resources/mesh.h"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
constexpr const char *kImportFormat = "keep-model-import";
constexpr int kImportVersion = 1;

// The import file's contents; null when there is none or it is not one (which is logged)
json readImportFile(const std::string &modelDiskPath) {
  const std::string importPath = modelDiskPath + ".import.json";
  std::error_code ec;
  if (modelDiskPath.empty() || !fs::exists(importPath, ec))
    return nullptr;
  std::ifstream in(importPath);
  if (!in)
    return nullptr;
  json data = json::parse(in, nullptr, false);
  const auto listOrNothing = [&](const char *key) { return !data.contains(key) || data[key].is_array(); };
  if (data.is_discarded() || !data.is_object() || !listOrNothing("materials") || !listOrNothing("animations") ||
      (!data.contains("materials") && !data.contains("animations"))) {
    LOG_W("[Resources] %s is not a valid model import file; ignored", importPath.c_str());
    return nullptr;
  }
  return data;
}

std::string animationFile(const json &entry) {
  if (entry.is_string())
    return entry.get<std::string>();
  return entry.is_object() && entry.contains("file") && entry["file"].is_string() ? entry["file"].get<std::string>()
                                                                                  : std::string();
}
} // namespace

std::vector<ModelAnimation> readModelAnimations(const std::string &modelDiskPath) {
  std::vector<ModelAnimation> files;
  const json data = readImportFile(modelDiskPath);
  if (!data.is_object() || !data.contains("animations"))
    return files;
  for (const json &entry : data["animations"]) {
    ModelAnimation animation;
    animation.file = animationFile(entry);
    if (animation.file.empty()) {
      LOG_W("[Resources] %s.import.json: an animation names no file; ignored", modelDiskPath.c_str());
      continue;
    }
    if (entry.is_object()) {
      if (entry.contains("name") && entry["name"].is_string())
        animation.options.name = entry["name"].get<std::string>();
      if (entry.contains("bones") && entry["bones"].is_object())
        for (const auto &[source, target] : entry["bones"].items())
          if (target.is_string() || target.is_null())
            animation.options.bones[source] = target.is_string() ? target.get<std::string>() : std::string();
    }
    files.push_back(std::move(animation));
  }
  return files;
}

bool setModelAnimation(const std::string &modelDiskPath, const std::string &file, bool used,
                       const ClipSharing::Options &options) {
  json data = readImportFile(modelDiskPath);
  std::error_code ec;
  if (!data.is_object()) {
    if (fs::exists(modelDiskPath + ".import.json", ec))
      return false; // someone's file, that does not read: not ours to write over
    data = json::object();
  }
  json entry = file; // as short as it can be
  if (!options.name.empty() || !options.bones.empty()) {
    entry = {{"file", file}};
    if (!options.name.empty())
      entry["name"] = options.name;
    for (const auto &[source, target] : options.bones)
      entry["bones"][source] = target.empty() ? json(nullptr) : json(target);
  }
  json files = json::array();
  bool there = false;
  if (data.contains("animations"))
    for (const json &existing : data["animations"]) {
      if (animationFile(existing) != file) {
        files.push_back(existing);
      } else if (used && !there) {
        files.push_back(entry);
        there = true;
      }
    }
  if (used && !there)
    files.push_back(entry);
  data["format"] = kImportFormat;
  data["version"] = kImportVersion;
  data["animations"] = std::move(files);
  return JsonFile::write(modelDiskPath + ".import.json", data);
}

std::vector<ModelImportEntry> readModelImport(const std::string &modelDiskPath) {
  std::vector<ModelImportEntry> entries;
  const json data = readImportFile(modelDiskPath);
  if (!data.is_object() || !data.contains("materials"))
    return entries;
  for (const json &item : data["materials"]) {
    if (!item.is_object() || !item.contains("file") || !item["file"].is_string())
      continue;
    ModelImportEntry entry;
    entry.index = item.contains("index") && item["index"].is_number_integer() ? item["index"].get<int>() : -1;
    entry.name = item.contains("name") && item["name"].is_string() ? item["name"].get<std::string>() : std::string();
    entry.file = item["file"].get<std::string>();
    if (!entry.file.empty())
      entries.push_back(std::move(entry));
  }
  return entries;
}

bool writeModelImport(const std::string &modelDiskPath, const std::vector<ModelImportEntry> &entries) {
  json data = readImportFile(modelDiskPath); // what else it holds stays
  if (!data.is_object())
    data = json::object();
  data["format"] = kImportFormat;
  data["version"] = kImportVersion;
  json materials = json::array();
  for (const ModelImportEntry &entry : entries)
    materials.push_back({{"index", entry.index}, {"name", entry.name}, {"file", entry.file}});
  data["materials"] = std::move(materials);
  return JsonFile::write(modelDiskPath + ".import.json", data);
}

std::unordered_map<int, std::string> resolveModelImport(const std::string &modelDiskPath,
                                                        const std::vector<MtlMaterialData> &mtlMaterials) {
  std::unordered_map<int, std::string> matched;
  const std::vector<ModelImportEntry> entries = readModelImport(modelDiskPath);
  if (entries.empty())
    return matched;
  const int count = static_cast<int>(mtlMaterials.size());
  for (const ModelImportEntry &entry : entries) {
    // 1. Same index and same name
    if (entry.index >= 0 && entry.index < count && mtlMaterials[static_cast<size_t>(entry.index)].name == entry.name) {
      matched[entry.index] = entry.file;
      continue;
    }
    // 2. Fallback: match by name alone (e.g. model re-exported with reordered materials)
    int byName = -1;
    if (!entry.name.empty()) {
      for (int i = 0; i < count; ++i) {
        if (mtlMaterials[static_cast<size_t>(i)].name == entry.name && matched.find(i) == matched.end()) {
          byName = i;
          break;
        }
      }
    }
    if (byName >= 0) {
      matched[byName] = entry.file;
    } else {
      LOG_W("[Material] %s: import entry %d (\"%s\") matches no material in the model; skipped", modelDiskPath.c_str(),
            entry.index, entry.name.c_str());
    }
  }
  return matched;
}
