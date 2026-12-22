// Extracting a model's materials and embedded textures into files, and reading `<model>.import.json` link files.

#include "rendering/resources/modelExtract.h"

#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/meshGlbImages.h"
#include "systems/materialFile.h"
#include "systems/resourceSystem.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stb_image/stb_image.h>
#include <stb_image/stb_image_write.h>
#include <tiny_gltf_loader/tiny_gltf_v3.h>
#include <unordered_set>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
constexpr const char *kImportFormat = "modular-engine-model-import";
constexpr int kImportVersion = 1;

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

bool writeBytesAtomic(const std::string &diskPath, const uint8_t *data, size_t size) {
  std::error_code ec;
  const fs::path target(diskPath);
  if (target.has_parent_path())
    fs::create_directories(target.parent_path(), ec);
  const std::string tmp = diskPath + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out || !out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size))) {
      fs::remove(tmp, ec);
      return false;
    }
    out.flush();
    if (!out) {
      fs::remove(tmp, ec);
      return false;
    }
  }
  fs::rename(tmp, target, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}

bool writePngAtomic(const std::string &diskPath, int width, int height, int channels, const unsigned char *pixels) {
  std::vector<uint8_t> encoded;
  auto sink = [](void *ctx, void *data, int size) {
    auto *out = static_cast<std::vector<uint8_t> *>(ctx);
    const auto *bytes = static_cast<const uint8_t *>(data);
    out->insert(out->end(), bytes, bytes + size);
  };
  if (!stbi_write_png_to_func(sink, &encoded, width, height, channels, pixels, width * channels) || encoded.empty())
    return false;
  return writeBytesAtomic(diskPath, encoded.data(), encoded.size());
}

// Unique file stem inside a set of already-claimed names (D1: " 2", " 3"...)
std::string claimUniqueStem(std::unordered_set<std::string> &claimed, const std::string &raw) {
  const std::string base = MaterialFile::safeName(raw);
  std::string candidate = base;
  int n = 2;
  while (claimed.count(lowerStr(candidate)) > 0)
    candidate = base + " " + std::to_string(n++);
  claimed.insert(lowerStr(candidate));
  return candidate;
}

bool parseGltfFile(const std::string &diskPath, tinygltf3::Model &outModel) {
  std::ifstream file(diskPath, std::ios::binary);
  if (!file)
    return false;
  file.seekg(0, std::ios::end);
  const std::streamsize fileSize = file.tellg();
  if (fileSize <= 0)
    return false;
  file.seekg(0, std::ios::beg);
  std::vector<uint8_t> fileData(static_cast<size_t>(fileSize));
  if (!file.read(reinterpret_cast<char *>(fileData.data()), fileSize))
    return false;

  const fs::path basePath = fs::path(diskPath).parent_path();
  const std::string baseDir =
      basePath.empty() ? std::string("./") : PathUtils::normalizeSeparators(basePath.string()) + "/";
  tinygltf3::ErrorStack errors;
  tg3_parse_options options;
  tg3_parse_options_init(&options);
  return tg3_parse_auto(outModel.get(), errors.get(), fileData.data(), static_cast<uint64_t>(fileData.size()),
                        baseDir.c_str(), static_cast<uint32_t>(baseDir.size()), &options) == TG3_OK;
}
} // namespace

namespace {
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
} // namespace

namespace {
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
  return MaterialFile::writeJsonFile(modelDiskPath + ".import.json", data);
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

ExtractResult extractModel(ResourceSystem &resources, const std::string &modelPath) {
  ExtractResult result;
  const std::string modelDiskPath = PathUtils::normalizeSeparators(EngineConfig::resolveAsset(modelPath));
  std::error_code ec;
  if (!fs::exists(modelDiskPath, ec)) {
    const std::string msg = "Model file not found: " + modelDiskPath;
    LOG_W("[Extract] %s", msg.c_str());
    result.warnings.push_back(msg);
    return result;
  }

  const uint32_t defaultShader = resources.getMaterial(0).getShaderHandle();
  // The resolved path is the key scenes load models by, so an instance already in the scene shares this mesh
  const ModelLoadResult loaded = resources.loadModel(EngineConfig::resolveAsset(modelPath), defaultShader);
  const Mesh &mesh = resources.getMesh(loaded.meshHandle);
  const auto &mtlMats = mesh.getMtlMaterials();
  const std::string baseDir(mesh.getBaseDir());

  if (mtlMats.empty())
    return result;

  const fs::path modelFs(modelDiskPath);
  const fs::path parentDir = modelFs.parent_path();
  const std::string stem = modelFs.stem().string();
  const fs::path texturesDir = parentDir / (stem + "_textures");
  const fs::path materialsDir = parentDir / (stem + "_materials");
  const std::string ext = lowerStr(modelFs.extension().string());
  const bool isGltf = (ext == ".glb" || ext == ".gltf");

  tinygltf3::Model gltfModel;
  bool hasGltf = false;
  if (isGltf) {
    hasGltf = parseGltfFile(modelDiskPath, gltfModel);
    if (!hasGltf) {
      const std::string msg = "Could not re-read glTF file for embedded images: " + modelDiskPath;
      LOG_W("[Extract] %s", msg.c_str());
      result.warnings.push_back(msg);
    }
  }

  // Extract each embedded image once (D5)
  std::unordered_map<int, std::string> imageToDiskPath;
  std::unordered_set<std::string> claimedTexFiles;
  std::unordered_set<std::string> claimedMatNames;

  auto extractEmbedded = [&](int imageIndex, const std::string &matSafeName, const char *slotName) -> std::string {
    if (imageIndex < 0 || !hasGltf)
      return {};
    if (auto it = imageToDiskPath.find(imageIndex); it != imageToDiskPath.end())
      return it->second;
    const tg3_model *gltf = gltfModel.get();
    if (imageIndex >= static_cast<int>(gltf->images_count))
      return {};
    const tg3_image &img = gltf->images[imageIndex];
    const std::string imgName = gltfImages::toStdString(img.name);
    const std::string rawStem = !imgName.empty() ? imgName : (matSafeName + "_" + slotName);
    const std::string mime = lowerStr(gltfImages::toStdString(img.mime_type));
    const bool isPng = (mime == "image/png");
    const bool isJpg = (mime == "image/jpeg" || mime == "image/jpg");
    const std::string fileExt = isJpg ? ".jpg" : ".png";

    const std::string fileStem = claimUniqueStem(claimedTexFiles, rawStem);
    const std::string targetDisk = PathUtils::normalizeSeparators((texturesDir / (fileStem + fileExt)).string());

    if (fs::exists(targetDisk, ec)) {
      ++result.texturesKept;
      imageToDiskPath[imageIndex] = targetDisk;
      return targetDisk;
    }

    const std::vector<uint8_t> bytes = gltfImages::extractImageBytes(*gltf, img);
    if (bytes.empty()) {
      const std::string msg = "Embedded image " + std::to_string(imageIndex) + " (" + slotName + ") has no bytes";
      LOG_W("[Extract] %s: %s", modelDiskPath.c_str(), msg.c_str());
      result.warnings.push_back(msg);
      imageToDiskPath[imageIndex] = {};
      return {};
    }

    bool ok = false;
    if (isPng || isJpg) {
      ok = writeBytesAtomic(targetDisk, bytes.data(), bytes.size());
    } else {
      stbi_set_flip_vertically_on_load_thread(0);
      int w = 0, h = 0, comp = 0;
      unsigned char *pixels =
          stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 0);
      if (pixels && w > 0 && h > 0 && comp > 0) {
        ok = writePngAtomic(targetDisk, w, h, comp, pixels);
        stbi_image_free(pixels);
      }
    }
    if (!ok) {
      const std::string msg = "Could not write embedded image " + std::to_string(imageIndex) + " to " + targetDisk;
      LOG_W("[Extract] %s: %s", modelDiskPath.c_str(), msg.c_str());
      result.warnings.push_back(msg);
      imageToDiskPath[imageIndex] = {};
      return {};
    }
    ++result.texturesWritten;
    imageToDiskPath[imageIndex] = targetDisk;
    return targetDisk;
  };

  // Existing link file entries (D9: keep existing entries as they are)
  std::vector<ModelImportEntry> importEntries = readModelImport(modelDiskPath);

  for (size_t mi = 0; mi < mtlMats.size(); ++mi) {
    const MtlMaterialData &mtl = mtlMats[mi];
    const std::string rawMatName = !mtl.name.empty() ? mtl.name : ("Material " + std::to_string(mi));
    const std::string matSafeName = claimUniqueStem(claimedMatNames, rawMatName);
    const std::string matDiskPath =
        PathUtils::normalizeSeparators((materialsDir / (matSafeName + ".mat.json")).string());
    const std::string matRelPath = MaterialFile::assetRelativePath(matDiskPath, modelDiskPath);

    // Resolve or extract textures for each slot
    struct SlotSpec {
      const char *name;
      int image;
      const std::string *texPath;
    };
    const SlotSpec slots[5] = {{"diffuse", mtl.diffuseImage, &mtl.diffuseTexPath},
                               {"normal", mtl.normalImage, &mtl.normalTexPath},
                               {"emission", mtl.emissionImage, &mtl.emissionTexPath},
                               {"metallicRoughness", mtl.metallicRoughnessImage, &mtl.metallicRoughnessTexPath},
                               {"occlusion", mtl.occlusionImage, &mtl.occlusionTexPath}};

    json textures = json::object();
    for (const SlotSpec &s : slots) {
      if (s.image >= 0) {
        const std::string written = extractEmbedded(s.image, matSafeName, s.name);
        if (!written.empty())
          textures[s.name] = MaterialFile::assetRelativePath(written, matDiskPath);
      } else if (!s.texPath->empty()) {
        const std::string resolved = PathUtils::normalizeSeparators(baseDir + *s.texPath);
        textures[s.name] = MaterialFile::assetRelativePath(resolved, matDiskPath);
      }
    }

    if (fs::exists(matDiskPath, ec)) {
      ++result.materialsKept;
    } else {
      // Build material JSON from the source material values via MaterialFile::toJson, then attach extracted/external
      // texture paths
      Material scratch;
      scratch.setDiffuseColor(mtl.diffuseColor);
      scratch.setHasDiffuseTexture(textures.contains("diffuse"));
      scratch.setBaseColorFactor(mtl.baseColorFactor);
      scratch.setMetallic(mtl.metallic);
      scratch.setRoughness(mtl.roughness);
      scratch.setOcclusionStrength(mtl.occlusionStrength);
      scratch.setEmissionColor(mtl.emissionColor);
      if (glm::length(mtl.emissionColor) > 0.0f)
        scratch.setEmissionStrength(mtl.emissionStrength);
      scratch.setAlphaMode(mtl.alphaMode);
      scratch.setAlphaCutoff(mtl.alphaCutoff);
      scratch.setDoubleSided(mtl.doubleSided);
      scratch.setUnlit(mtl.unlit);

      json matJson = MaterialFile::toJson(resources, scratch, matDiskPath);
      if (!textures.empty())
        matJson["textures"] = std::move(textures);
      else
        matJson.erase("textures");

      if (MaterialFile::writeJsonFile(matDiskPath, matJson)) {
        ++result.materialsWritten;
      } else {
        const std::string msg = "Could not write material file " + matDiskPath;
        LOG_W("[Extract] %s", msg.c_str());
        result.warnings.push_back(msg);
      }
    }

    // Add missing entry to the link file (keep existing entries intact)
    const int idx = static_cast<int>(mi);
    const bool alreadyLinked = std::any_of(importEntries.begin(), importEntries.end(), [&](const ModelImportEntry &e) {
      // A material already linked by name (the model re-exported with its materials reordered) is not linked twice
      if (e.index == idx && e.name == mtl.name)
        return true;
      if (mtl.name.empty() || e.name != mtl.name)
        return false;
      return std::count_if(mtlMats.begin(), mtlMats.end(), [&](const auto &m) { return m.name == mtl.name; }) == 1;
    });
    if (!alreadyLinked)
      importEntries.push_back({idx, mtl.name, matRelPath});
  }

  // Write the link file `<model>.import.json`
  json importJson = readImportFile(modelDiskPath); // what else it holds stays
  if (!importJson.is_object())
    importJson = json::object();
  importJson["format"] = kImportFormat;
  importJson["version"] = kImportVersion;
  json matArray = json::array();
  for (const ModelImportEntry &e : importEntries)
    matArray.push_back({{"index", e.index}, {"name", e.name}, {"file", e.file}});
  importJson["materials"] = std::move(matArray);
  if (!MaterialFile::writeJsonFile(modelDiskPath + ".import.json", importJson)) {
    const std::string msg = "Could not write model import file " + modelDiskPath + ".import.json";
    LOG_W("[Extract] %s", msg.c_str());
    result.warnings.push_back(msg);
  }

  return result;
}
