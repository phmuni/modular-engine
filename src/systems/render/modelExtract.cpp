// Extracting a model's materials and embedded textures into files.

#include "systems/render/modelExtract.h"

#include "foundation/config.h"
#include "foundation/jsonFile.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/meshGlbImages.h"
#include "rendering/resources/modelImport.h"
#include "systems/render/materialFile.h"
#include "systems/render/resourceSystem.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <stb_image/stb_image.h>
#include <stb_image/stb_image_write.h>
#include <tiny_gltf_loader/tiny_gltf_v3.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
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

std::string sourceMaterialName(const MtlMaterialData &material, int index) {
  return !material.name.empty() ? material.name : "Material " + std::to_string(index);
}

// The resolved path is the key scenes load models by, so an instance already in the scene shares the mesh
const Mesh &meshOf(ResourceSystem &resources, const std::string &modelPath) {
  return resources.getMesh(resources.loadMesh(EngineConfig::resolveAsset(modelPath)));
}

// A slot of a source material: its image inside the model, or -1 with the path of an external file ("" for none)
struct SourceTexture {
  const char *slot;
  TextureKind kind;
  int image;
  const std::string *path;
  gpu::Texture texture; // the embedded image's
};

std::array<SourceTexture, 5> texturesOf(const MtlMaterialData &m) {
  return {{{"diffuse", TextureKind::Color, m.diffuseImage, &m.diffuseTexPath, m.diffuseTextureId},
           {"normal", TextureKind::Normal, m.normalImage, &m.normalTexPath, m.normalTextureId},
           {"emission", TextureKind::Color, m.emissionImage, &m.emissionTexPath, m.emissionTextureId},
           {"metallicRoughness", TextureKind::Data, m.metallicRoughnessImage, &m.metallicRoughnessTexPath,
            m.metallicRoughnessTextureId},
           {"occlusion", TextureKind::Data, m.occlusionImage, &m.occlusionTexPath, m.occlusionTextureId}}};
}

// One model being extracted. The file of every material and image is decided up front, over the whole model, so taking
// one material out names its files as taking them all does.
class Extraction {
public:
  Extraction(ResourceSystem &resources, const std::string &modelPath)
      : m_resources(resources), m_modelDisk(PathUtils::normalizeSeparators(EngineConfig::resolveAsset(modelPath))) {
    std::error_code ec;
    if (!fs::exists(m_modelDisk, ec)) {
      warn("Model file not found: " + m_modelDisk);
      return;
    }
    const Mesh &mesh = meshOf(resources, modelPath);
    m_materials = &mesh.getMtlMaterials();
    m_baseDir = std::string(mesh.getBaseDir());
    const std::string extension = lowerStr(fs::path(m_modelDisk).extension().string());
    if (!m_materials->empty() && (extension == ".glb" || extension == ".gltf")) {
      m_hasGltf = parseGltfFile(m_modelDisk, m_gltf);
      if (!m_hasGltf)
        warn("Could not re-read glTF file for embedded images: " + m_modelDisk);
    }
    nameFiles();
    m_links = readModelImport(m_modelDisk);
  }

  int materialCount() const { return m_materials ? static_cast<int>(m_materials->size()) : 0; }
  const std::vector<MtlMaterialData> &materials() const { return *m_materials; }
  const std::string &modelDisk() const { return m_modelDisk; }

  // The file of an embedded image, written when it is not there yet; "" when the model has nothing to write for it, and
  // no value when it could not be written
  std::optional<std::string> writeImage(int index) {
    if (!m_hasGltf)
      return std::nullopt;
    const auto file = m_imageFiles.find(index);
    if (file == m_imageFiles.end())
      return std::string();
    if (const auto done = m_imagesDone.find(index); done != m_imagesDone.end())
      return done->second;
    const std::optional<std::string> written = writeNewImage(index, file->second);
    m_imagesDone[index] = written;
    return written;
  }

  // The file of a source material, relative to assets/, written with its textures when it is not there yet; "" when it
  // could not be
  std::string writeMaterial(int index) {
    const MtlMaterialData &source = (*m_materials)[static_cast<size_t>(index)];
    const std::string &disk = m_materialFiles[static_cast<size_t>(index)];
    json textures = json::object();
    bool allWritten = true;
    for (const SourceTexture &texture : texturesOf(source)) {
      if (texture.image >= 0) {
        const std::optional<std::string> written = writeImage(texture.image);
        allWritten = allWritten && written.has_value();
        if (written && !written->empty())
          textures[texture.slot] = MaterialFile::assetRelativePath(*written, disk);
      } else if (!texture.path->empty()) {
        const std::string resolved = PathUtils::normalizeSeparators(m_baseDir + *texture.path);
        textures[texture.slot] = MaterialFile::assetRelativePath(resolved, disk);
      }
    }

    const std::string relative = MaterialFile::assetRelativePath(disk, m_modelDisk);
    std::error_code ec;
    if (fs::exists(disk, ec)) {
      ++result.materialsKept;
      return relative;
    }
    if (!allWritten) {
      // A file without them would stay that way: it is not written over later
      warn("Material file " + disk + " not written: its textures could not be");
      return {};
    }
    json data = MaterialFile::toJson(m_resources, factorsOf(source, textures.contains("diffuse")), disk);
    if (!textures.empty())
      data["textures"] = std::move(textures);
    else
      data.erase("textures");
    if (!JsonFile::write(disk, data)) {
      warn("Could not write material file " + disk);
      return {};
    }
    ++result.materialsWritten;
    if (m_resources.loadedMaterialFile(relative))
      m_resources.reloadMaterialFile(relative); // from a file that was there before
    return relative;
  }

  // Binds a source material to its file. One bound already keeps the file it has, unless `replace`.
  void link(int index, const std::string &file, bool replace) {
    const std::string &name = (*m_materials)[static_cast<size_t>(index)].name;
    const auto linked = std::find_if(m_links.begin(), m_links.end(), [&](const ModelImportEntry &entry) {
      // A material already linked by name (the model re-exported with its materials reordered) is not linked twice
      if (entry.index == index && entry.name == name)
        return true;
      if (name.empty() || entry.name != name)
        return false;
      return std::count_if(m_materials->begin(), m_materials->end(), [&](const auto &m) { return m.name == name; }) ==
             1;
    });
    if (linked == m_links.end())
      m_links.push_back({index, name, file});
    else if (replace)
      linked->file = file;
  }

  bool writeLinks() {
    if (writeModelImport(m_modelDisk, m_links))
      return true;
    warn("Could not write model import file " + m_modelDisk + ".import.json");
    return false;
  }

  ExtractResult result;

private:
  std::optional<std::string> writeNewImage(int index, const std::string &disk) {
    std::error_code ec;
    if (fs::exists(disk, ec)) {
      ++result.texturesKept;
      return disk;
    }
    const tg3_image &image = m_gltf.get()->images[index];
    const std::vector<uint8_t> bytes = gltfImages::extractImageBytes(*m_gltf.get(), image);
    if (bytes.empty()) {
      warn(m_modelDisk + ": embedded image " + std::to_string(index) + " has no bytes");
      return std::string();
    }
    if (!writeImageBytes(disk, imageType(image), bytes)) {
      warn("Could not write embedded image " + std::to_string(index) + " to " + disk);
      return std::nullopt;
    }
    ++result.texturesWritten;
    return disk;
  }

  void warn(const std::string &message) {
    LOG_W("[Extract] %s", message.c_str());
    result.warnings.push_back(message);
  }

  static std::string imageType(const tg3_image &image) { return lowerStr(gltfImages::toStdString(image.mime_type)); }
  static bool isJpeg(const std::string &type) { return type == "image/jpeg" || type == "image/jpg"; }

  // A PNG or JPEG goes out as it is in the model; anything else as a PNG
  static bool writeImageBytes(const std::string &disk, const std::string &type, const std::vector<uint8_t> &bytes) {
    if (type == "image/png" || isJpeg(type))
      return writeBytesAtomic(disk, bytes.data(), bytes.size());
    stbi_set_flip_vertically_on_load_thread(0);
    int width = 0, height = 0, channels = 0;
    unsigned char *pixels =
        stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 0);
    if (!pixels)
      return false;
    const bool written = writePngAtomic(disk, width, height, channels, pixels);
    stbi_image_free(pixels);
    return written;
  }

  // Materials by their names; an image by its own, else by the first material and slot that use it
  void nameFiles() {
    const fs::path model(m_modelDisk);
    const std::string stem = model.stem().string();
    std::unordered_set<std::string> materialNames, imageNames;
    for (int i = 0; i < materialCount(); ++i) {
      const MtlMaterialData &source = (*m_materials)[static_cast<size_t>(i)];
      const std::string name = claimUniqueStem(materialNames, sourceMaterialName(source, i));
      m_materialFiles.push_back(PathUtils::normalizeSeparators(
          (model.parent_path() / (stem + "_materials") / (name + ".mat.json")).string()));
      if (!m_hasGltf)
        continue;
      for (const SourceTexture &texture : texturesOf(source)) {
        if (texture.image < 0 || texture.image >= static_cast<int>(m_gltf.get()->images_count) ||
            m_imageFiles.count(texture.image) > 0)
          continue;
        const tg3_image &image = m_gltf.get()->images[texture.image];
        const std::string own = gltfImages::toStdString(image.name);
        const std::string file = claimUniqueStem(imageNames, !own.empty() ? own : name + "_" + texture.slot) +
                                 (isJpeg(imageType(image)) ? ".jpg" : ".png");
        m_imageFiles[texture.image] =
            PathUtils::normalizeSeparators((model.parent_path() / (stem + "_textures") / file).string());
      }
    }
  }

  // Everything of a source material but its textures
  static Material factorsOf(const MtlMaterialData &source, bool hasDiffuseTexture) {
    Material material;
    material.setDiffuseColor(source.diffuseColor);
    material.setHasDiffuseTexture(hasDiffuseTexture);
    material.setBaseColorFactor(source.baseColorFactor);
    material.setMetallic(source.metallic);
    material.setRoughness(source.roughness);
    material.setOcclusionStrength(source.occlusionStrength);
    material.setEmissionColor(source.emissionColor);
    if (glm::length(source.emissionColor) > 0.0f)
      material.setEmissionStrength(source.emissionStrength);
    material.setAlphaMode(source.alphaMode);
    material.setAlphaCutoff(source.alphaCutoff);
    material.setDoubleSided(source.doubleSided);
    material.setUnlit(source.unlit);
    return material;
  }

  ResourceSystem &m_resources;
  std::string m_modelDisk;
  std::string m_baseDir;
  const std::vector<MtlMaterialData> *m_materials = nullptr; // the mesh's; null when the model could not be found
  tinygltf3::Model m_gltf;
  bool m_hasGltf = false;
  std::vector<std::string> m_materialFiles;                         // by source material, on disk
  std::unordered_map<int, std::string> m_imageFiles;                // by image, on disk
  std::unordered_map<int, std::optional<std::string>> m_imagesDone; // by image, what writeImage gave
  std::vector<ModelImportEntry> m_links;
};
} // namespace

ExtractResult extractModel(ResourceSystem &resources, const std::string &modelPath) {
  Extraction extraction(resources, modelPath);
  for (int i = 0; i < extraction.materialCount(); ++i)
    if (const std::string file = extraction.writeMaterial(i); !file.empty())
      extraction.link(i, file, false);
  if (extraction.materialCount() > 0)
    extraction.writeLinks();
  return std::move(extraction.result);
}

std::string extractMaterial(ResourceSystem &resources, const std::string &modelPath, int index) {
  Extraction extraction(resources, modelPath);
  if (index < 0 || index >= extraction.materialCount())
    return {};
  const auto linked = resolveModelImport(extraction.modelDisk(), extraction.materials());
  // (one loaded before stays loaded after its file is deleted)
  std::error_code ec;
  if (const auto file = linked.find(index); file != linked.end() &&
                                            fs::exists(EngineConfig::resolveAsset(file->second), ec) &&
                                            resources.loadMaterialFile(file->second))
    return file->second;
  const std::string file = extraction.writeMaterial(index);
  if (file.empty())
    return {};
  extraction.link(index, file, true);
  if (!extraction.writeLinks())
    return {};
  resources.applyModelImport(modelPath);
  return file;
}

std::unordered_map<gpu::Texture, ExtractedTexture> extractTextures(ResourceSystem &resources, uint32_t mesh,
                                                                   const std::vector<gpu::Texture> &textures) {
  std::unordered_map<gpu::Texture, ExtractedTexture> files;
  std::vector<std::pair<gpu::Texture, SourceTexture>> inside;
  for (const MtlMaterialData &material : resources.getMesh(mesh).getMtlMaterials())
    for (const SourceTexture &source : texturesOf(material))
      if (source.image >= 0 && source.texture &&
          std::find(textures.begin(), textures.end(), source.texture) != textures.end())
        inside.emplace_back(source.texture, source);
  if (inside.empty())
    return files; // the model file is not read again for nothing
  Extraction extraction(resources, resources.getMeshPath(mesh));
  for (const auto &[texture, source] : inside)
    if (files.count(texture) == 0)
      files[texture] = {extraction.writeImage(source.image).value_or(""), source.kind};
  return files;
}

std::vector<SourceMaterial> sourceMaterials(ResourceSystem &resources, const std::string &modelPath) {
  std::vector<SourceMaterial> materials;
  const std::string path = EngineConfig::resolveAsset(modelPath);
  const uint32_t meshHandle = resources.loadMesh(path);
  if (!resources.getModelMaterials(meshHandle))
    resources.loadModel(path);
  const Mesh &mesh = resources.getMesh(meshHandle);
  const std::vector<uint32_t> *handles = resources.getModelMaterials(meshHandle);
  const auto &sources = mesh.getMtlMaterials();
  const auto &parts = mesh.getSubmeshes();
  std::vector<bool> seen(sources.size(), false);
  for (size_t part = 0; handles && part < parts.size() && part < handles->size(); ++part) {
    const int index = parts[part].materialIndex;
    if (index < 0 || static_cast<size_t>(index) >= sources.size() || seen[static_cast<size_t>(index)])
      continue;
    seen[static_cast<size_t>(index)] = true;
    materials.push_back({index, sourceMaterialName(sources[static_cast<size_t>(index)], index), (*handles)[part]});
  }
  std::sort(materials.begin(), materials.end(), [](const auto &a, const auto &b) { return a.index < b.index; });
  return materials;
}
