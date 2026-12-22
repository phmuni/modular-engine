
// Resource system implementation for managing meshes, materials, shaders, and textures with caching and reference
// counting.

#include "systems/resourceSystem.h"
#include "components/decal.h"
#include "components/model.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/shaderGraph.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/modelExtract.h"
#include "rendering/resources/shader.h"
#include "rendering/resources/textureUploader.h"
#include "systems/materialFile.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>

ResourceSystem::ResourceSystem(ComponentManager &cm) : m_componentManager(cm) {
  Shader::resetCompileStats();
  m_materials[m_nextMaterial++] = std::make_unique<Material>();
}

ResourceSystem::~ResourceSystem() { dropPreloadedTextures(); }

void ResourceSystem::preloadTextures(const std::vector<TextureRequest> &textures) {
  struct Job {
    TextureRequest request;
    std::promise<DecodedImage> image;
  };
  auto jobs = std::make_shared<std::vector<Job>>();
  for (const TextureRequest &texture : textures) {
    std::string normalized = PathUtils::normalizeSeparators(texture.path);
    if (m_textures.count(normalized) || m_pendingTextures.count(normalized))
      continue;
    Job &job = jobs->emplace_back();
    job.request = {normalized, texture.kind};
    m_pendingTextures.emplace(std::move(normalized), PendingTexture{texture.kind, job.image.get_future()});
  }
  if (jobs->empty())
    return;
  // A few threads take them one by one, in order: a thread each would have every file of an area in memory, and
  // compressing (a texture's first time), all at once
  constexpr size_t kReaders = 4;
  auto next = std::make_shared<std::atomic<size_t>>(0);
  auto cancelled = std::make_shared<std::atomic<bool>>(false);
  for (size_t i = 0; i < std::min(kReaders, jobs->size()); ++i)
    m_textureReaders.push_back({cancelled, std::async(std::launch::async, [jobs, next, cancelled] {
                                  for (size_t each = (*next)++; each < jobs->size(); each = (*next)++) {
                                    Job &job = (*jobs)[each];
                                    if (*cancelled) // nobody waits for it any more
                                      return;
                                    try {
                                      job.image.set_value(Material::decodeTexture(job.request.path, job.request.kind));
                                    } catch (...) {
                                      job.image.set_exception(std::current_exception());
                                    }
                                  }
                                })});
}

bool ResourceSystem::isTexturePending(std::string_view path) const {
  const auto pending = m_pendingTextures.find(PathUtils::normalizeSeparators(std::string(path)));
  return pending != m_pendingTextures.end() &&
         pending->second.image.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void ResourceSystem::dropPreloadedTextures() {
  if (m_pendingTextures.empty())
    return;
  m_pendingTextures.clear(); // (a promise's future does not wait when it goes)
  for (TextureReader &reader : m_textureReaders)
    *reader.cancelled = true;
}

void ResourceSystem::preloadModel(std::string_view path) {
  std::string normalized = PathUtils::normalizeSeparators(std::string(path));
  if (m_meshCache.count(normalized) || m_pendingMeshes.count(normalized))
    return;
  m_pendingMeshes.emplace(normalized, std::async(std::launch::async, [normalized] { return Mesh::parse(normalized); }));
}

bool ResourceSystem::isModelPending(std::string_view path) const {
  return m_pendingMeshes.count(PathUtils::normalizeSeparators(std::string(path))) > 0;
}

void ResourceSystem::update() {
  TextureUploader::pump(m_textureUploadBudget);
  m_textureReaders.erase(std::remove_if(m_textureReaders.begin(), m_textureReaders.end(),
                                        [](const TextureReader &reader) {
                                          return reader.done.wait_for(std::chrono::seconds(0)) ==
                                                 std::future_status::ready;
                                        }),
                         m_textureReaders.end());
  for (auto it = m_pendingMeshes.begin(); it != m_pendingMeshes.end();) {
    if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      ++it;
      continue;
    }
    MeshData data = it->second.get();
    std::string path = it->first;
    it = m_pendingMeshes.erase(it);
    storeMesh(path, data, SDL_GetTicksNS(), true);
  }
}

uint32_t ResourceSystem::loadMesh(std::string_view path) {
  std::string normalized = PathUtils::normalizeSeparators(std::string(path));
  auto it = m_meshCache.find(normalized);
  if (it != m_meshCache.end())
    return it->second;

  const uint64_t start = SDL_GetTicksNS();
  if (auto pending = m_pendingMeshes.find(normalized); pending != m_pendingMeshes.end()) {
    MeshData data = pending->second.get(); // waits only if the read has not finished yet
    m_pendingMeshes.erase(pending);
    return storeMesh(normalized, data, start, true);
  }

  MeshData data = Mesh::parse(normalized);
  return storeMesh(normalized, data, start, false);
}

uint32_t ResourceSystem::storeMesh(const std::string &path, MeshData &data, uint64_t startNs, bool readInBackground) {
  uint32_t handle = m_nextMesh++;
  auto mesh = std::make_unique<Mesh>();
  mesh->upload(data);

  for (auto &[texturePath, image] : data.externalImages)
    if (m_textures.find(texturePath) == m_textures.end())
      m_textures.emplace(texturePath, Material::uploadTexture(std::move(image)));

  if (mesh->isLoaded())
    LOG_I("[Resources] Loaded %s in %.1f ms%s%s", path.c_str(), static_cast<double>(SDL_GetTicksNS() - startNs) / 1e6,
          data.fromCache ? " from the mesh cache" : "",
          readInBackground ? " on the main thread (read in the background)" : "");

  m_meshes[handle] = std::move(mesh);
  m_meshCache[path] = handle;
  return handle;
}

Mesh &ResourceSystem::getMesh(uint32_t handle) {
  auto it = m_meshes.find(handle);
  assert(it != m_meshes.end() && "Invalid mesh handle");
  return *it->second;
}

ModelLoadResult ResourceSystem::loadModel(std::string_view path, uint32_t shaderHandle) {
  ModelLoadResult result;
  result.meshHandle = loadMesh(path);

  const uint64_t cacheKey = (static_cast<uint64_t>(result.meshHandle) << 32) | shaderHandle;
  if (auto cached = m_modelMaterials.find(cacheKey); cached != m_modelMaterials.end()) {
    result.materialHandles = cached->second;
    for (uint32_t handle : result.materialHandles)
      ++m_materialUses[handle];
    return result;
  }

  Mesh &mesh = getMesh(result.meshHandle);
  const auto &mtlMats = mesh.getMtlMaterials();
  const auto &submeshes = mesh.getSubmeshes();
  std::string_view baseDir = mesh.getBaseDir();

  auto resolve = [&](const std::string &rel) -> std::string {
    std::string result;
    result.reserve(baseDir.size() + rel.size());
    result.append(baseDir);
    result.append(rel);
    return result;
  };
  // Parts with the same source material share one handle, so they can be drawn together
  const std::string resolvedModelPath =
      PathUtils::normalizeSeparators(EngineConfig::resolveAsset(getMeshPath(result.meshHandle)));
  const std::unordered_map<int, std::string> linkedMaterials = resolveModelImport(resolvedModelPath, mtlMats);
  std::unordered_map<int, uint32_t> handleForSourceMaterial;
  for (const auto &sub : submeshes) {
    if (sub.materialIndex < 0 || sub.materialIndex >= static_cast<int>(mtlMats.size())) {
      result.materialHandles.push_back(0);
      continue;
    }
    if (auto existing = handleForSourceMaterial.find(sub.materialIndex); existing != handleForSourceMaterial.end()) {
      result.materialHandles.push_back(existing->second);
      continue;
    }
    if (auto linked = linkedMaterials.find(sub.materialIndex); linked != linkedMaterials.end()) {
      if (const std::optional<uint32_t> fileHandle = loadMaterialFile(linked->second)) {
        handleForSourceMaterial[sub.materialIndex] = *fileHandle;
        result.materialHandles.push_back(*fileHandle);
        continue;
      }
      LOG_W("[Material] %s: could not load linked material %s; using the model's own material",
            resolvedModelPath.c_str(), linked->second.c_str());
    }
    const auto &mtl = mtlMats[sub.materialIndex];
    uint32_t matHandle = createMaterial(shaderHandle);
    handleForSourceMaterial[sub.materialIndex] = matHandle;
    Material &mat = getMaterial(matHandle);

    if (mtl.diffuseTextureId != 0) {
      mat.setDiffuseTexture(mtl.diffuseTextureId);
      mat.setHasDiffuseTexture(true);
      mat.setDiffuseColor(mtl.diffuseColor);
    } else if (!mtl.diffuseTexPath.empty()) {
      mat.setDiffuseTexture(loadTexture(resolve(mtl.diffuseTexPath)));
      mat.setHasDiffuseTexture(true);
      mat.setDiffuseColor(mtl.diffuseColor);
    } else {
      mat.setDiffuseColor(mtl.diffuseColor);
      mat.setHasDiffuseTexture(false);
    }

    if (mtl.normalTextureId != 0)
      mat.setNormalTexture(mtl.normalTextureId);
    else if (!mtl.normalTexPath.empty())
      mat.setNormalTexture(loadTexture(resolve(mtl.normalTexPath), TextureKind::Normal));

    if (mtl.emissionTextureId != 0)
      mat.setEmissionTexture(mtl.emissionTextureId);
    else if (!mtl.emissionTexPath.empty())
      mat.setEmissionTexture(loadTexture(resolve(mtl.emissionTexPath)));

    if (mtl.metallicRoughnessTextureId != 0)
      mat.setMetallicRoughnessTexture(mtl.metallicRoughnessTextureId);
    else if (!mtl.metallicRoughnessTexPath.empty())
      mat.setMetallicRoughnessTexture(loadTexture(resolve(mtl.metallicRoughnessTexPath), TextureKind::Data));

    if (mtl.occlusionTextureId != 0)
      mat.setOcclusionTexture(mtl.occlusionTextureId);
    else if (!mtl.occlusionTexPath.empty())
      mat.setOcclusionTexture(loadTexture(resolve(mtl.occlusionTexPath), TextureKind::Data));

    mat.setMetallic(mtl.metallic);
    mat.setRoughness(mtl.roughness);
    mat.setOcclusionStrength(mtl.occlusionStrength);
    mat.setEmissionColor(mtl.emissionColor);
    mat.setBaseColorFactor(mtl.baseColorFactor);
    mat.setAlphaMode(mtl.alphaMode);
    if (mtl.alphaMode == AlphaMode::Mask)
      if (auto variant = m_maskVariants.find(shaderHandle); variant != m_maskVariants.end())
        mat.setShaderHandle(variant->second);
    mat.setAlphaCutoff(mtl.alphaCutoff);
    mat.setDoubleSided(mtl.doubleSided);
    mat.setUnlit(mtl.unlit);
    m_hasBlendMaterials = m_hasBlendMaterials || mtl.alphaMode == AlphaMode::Blend;

    if (glm::length(mtl.emissionColor) > 0.0f)
      mat.setEmissionStrength(mtl.emissionStrength);

    result.materialHandles.push_back(matHandle);
  }

  // One use for the cache and one for the caller
  m_modelMaterials[cacheKey] = result.materialHandles;
  for (uint32_t handle : result.materialHandles)
    m_materialUses[handle] += 2;
  return result;
}

std::string ResourceSystem::getMeshPath(uint32_t handle) const {
  for (const auto &[path, cached] : m_meshCache)
    if (cached == handle)
      return path;
  return {};
}

const std::vector<uint32_t> *ResourceSystem::getModelMaterials(uint32_t meshHandle, uint32_t shaderHandle) const {
  auto it = m_modelMaterials.find((static_cast<uint64_t>(meshHandle) << 32) | shaderHandle);
  return it == m_modelMaterials.end() ? nullptr : &it->second;
}

std::string ResourceSystem::getTexturePath(GLuint texture) const {
  for (const auto &[path, cached] : m_textures)
    if (cached == texture)
      return path;
  return {};
}

// Cached by the full path: "rock.png" and "rock.jpg" are different textures
GLuint ResourceSystem::loadTexture(std::string_view path, TextureKind kind) {
  std::string normalized = PathUtils::normalizeSeparators(std::string(path));
  auto it = m_textures.find(normalized);
  if (it != m_textures.end())
    return it->second;
  GLuint tex = 0;
  if (auto pending = m_pendingTextures.find(normalized); pending != m_pendingTextures.end() && pending->second.kind == kind) {
    DecodedImage image = pending->second.image.get(); // waits only if the read has not finished yet
    m_pendingTextures.erase(pending);
    tex = Material::uploadTexture(std::move(image));
  } else {
    if (pending != m_pendingTextures.end())
      m_pendingTextures.erase(pending); // read as another kind (compressed for something else): no use here
    tex = Material::loadTexture(normalized, kind);
  }
  if (tex != 0)
    m_textures[std::move(normalized)] = tex;
  return tex;
}

uint32_t ResourceSystem::createMaterial(uint32_t shaderHandle) {
  uint32_t handle = m_nextMaterial++;
  m_materials[handle] = std::make_unique<Material>();
  m_materials[handle]->setShaderHandle(shaderHandle);
  return handle;
}

Material &ResourceSystem::getMaterial(uint32_t handle) {
  auto it = m_materials.find(handle);
  assert(it != m_materials.end() && "Invalid material handle");
  return *it->second;
}

uint32_t ResourceSystem::loadShader(std::string_view vertexPath, std::string_view fragmentPath,
                                    std::string_view defines) {
  auto shader = std::make_unique<Shader>(vertexPath, fragmentPath, defines);
  if (shader->getShaderID() == 0)
    return 0;

  uint32_t handle = m_nextShader++;
  m_shaders[handle] = std::move(shader);
  return handle;
}

namespace {
std::filesystem::file_time_type modifiedTime(const std::string &path);

std::string formatDefinesForLog(std::string_view defines) {
  std::string out;
  out.reserve(defines.size());
  for (char c : defines) {
    if (c == '\n' || c == '\r') {
      if (!out.empty() && out.back() != ' ')
        out.push_back(' ');
    } else {
      out.push_back(c);
    }
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

constexpr size_t variantIndex(LitVariant v) { return static_cast<size_t>(v); }
} // namespace

void ResourceSystem::initLitVariants(uint32_t baseHandle, uint32_t maskHandle) {
  m_litVariants = {};
  m_litHandleToVariant.clear();
  auto set = [&](LitVariant v, const char *defines, LitVariant fallback = LitVariant::Base, uint32_t handle = 0) {
    auto &entry = m_litVariants[variantIndex(v)];
    entry.defines = defines;
    entry.handle = handle;
    entry.failed = false;
    entry.fallback = fallback;
    if (handle != 0)
      m_litHandleToVariant[handle] = v;
  };
  set(LitVariant::Base, "", LitVariant::Base, baseHandle);
  set(LitVariant::AlphaMask, "#define ALPHA_MASK\n", LitVariant::Base, maskHandle);
  set(LitVariant::Impostor, "#define IMPOSTOR\n#define ALPHA_MASK\n", LitVariant::Count);
  set(LitVariant::ImpostorCapture, "#define IMPOSTOR_CAPTURE\n#define ALPHA_MASK\n", LitVariant::Count);
  set(LitVariant::Terrain, "#define TERRAIN\n", LitVariant::Count);
  set(LitVariant::Decal, "#define DECAL\n", LitVariant::Count);
  set(LitVariant::TransparentSsr, "#define TRANSPARENT_SSR\n", LitVariant::Base);
  set(LitVariant::NoBakedBase, "#define NO_BAKED\n", LitVariant::Base);
  set(LitVariant::NoBakedAlphaMask, "#define NO_BAKED\n#define ALPHA_MASK\n", LitVariant::AlphaMask);
  set(LitVariant::NoBakedImpostor, "#define NO_BAKED\n#define IMPOSTOR\n#define ALPHA_MASK\n", LitVariant::Count);
  set(LitVariant::NoBakedTerrain, "#define NO_BAKED\n#define TERRAIN\n", LitVariant::Count);
  set(LitVariant::NoBakedDecal, "#define NO_BAKED\n#define DECAL\n", LitVariant::Count);
  set(LitVariant::NoBakedTransparentSsr, "#define NO_BAKED\n#define TRANSPARENT_SSR\n", LitVariant::Base);
  m_litVertexModified = modifiedTime(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX));
  m_litFragmentModified = modifiedTime(EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT));
  m_litVariantsReady = true;
}

uint32_t ResourceSystem::litVariant(LitVariant variant, bool logOnDemand) {
  if (!m_litVariantsReady || variant == LitVariant::Count)
    return 0;
  LitVariantEntry &entry = m_litVariants[variantIndex(variant)];
  if (entry.handle != 0)
    return entry.handle;
  if (entry.failed)
    return entry.fallback == LitVariant::Count ? 0 : m_litVariants[variantIndex(entry.fallback)].handle;

  const std::string &extra = m_testLitVariantDefines[variantIndex(variant)];
  const std::string defines = extra.empty() ? entry.defines : (entry.defines + extra);
  auto shader = std::make_unique<Shader>(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX),
                                         EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT), defines);
  if (shader->getShaderID() == 0) {
    entry.failed = true;
    const std::string label = formatDefinesForLog(entry.defines);
    if (entry.fallback == LitVariant::Count) {
      LOG_E("[Shaders] Failed to compile lit variant (%s); skipping affected draws", label.c_str());
      return 0;
    }
    LOG_E("[Shaders] Failed to compile lit variant (%s); falling back to %s", label.c_str(),
          entry.fallback == LitVariant::AlphaMask ? "ALPHA_MASK" : "base");
    return m_litVariants[variantIndex(entry.fallback)].handle;
  }

  const uint32_t handle = m_nextShader++;
  m_shaders[handle] = std::move(shader);
  entry.handle = handle;
  m_litHandleToVariant[handle] = variant;
  if (logOnDemand) {
    const std::string label = formatDefinesForLog(entry.defines);
    LOG_D("[Shaders] compiled on demand: %s", label.c_str());
  }
  return handle;
}

bool ResourceSystem::isLitVariantCompiled(LitVariant variant) const {
  if (!m_litVariantsReady || variant == LitVariant::Count)
    return false;
  return m_litVariants[variantIndex(variant)].handle != 0;
}

bool ResourceSystem::hasLitVariantFailed(LitVariant variant) const {
  if (!m_litVariantsReady || variant == LitVariant::Count)
    return false;
  return m_litVariants[variantIndex(variant)].failed;
}

void ResourceSystem::setLitVariantExtraDefines(LitVariant variant, std::string defines) {
  if (variant == LitVariant::Count)
    return;
  m_testLitVariantDefines[variantIndex(variant)] = std::move(defines);
}

uint32_t ResourceSystem::unbakedVariantOf(uint32_t shaderHandle, bool logOnDemand) {
  if (!m_litVariantsReady)
    return shaderHandle;
  auto it = m_litHandleToVariant.find(shaderHandle);
  if (it == m_litHandleToVariant.end())
    return shaderHandle;
  switch (it->second) {
  case LitVariant::Base: return litVariant(LitVariant::NoBakedBase, logOnDemand);
  case LitVariant::AlphaMask: return litVariant(LitVariant::NoBakedAlphaMask, logOnDemand);
  case LitVariant::Impostor: return litVariant(LitVariant::NoBakedImpostor, logOnDemand);
  case LitVariant::Terrain: return litVariant(LitVariant::NoBakedTerrain, logOnDemand);
  case LitVariant::Decal: return litVariant(LitVariant::NoBakedDecal, logOnDemand);
  case LitVariant::TransparentSsr: return litVariant(LitVariant::NoBakedTransparentSsr, logOnDemand);
  default: return shaderHandle;
  }
}

bool ResourceSystem::reloadLitVariants() {
  if (!m_litVariantsReady)
    return false;
  bool changed = false;
  const std::string vertexPath = EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX);
  const std::string fragmentPath = EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT);
  for (size_t i = 0; i < static_cast<size_t>(LitVariant::Count); ++i) {
    LitVariantEntry &entry = m_litVariants[i];
    entry.failed = false;
    if (entry.handle == 0)
      continue;
    const std::string &extra = m_testLitVariantDefines[i];
    const std::string defines = extra.empty() ? entry.defines : (entry.defines + extra);
    auto rebuilt = std::make_unique<Shader>(vertexPath, fragmentPath, defines);
    if (rebuilt->getShaderID() == 0) {
      LOG_E("[Shaders] Reload failed for lit variant (%s); keeping previous program",
            formatDefinesForLog(entry.defines).c_str());
      continue;
    }
    m_shaders[entry.handle] = std::move(rebuilt);
    changed = true;
  }
  return changed;
}

Shader &ResourceSystem::getShader(uint32_t handle) {
  auto it = m_shaders.find(handle);
  assert(it != m_shaders.end() && "Invalid shader handle");
  return *it->second;
}

void ResourceSystem::syncShaderCompileStats() const {
  const Shader::CompileStats delta = Shader::takeCompileStats();
  m_shaderCompileCount += delta.programs;
  m_shaderCompileMs += delta.compileMs;
  m_shaderFromCache += delta.fromCache;
}

int ResourceSystem::shaderCompileCount() const {
  syncShaderCompileStats();
  return m_shaderCompileCount;
}

double ResourceSystem::shaderCompileMs() const {
  syncShaderCompileStats();
  return m_shaderCompileMs;
}

int ResourceSystem::shaderFromCacheCount() const {
  syncShaderCompileStats();
  return m_shaderFromCache;
}

void ResourceSystem::logShaderCompileStats() const {
  syncShaderCompileStats();
  LOG_I("[Shaders] %d programs, %.1f ms compiling (%d from binary cache)", m_shaderCompileCount, m_shaderCompileMs,
        m_shaderFromCache);
}

void ResourceSystem::ensureOwnMaterial(uint32_t &handle) {
  if (handle == 0) {
    handle = createMaterial(getMaterial(0).getShaderHandle());
    m_materialUses[handle] = 1;
    return;
  }

  auto uses = m_materialUses.find(handle);
  if (uses == m_materialUses.end() || uses->second <= 1)
    return;

  uint32_t newHandle = createMaterial(getMaterial(handle).getShaderHandle());
  getMaterial(newHandle) = getMaterial(handle);
  --uses->second;
  m_materialUses[newHandle] = 1;
  handle = newHandle;
}

std::optional<uint32_t> ResourceSystem::loadedMaterialFile(std::string_view path) const {
  const auto it = m_materialFiles.find(canonicalMaterialPath(path));
  return it != m_materialFiles.end() ? std::optional<uint32_t>(it->second) : std::nullopt;
}

bool ResourceSystem::materialFileFailed(std::string_view path) const {
  return m_failedMaterialFiles.count(canonicalMaterialPath(path)) > 0;
}

std::optional<uint32_t> ResourceSystem::loadMaterialFile(std::string_view path) {
  const std::string canonical = canonicalMaterialPath(path);
  if (canonical.empty())
    return std::nullopt;
  if (auto it = m_materialFiles.find(canonical); it != m_materialFiles.end())
    return it->second;
  // A file that could not be read is tried again once it is there (created or fixed after the first try); one still
  // missing stays quiet
  if (m_failedMaterialFiles.count(canonical)) {
    std::error_code ignored;
    if (!std::filesystem::exists(EngineConfig::resolveAsset(canonical), ignored))
      return std::nullopt;
    m_failedMaterialFiles.erase(canonical);
  }

  std::ifstream in(EngineConfig::resolveAsset(canonical));
  nlohmann::json data = in ? nlohmann::json::parse(in, nullptr, false) : nlohmann::json();
  if (!in || data.is_discarded() || !data.is_object()) {
    LOG_W("[Material] Cannot read the material file %s%s", canonical.c_str(),
          in ? " (not a JSON object)" : "");
    m_failedMaterialFiles.insert(canonical);
    return std::nullopt;
  }
  const uint32_t handle = createMaterial(getMaterial(0).getShaderHandle());
  MaterialFile::apply(*this, handle, data, canonical);
  Material &material = getMaterial(handle);
  material.setSourceFile(canonical);
  m_hasBlendMaterials = m_hasBlendMaterials || material.getAlphaMode() == AlphaMode::Blend;
  m_materialFiles[canonical] = handle;
  ++m_materialUses[handle]; // the file's own use: a part that changes it gets a copy
  return handle;
}

bool ResourceSystem::openMaterialFilesAhead(const std::vector<std::string> &paths, size_t &next, double budgetMs) {
  const uint64_t started = SDL_GetTicksNS();
  bool opened = false;
  while (next < paths.size()) {
    if (opened && static_cast<double>(SDL_GetTicksNS() - started) / 1e6 >= budgetMs)
      break;
    const std::string &path = paths[next++];
    if (loadedMaterialFile(path) || !loadMaterialFile(path))
      continue;
    // No scene has it yet, so no scene that closes would give it back
    m_releasable.materialFiles.insert(canonicalMaterialPath(path));
    m_releaseWanted = true;
    opened = true;
  }
  return opened;
}

std::string ResourceSystem::materialFilePath(uint32_t handle) const {
  for (const auto &[path, cached] : m_materialFiles)
    if (cached == handle)
      return path;
  return {};
}

bool ResourceSystem::saveMaterialFile(uint32_t handle, std::string_view path) {
  const std::string canonical = canonicalMaterialPath(path);
  if (canonical.empty()) {
    LOG_W("[Material] Cannot write a material file without a path");
    return false;
  }
  const std::string resolved = EngineConfig::resolveAsset(canonical);
  const nlohmann::json data = MaterialFile::toJson(*this, getMaterial(handle), canonical);
  if (!MaterialFile::writeJsonFile(resolved, data))
    return false;
  m_failedMaterialFiles.erase(canonical);
  // The file's shared material takes the saved values, so every part using the file shows them at once, as a load
  // would; the parts with copies of their own keep them
  setMaterialFileValues(canonical, handle);
  return true;
}

bool ResourceSystem::setMaterialFileValues(std::string_view path, uint32_t from) {
  auto cached = m_materialFiles.find(canonicalMaterialPath(path));
  if (cached == m_materialFiles.end())
    return false;
  if (cached->second == from)
    return true;
  m_editedMaterialFiles.insert(cached->first);
  Material &shared = getMaterial(cached->second);
  shared = getMaterial(from);
  shared.setSourceFile(cached->first);
  m_hasBlendMaterials = m_hasBlendMaterials || shared.getAlphaMode() == AlphaMode::Blend;
  ++m_shaderRevision; // its shader may have changed: the renderer groups its draws again
  return true;
}

nlohmann::json ResourceSystem::materialFileJson(std::string_view path) {
  auto cached = m_materialFiles.find(canonicalMaterialPath(path));
  if (cached == m_materialFiles.end())
    return nullptr;
  return MaterialFile::toJson(*this, getMaterial(cached->second), cached->first);
}

bool ResourceSystem::setMaterialFileJson(std::string_view path, const nlohmann::json &data) {
  const std::string canonical = canonicalMaterialPath(path);
  if (m_materialFiles.find(canonical) == m_materialFiles.end())
    return false;
  // Read into a material of its own (freed by collectUnusedMaterials), then copied over the shared one
  const uint32_t scratch = createMaterial(getMaterial(0).getShaderHandle());
  MaterialFile::apply(*this, scratch, data, canonical);
  return setMaterialFileValues(canonical, scratch);
}

bool ResourceSystem::reloadMaterialFile(std::string_view path) {
  const std::string canonical = canonicalMaterialPath(path);
  std::ifstream in(EngineConfig::resolveAsset(canonical));
  nlohmann::json data = in ? nlohmann::json::parse(in, nullptr, false) : nlohmann::json();
  if (!in || data.is_discarded() || !data.is_object()) {
    LOG_W("[Material] Cannot read the material file %s", canonical.c_str());
    return false;
  }
  return setMaterialFileJson(canonical, data);
}

int ResourceSystem::materialFileUsers(std::string_view path) {
  auto cached = m_materialFiles.find(canonicalMaterialPath(path));
  if (cached == m_materialFiles.end())
    return 0;
  int users = 0;
  m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    for (uint32_t handle : model.materialHandles)
      users += handle == cached->second ? 1 : 0;
  });
  return users;
}

void ResourceSystem::setTint(Entity entity, int submesh, const glm::vec4 &tint) {
  auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return;
  for (size_t i = 0; i < model->materialHandles.size(); ++i) {
    if (submesh >= 0 && static_cast<int>(i) != submesh)
      continue;
    ensureOwnMaterial(model->materialHandles[i]);
    getMaterial(model->materialHandles[i]).setBaseColorFactor(tint);
    m_hasBlendMaterials = m_hasBlendMaterials || tint.a < 1.0f;
  }
}

bool ResourceSystem::setMaterial(Entity entity, int submesh, std::string_view path) {
  auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return false;
  if (submesh >= static_cast<int>(model->materialHandles.size())) {
    LOG_W("[Material] Entity %d has no part %d", entity, submesh);
    return false;
  }
  std::optional<uint32_t> shared;
  if (!path.empty() && !(shared = loadMaterialFile(path)))
    return false;
  const std::vector<uint32_t> *original = getModelMaterials(model->meshHandle, getMaterial(0).getShaderHandle());
  for (size_t i = 0; i < model->materialHandles.size(); ++i) {
    if (submesh >= 0 && static_cast<int>(i) != submesh)
      continue;
    uint32_t &handle = model->materialHandles[i];
    const uint32_t next = shared ? *shared : original && i < original->size() ? (*original)[i] : 0;
    if (handle == next)
      continue;
    if (auto uses = m_materialUses.find(handle); uses != m_materialUses.end() && uses->second > 0)
      --uses->second;
    ++m_materialUses[next];
    handle = next;
  }
  m_hasBlendMaterials = m_hasBlendMaterials || (shared && getMaterial(*shared).getAlphaMode() == AlphaMode::Blend);
  return true;
}

std::string ResourceSystem::getMaterialFile(Entity entity, int submesh) {
  const auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model || submesh < 0 || submesh >= static_cast<int>(model->materialHandles.size()))
    return {};
  return getMaterial(model->materialHandles[submesh]).getSourceFile();
}

void ResourceSystem::applyModelImport(const std::string &modelPath) {
  const std::filesystem::path targetNorm =
      std::filesystem::path(EngineConfig::resolveAsset(modelPath)).lexically_normal();
  const std::string resolved = PathUtils::normalizeSeparators(targetNorm.string());

  std::vector<uint32_t> matchedMeshes;
  for (const auto &[cachedPath, handle] : m_meshCache) {
    if (std::filesystem::path(EngineConfig::resolveAsset(cachedPath)).lexically_normal() == targetNorm)
      matchedMeshes.push_back(handle);
  }
  if (matchedMeshes.empty())
    return;

  for (uint32_t meshHandle : matchedMeshes) {
    const Mesh &mesh = getMesh(meshHandle);
    const auto &mtlMats = mesh.getMtlMaterials();
    const auto &submeshes = mesh.getSubmeshes();
    const std::unordered_map<int, std::string> imports = resolveModelImport(resolved, mtlMats);
    if (imports.empty())
      continue;

    std::unordered_map<int, uint32_t> linkedHandle;
    for (const auto &[mi, file] : imports) {
      if (const std::optional<uint32_t> h = loadMaterialFile(file))
        linkedHandle[mi] = *h;
    }
    if (linkedHandle.empty())
      continue;

    for (auto &entry : m_modelMaterials) {
      if ((entry.first >> 32) != meshHandle)
        continue;
      // A plain reference: a lambda cannot capture a structured binding in C++17
      std::vector<uint32_t> &oldOriginals = entry.second;
      std::vector<uint32_t> newOriginals = oldOriginals;
      for (size_t i = 0; i < submeshes.size() && i < newOriginals.size(); ++i) {
        if (auto it = linkedHandle.find(submeshes[i].materialIndex); it != linkedHandle.end())
          newOriginals[i] = it->second;
      }
      // Switch every loaded instance whose part still holds the old original (keep per-entity copies intact)
      m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
        if (model.meshHandle != meshHandle)
          return;
        const size_t n = std::min(model.materialHandles.size(), oldOriginals.size());
        for (size_t i = 0; i < n; ++i) {
          if (model.materialHandles[i] == oldOriginals[i] && newOriginals[i] != oldOriginals[i]) {
            if (auto uses = m_materialUses.find(oldOriginals[i]); uses != m_materialUses.end() && uses->second > 0)
              --uses->second;
            ++m_materialUses[newOriginals[i]];
            model.materialHandles[i] = newOriginals[i];
          }
        }
      });
      for (size_t i = 0; i < oldOriginals.size(); ++i) {
        if (newOriginals[i] == oldOriginals[i])
          continue;
        if (auto uses = m_materialUses.find(oldOriginals[i]); uses != m_materialUses.end() && uses->second > 0)
          --uses->second;
        ++m_materialUses[newOriginals[i]];
        m_hasBlendMaterials = m_hasBlendMaterials || getMaterial(newOriginals[i]).getAlphaMode() == AlphaMode::Blend;
      }
      oldOriginals = std::move(newOriginals);
    }
  }
  ++m_shaderRevision;
}

void ResourceSystem::collectUnusedMaterials() {
  m_materialUses.clear();
  for (const auto &[key, handles] : m_modelMaterials)
    for (uint32_t handle : handles)
      ++m_materialUses[handle];
  m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    for (uint32_t handle : model.materialHandles)
      ++m_materialUses[handle];
  });
  for (uint32_t handle : m_pinnedMaterials)
    ++m_materialUses[handle];
  for (const auto &[path, handle] : m_materialFiles)
    ++m_materialUses[handle];

  // Handle 0 is the default material and always stays
  m_hasBlendMaterials = false;
  for (auto it = m_materials.begin(); it != m_materials.end();) {
    if (it->first != 0 && m_materialUses.find(it->first) == m_materialUses.end()) {
      it = m_materials.erase(it);
    } else {
      m_hasBlendMaterials = m_hasBlendMaterials || it->second->getAlphaMode() == AlphaMode::Blend;
      ++it;
    }
  }
}

void ResourceSystem::keepModel(std::string_view path) {
  m_keptModels.insert(PathUtils::normalizeSeparators(std::string(path)));
}

void ResourceSystem::noteSceneAssets(int scene, const std::function<bool(Entity)> &inScene) {
  SceneAssets &assets = m_sceneAssets[scene];
  std::unordered_set<uint32_t> materials;
  m_componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (!inScene(entity))
      return;
    assets.meshes.insert(model.meshHandle);
    materials.insert(model.materialHandles.begin(), model.materialHandles.end());
  });
  std::unordered_map<GLuint, const std::string *> paths;
  for (const auto &[path, texture] : m_textures)
    paths.emplace(texture, &path);
  for (uint32_t handle : materials) {
    const auto material = m_materials.find(handle);
    if (material == m_materials.end())
      continue;
    if (!material->second->getSourceFile().empty())
      assets.materialFiles.insert(material->second->getSourceFile());
    material->second->forEachTexture([&](GLuint texture) {
      if (const auto path = paths.find(texture); path != paths.end())
        assets.textures.insert(*path->second);
    });
  }
  m_componentManager.forEachComponent<Decal>([&](Entity entity, Decal &decal) {
    if (inScene(entity))
      for (const std::string &path : {decal.texture, decal.normalMap})
        if (!path.empty())
          assets.textures.insert(PathUtils::normalizeSeparators(EngineConfig::resolveAsset(path)));
  });
}

void ResourceSystem::sceneClosed(int scene) {
  const auto closed = m_sceneAssets.find(scene);
  if (closed == m_sceneAssets.end())
    return;
  m_releasable.meshes.merge(closed->second.meshes);
  m_releasable.materialFiles.merge(closed->second.materialFiles);
  m_releasable.textures.merge(closed->second.textures);
  m_sceneAssets.erase(closed);
  m_releaseWanted = true;
}

ResourceSystem::Released
ResourceSystem::releaseUnused(const std::function<void(const std::function<void(GLuint)> &)> &alsoUsed) {
  m_releaseWanted = false;
  Released released;
  std::unordered_map<GLuint, const std::string *> paths;
  for (const auto &[path, texture] : m_textures)
    paths.emplace(texture, &path);
  // The textures of what goes, those of the closed scenes, and those inside the model files that go
  std::unordered_set<GLuint> embedded;
  const auto consider = [&](const Material &material) {
    material.forEachTexture([&](GLuint texture) {
      if (const auto path = paths.find(texture); path != paths.end())
        m_releasable.textures.insert(*path->second);
    });
  };
  const auto embeddedIn = [](const Mesh &mesh, auto visit) {
    for (const MtlMaterialData &material : mesh.getMtlMaterials())
      for (GLuint texture : {material.diffuseTextureId, material.normalTextureId, material.emissionTextureId,
                             material.metallicRoughnessTextureId, material.occlusionTextureId})
        if (texture != 0)
          visit(texture);
  };

  std::unordered_set<uint32_t> usedMeshes, usedMaterials(m_pinnedMaterials.begin(), m_pinnedMaterials.end());
  m_componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    usedMeshes.insert(model.meshHandle);
    usedMaterials.insert(model.materialHandles.begin(), model.materialHandles.end());
  });
  // What is still in use stays on the list, for the next time a scene closes
  for (auto it = m_releasable.meshes.begin(); it != m_releasable.meshes.end();) {
    const uint32_t handle = *it;
    const auto mesh = m_meshes.find(handle);
    if (mesh == m_meshes.end()) {
      it = m_releasable.meshes.erase(it);
      continue;
    }
    const auto cached = std::find_if(m_meshCache.begin(), m_meshCache.end(),
                                     [handle](const auto &each) { return each.second == handle; });
    if (usedMeshes.count(handle) > 0 || mesh->second->getAnimation() || cached == m_meshCache.end() ||
        m_keptModels.count(cached->first) > 0) {
      ++it;
      continue;
    }
    for (auto originals = m_modelMaterials.begin(); originals != m_modelMaterials.end();) {
      if (originals->first >> 32 != handle) {
        ++originals;
        continue;
      }
      for (uint32_t original : originals->second) {
        const Material &material = getMaterial(original);
        consider(material);
        if (!material.getSourceFile().empty())
          m_releasable.materialFiles.insert(material.getSourceFile());
      }
      originals = m_modelMaterials.erase(originals);
    }
    embeddedIn(*mesh->second, [&](GLuint texture) { embedded.insert(texture); });
    m_meshCache.erase(cached);
    m_meshes.erase(mesh);
    it = m_releasable.meshes.erase(it);
    ++released.meshes;
  }

  for (const auto &[key, originals] : m_modelMaterials)
    usedMaterials.insert(originals.begin(), originals.end());
  for (auto it = m_releasable.materialFiles.begin(); it != m_releasable.materialFiles.end();) {
    const auto file = m_materialFiles.find(*it);
    if (file != m_materialFiles.end()) {
      if (usedMaterials.count(file->second) > 0 || m_editedMaterialFiles.count(*it) > 0) {
        ++it;
        continue;
      }
      consider(getMaterial(file->second));
      m_materialFiles.erase(file);
    }
    it = m_releasable.materialFiles.erase(it);
  }
  collectUnusedMaterials();

  std::unordered_set<GLuint> used;
  const auto use = [&used](GLuint texture) { used.insert(texture); };
  for (const auto &[handle, material] : m_materials)
    material->forEachTexture(use);
  for (const auto &[handle, mesh] : m_meshes)
    embeddedIn(*mesh, use);
  alsoUsed(use);
  const auto destroy = [&released](GLuint texture) {
    TextureUploader::cancel(texture);
    glDeleteTextures(1, &texture);
    ++released.textures;
  };
  for (auto it = m_releasable.textures.begin(); it != m_releasable.textures.end();) {
    const auto texture = m_textures.find(*it);
    if (texture != m_textures.end()) {
      if (used.count(texture->second) > 0) {
        ++it;
        continue;
      }
      // (the colors made for materials are a texel each, and shared by whoever asks for them next)
      if (it->rfind("solid_", 0) != 0) {
        destroy(texture->second);
        m_textures.erase(texture);
      }
    }
    it = m_releasable.textures.erase(it);
  }
  for (GLuint texture : embedded)
    if (used.count(texture) == 0)
      destroy(texture);
  return released;
}

void ResourceSystem::setMaterialTexture(uint32_t &handle, TextureSlot slot,
                                        GLuint tex) {
  ensureOwnMaterial(handle);
  Material &mat = getMaterial(handle);
  switch (slot) {
  case TextureSlot::Diffuse:
    mat.setDiffuseTexture(tex);
    break;
  case TextureSlot::Normal:
    mat.setNormalTexture(tex);
    break;
  case TextureSlot::MetallicRoughness:
    mat.setMetallicRoughnessTexture(tex);
    break;
  case TextureSlot::Occlusion:
    mat.setOcclusionTexture(tex);
    break;
  case TextureSlot::Height:
    mat.setHeightTexture(tex);
    break;
  case TextureSlot::Emission:
    mat.setEmissionTexture(tex);
    if (mat.getEmissionStrength() == 0.0f) {
      mat.setEmissionColor(glm::vec3(1.0f));
      mat.setEmissionStrength(1.0f);
    }
    break;
  }
}

void ResourceSystem::removeMaterialTexture(uint32_t &handle, TextureSlot slot) {
  if (handle == 0)
    return;
  ensureOwnMaterial(handle);
  Material &def = getMaterial(0);
  Material &mat = getMaterial(handle);
  switch (slot) {
  case TextureSlot::Diffuse:
    mat.setDiffuseTexture(def.getDiffuse());
    mat.setHasDiffuseTexture(false);
    break;
  case TextureSlot::Normal:
    mat.setNormalTexture(def.getNormal());
    break;
  case TextureSlot::MetallicRoughness:
    mat.setMetallicRoughnessTexture(def.getMetallicRoughness());
    break;
  case TextureSlot::Occlusion:
    mat.setOcclusionTexture(def.getOcclusion());
    break;
  case TextureSlot::Height:
    mat.setHeightTexture(0);
    break;
  case TextureSlot::Emission:
    mat.setEmissionTexture(def.getEmission());
    mat.setEmissionColor(def.getEmissionColor());
    mat.setEmissionStrength(def.getEmissionStrength());
    break;
  }
}

void ResourceSystem::setMaterialEmission(uint32_t &handle, const glm::vec3 &color, float strength) {
  ensureOwnMaterial(handle);
  Material &mat = getMaterial(handle);
  mat.setEmissionColor(color);
  mat.setEmissionStrength(strength);
}

void ResourceSystem::setMaterialMetallic(uint32_t &handle, float metallic) {
  ensureOwnMaterial(handle);
  getMaterial(handle).setMetallic(glm::clamp(metallic, 0.0f, 1.0f));
}

void ResourceSystem::setMaterialRoughness(uint32_t &handle, float roughness) {
  ensureOwnMaterial(handle);
  getMaterial(handle).setRoughness(glm::clamp(roughness, 0.0f, 1.0f));
}

int ResourceSystem::findSubmesh(Entity entity, std::string_view part) {
  const auto *model = m_componentManager.tryGet<Model>(entity);
  int index = model ? getMesh(model->meshHandle).findSubmesh(part) : -1;
  if (index < 0)
    LOG_W("[Resources] Entity %d has no part named \"%.*s\"", entity, static_cast<int>(part.size()), part.data());
  return index;
}

void ResourceSystem::setEmission(Entity entity, int submesh, const glm::vec3 &color, float strength) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      setMaterialEmission(h, color, strength);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    setMaterialEmission(model.materialHandles[submesh], color, strength);
  }
}

void ResourceSystem::setTexture(Entity entity, int submesh, TextureSlot slot, std::string_view path) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  GLuint tex = loadTexture(EngineConfig::resolveAsset(path), textureKindOf(slot));
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      setMaterialTexture(h, slot, tex);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    setMaterialTexture(model.materialHandles[submesh], slot, tex);
  }
}

const Material *ResourceSystem::partMaterial(Entity entity, int submesh) {
  const auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model || submesh < 0 || submesh >= static_cast<int>(model->materialHandles.size()))
    return nullptr;
  return &getMaterial(model->materialHandles[static_cast<size_t>(submesh)]);
}

void ResourceSystem::removeTexture(Entity entity, int submesh, TextureSlot slot) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      removeMaterialTexture(h, slot);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    removeMaterialTexture(model.materialHandles[submesh], slot);
  }
}

void ResourceSystem::setMetallic(Entity entity, int submesh, float metallic) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      setMaterialMetallic(h, metallic);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    setMaterialMetallic(model.materialHandles[submesh], metallic);
  }
}

void ResourceSystem::setRoughness(Entity entity, int submesh, float roughness) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      setMaterialRoughness(h, roughness);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    setMaterialRoughness(model.materialHandles[submesh], roughness);
  }
}

void ResourceSystem::setUnlit(Entity entity, int submesh, bool unlit) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  auto apply = [&](uint32_t &handle) {
    ensureOwnMaterial(handle);
    getMaterial(handle).setUnlit(unlit);
  };
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      apply(h);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    apply(model.materialHandles[submesh]);
  }
}

void ResourceSystem::setScreenReflections(Entity entity, int submesh, bool enabled) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  auto apply = [&](uint32_t &handle) {
    ensureOwnMaterial(handle);
    getMaterial(handle).setScreenReflections(enabled);
  };
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      apply(h);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    apply(model.materialHandles[submesh]);
  }
}

void ResourceSystem::setHeightScale(Entity entity, int submesh, float scale) {
  auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return;
  auto apply = [&](uint32_t &handle) {
    ensureOwnMaterial(handle);
    getMaterial(handle).setHeightScale(scale);
  };
  if (submesh < 0) {
    for (auto &h : model->materialHandles)
      apply(h);
  } else if (submesh < static_cast<int>(model->materialHandles.size())) {
    apply(model->materialHandles[submesh]);
  }
}

void ResourceSystem::setRefraction(Entity entity, int submesh, float refraction) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  auto apply = [&](uint32_t &handle) {
    ensureOwnMaterial(handle);
    getMaterial(handle).setRefraction(refraction);
  };
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      apply(h);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    apply(model.materialHandles[submesh]);
  }
}

GLuint ResourceSystem::getOrCreateSolidColorTexture(const glm::vec3 &color) {
  auto clampToU8 = [](float v) -> unsigned int {
    return static_cast<unsigned int>(glm::clamp(v, 0.0f, 1.0f) * 255.0f);
  };
  unsigned int r = clampToU8(color.r);
  unsigned int g = clampToU8(color.g);
  unsigned int b = clampToU8(color.b);
  std::string key = "solid_" + std::to_string(r) + "_" + std::to_string(g) + "_" + std::to_string(b);
  auto it = m_textures.find(key);
  if (it != m_textures.end())
    return it->second;

  std::array<unsigned char, 3> rgb = {static_cast<unsigned char>(r), static_cast<unsigned char>(g),
                                      static_cast<unsigned char>(b)};
  GLuint tex = Material::createSolidColorTexture(rgb);
  if (tex != 0)
    m_textures[std::move(key)] = tex;
  return tex;
}

void ResourceSystem::setSolidColorToMaterial(uint32_t &handle, const glm::vec3 &color) {
  ensureOwnMaterial(handle);
  Material &mat = getMaterial(handle);
  GLuint tex = getOrCreateSolidColorTexture(color);
  // The color replaces the base color entirely, keeping only its alpha
  mat.setBaseColorFactor(glm::vec4(1.0f, 1.0f, 1.0f, mat.getBaseColorFactor().a));
  mat.setDiffuseTexture(tex);
  mat.setHasDiffuseTexture(true);
  mat.setDiffuseColor(color);
}

void ResourceSystem::setSolidColor(Entity entity, int submesh, const glm::vec3 &color) {
  auto *modelPtr = m_componentManager.tryGet<Model>(entity);
  if (!modelPtr) {
    return;
  }

  auto &model = *modelPtr;
  if (submesh < 0) {
    for (auto &h : model.materialHandles)
      setSolidColorToMaterial(h, color);
  } else if (submesh < static_cast<int>(model.materialHandles.size())) {
    setSolidColorToMaterial(model.materialHandles[submesh], color);
  }
}
// --- Custom surface shaders ---------------------------------------------------------------------------------------

namespace {
std::filesystem::file_time_type modifiedTime(const std::string &path) {
  std::error_code error;
  const auto time = std::filesystem::last_write_time(path, error);
  return error ? std::filesystem::file_time_type{} : time;
}

std::string defineLines(const CustomShaderCode &code, bool mask, bool transparentSsr = false) {
  std::string defines = "#define CUSTOM_SURFACE\n";
  if (code.hasSurface)
    defines += "#define CUSTOM_HAS_SURFACE\n";
  if (code.hasVertex)
    defines += "#define CUSTOM_HAS_VERTEX\n";
  if (mask)
    defines += "#define ALPHA_MASK\n";
  if (transparentSsr)
    defines += "#define TRANSPARENT_SSR\n";
  // The lit shader has 13 textures of its own (including SSR) and a stage may use 16: with 4 custom textures it drops
  // the BRDF table (12 + 4 = 16). More than 4 is refused on load (refreshCustomShader), so it never gets here.
  const int textureCount = static_cast<int>(std::count_if(
      code.params.begin(), code.params.end(),
      [](const ShaderParamDecl &param) { return param.type == ShaderParamType::Texture; }));
  if (textureCount >= 4)
    defines += "#define ANALYTIC_BRDF\n";
  return defines;
}

// The standard lit shader with the file's code injected, or null (logged by Shader) when it does not compile
std::unique_ptr<Shader> buildCustomShader(const CustomShader &custom, const CustomShaderCode &code, bool mask,
                                          bool transparentSsr = false) {
  ShaderInjection injection{custom.path, code.vertexStage, code.fragmentStage};
  auto shader = std::make_unique<Shader>(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX),
                                         EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT),
                                         defineLines(code, mask, transparentSsr), injection);
  return shader->getShaderID() == 0 ? nullptr : std::move(shader);
}

// The depth shaders with the file injected, for the shadow passes (see CustomShader::shadowHandle)
std::unique_ptr<Shader> buildCustomShadowShader(const CustomShader &custom, const CustomShaderCode &code) {
  std::string defines = defineLines(code, false);
  if (code.blend)
    defines += "#define CUSTOM_BLEND\n";
  ShaderInjection injection{custom.path, code.vertexStage, code.fragmentStage};
  auto shader = std::make_unique<Shader>(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_SHADOW),
                                         EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_SHADOW), defines,
                                         injection);
  return shader->getShaderID() == 0 ? nullptr : std::move(shader);
}

// The TAA motion shaders with vertex() injected (see CustomShader::motionHandle)
std::unique_ptr<Shader> buildCustomMotionShader(const CustomShader &custom, const CustomShaderCode &code) {
  ShaderInjection injection{custom.path, code.vertexStage, {}};
  auto shader = std::make_unique<Shader>(EngineConfig::resolvePath("../assets/shaders/motion.vert"),
                                         EngineConfig::resolvePath("../assets/shaders/motion.frag"),
                                         "#define CUSTOM_HAS_VERTEX\n", injection);
  return shader->getShaderID() == 0 ? nullptr : std::move(shader);
}
} // namespace

std::string ResourceSystem::canonicalShaderPath(std::string_view path) {
  std::string normalized = PathUtils::normalizeSeparators(std::string(path));
  if (normalized.compare(0, EngineConfig::ASSETS_PREFIX.size(), EngineConfig::ASSETS_PREFIX) == 0)
    normalized.erase(0, EngineConfig::ASSETS_PREFIX.size());
  return normalized;
}

const CustomShader *ResourceSystem::findCustomShader(std::string_view path) const {
  auto it = m_customShaders.find(canonicalShaderPath(path));
  return it == m_customShaders.end() ? nullptr : &it->second;
}

bool ResourceSystem::refreshCustomShader(CustomShader &custom) {
  custom.modified = modifiedTime(custom.diskPath);
  const auto failed = [&custom](const std::string &why) {
    custom.lastError = why;
    LOG_E("[Shader] %s: %s", custom.path.c_str(), why.c_str());
    return false;
  };
  std::string source;
  if (custom.preview) {
    source = *custom.preview;
  } else {
    std::ifstream file(custom.diskPath);
    if (!file.is_open())
      return failed("cannot open " + custom.diskPath);
    std::ostringstream text;
    text << file.rdbuf();
    source = text.str();
    // A shader graph: its nodes make the surface shader text
    if (isShaderGraphPath(custom.path)) {
      ShaderGraph graph;
      std::string error;
      if (!shaderGraphFromJson(source, graph, error))
        return failed("not a shader graph (" + error + ")");
      const ShaderGraphCompile compiled = compileShaderGraph(graph, custom.path);
      if (!compiled.error.empty())
        return failed(compiled.error);
      source = compiled.code;
    }
  }

  CustomShaderCode code = parseCustomShader(source);
  if (!code.error.empty())
    return failed(code.error);
  const int textureCount = static_cast<int>(std::count_if(
      code.params.begin(), code.params.end(),
      [](const ShaderParamDecl &param) { return param.type == ShaderParamType::Texture; }));
  if (textureCount > 4)
    return failed("declares " + std::to_string(textureCount) + " texture parameters (maximum is 4); " +
                  (custom.ok ? "the last working version keeps running" : "its materials use the standard shader"));
  std::unique_ptr<Shader> normal = buildCustomShader(custom, code, false);
  std::unique_ptr<Shader> mask;
  if (normal && custom.maskHandle)
    mask = buildCustomShader(custom, code, true);
  std::unique_ptr<Shader> transparent;
  if (normal && custom.transparentHandle)
    transparent = buildCustomShader(custom, code, false, true);
  if (!normal || (custom.maskHandle && !mask) || (custom.transparentHandle && !transparent))
    return failed(std::string("did not compile (see the log)") +
                  (custom.ok ? "; the last working version keeps running" : "; its materials use the standard shader"));

  // The shadow variant is separate: if it does not compile, the shader still draws and its parts cast the shadow of
  // their original geometry, as before it existed
  std::unique_ptr<Shader> shadow;
  if (code.castsShadow) {
    shadow = buildCustomShadowShader(custom, code);
    if (!shadow)
      LOG_W("[Shader] %s: its shadow variant did not compile (the file may use something only the lit shader has); "
            "parts using it cast the shadow of their original geometry",
            custom.path.c_str());
  }

  custom.code = std::move(code);
  custom.ok = true;
  custom.lastError.clear();
  if (shadow) {
    if (!custom.shadowHandle)
      custom.shadowHandle = m_nextShader++;
    m_shaders[custom.shadowHandle] = std::move(shadow);
  } else if (custom.shadowHandle) {
    m_shaders.erase(custom.shadowHandle);
    custom.shadowHandle = 0;
  }
  if (custom.motionHandle) {
    m_shaders.erase(custom.motionHandle);
    custom.motionHandle = 0;
  }
  custom.motionFailed = false;
  if (!custom.handle)
    custom.handle = m_nextShader++;
  m_shaders[custom.handle] = std::move(normal);
  m_customByHandle[custom.handle] = &custom;
  if (mask) {
    m_shaders[custom.maskHandle] = std::move(mask);
    m_customByHandle[custom.maskHandle] = &custom;
  }
  if (transparent) {
    m_shaders[custom.transparentHandle] = std::move(transparent);
    m_customByHandle[custom.transparentHandle] = &custom;
  }
  return true;
}

CustomShader &ResourceSystem::loadCustomShader(const std::string &path) {
  auto [it, added] = m_customShaders.try_emplace(path);
  CustomShader &custom = it->second;
  if (added) {
    custom.path = path;
    custom.diskPath = EngineConfig::resolveAsset(path);
    refreshCustomShader(custom);
  } else if (!custom.ok && modifiedTime(custom.diskPath) != custom.modified) {
    refreshCustomShader(custom); // a file that did not compile, edited since
  }
  return custom;
}

uint32_t ResourceSystem::customMaskHandle(CustomShader &custom) {
  if (!custom.ok)
    return 0;
  if (!custom.maskHandle) {
    std::unique_ptr<Shader> mask = buildCustomShader(custom, custom.code, true);
    if (!mask)
      return custom.handle; // the cut-out is lost, the shader is not
    custom.maskHandle = m_nextShader++;
    m_shaders[custom.maskHandle] = std::move(mask);
    m_customByHandle[custom.maskHandle] = &custom;
  }
  return custom.maskHandle;
}

uint32_t ResourceSystem::customMotionHandle(uint32_t shaderHandle) {
  auto it = m_customByHandle.find(shaderHandle);
  if (it == m_customByHandle.end())
    return 0;
  auto owned = m_customShaders.find(it->second->path);
  if (owned == m_customShaders.end())
    return 0;
  CustomShader &custom = owned->second;
  if (!custom.ok || !custom.code.hasVertex || custom.motionFailed)
    return 0;
  if (!custom.motionHandle) {
    std::unique_ptr<Shader> motion = buildCustomMotionShader(custom, custom.code);
    if (!motion) {
      custom.motionFailed = true;
      LOG_W("[Shader] %s: vertex() does not compile in TAA's motion pass (it uses something only the lit shader has); "
            "its parts are followed as if vertex() did not move them",
            custom.path.c_str());
      return 0;
    }
    custom.motionHandle = m_nextShader++;
    m_shaders[custom.motionHandle] = std::move(motion);
  }
  return custom.motionHandle;
}

uint32_t ResourceSystem::transparentVariantOf(uint32_t shaderHandle, bool unbaked, bool logOnDemand) {
  if (auto it = m_customByHandle.find(shaderHandle); it != m_customByHandle.end()) {
    auto owned = m_customShaders.find(it->second->path);
    if (owned == m_customShaders.end())
      return shaderHandle;
    CustomShader &custom = owned->second;
    if (!custom.ok)
      return shaderHandle;
    if (!custom.transparentHandle) {
      std::unique_ptr<Shader> variant = buildCustomShader(custom, custom.code, false, true);
      if (!variant)
        return shaderHandle;
      custom.transparentHandle = m_nextShader++;
      m_shaders[custom.transparentHandle] = std::move(variant);
      m_customByHandle[custom.transparentHandle] = &custom;
      if (logOnDemand)
        LOG_D("[Shaders] compiled on demand: custom TRANSPARENT_SSR (%s)", custom.path.c_str());
    }
    return custom.transparentHandle;
  }
  if (m_litVariantsReady) {
    if (auto it = m_litHandleToVariant.find(shaderHandle); it != m_litHandleToVariant.end()) {
      switch (it->second) {
      case LitVariant::Base:
      case LitVariant::AlphaMask:
        return litVariant(unbaked ? LitVariant::NoBakedTransparentSsr : LitVariant::TransparentSsr, logOnDemand);
      case LitVariant::NoBakedBase:
      case LitVariant::NoBakedAlphaMask:
        return litVariant(LitVariant::NoBakedTransparentSsr, logOnDemand);
      default: break;
      }
    }
  }
  if (auto it = m_transparentVariants.find(shaderHandle); it != m_transparentVariants.end())
    return it->second;
  return shaderHandle;
}

uint32_t ResourceSystem::standardHandleFor(const Material &material) {
  const uint32_t base = getMaterial(0).getShaderHandle();
  if (material.getBaseAlphaMode() == AlphaMode::Mask)
    if (auto variant = m_maskVariants.find(base); variant != m_maskVariants.end())
      return variant->second;
  return base;
}

void ResourceSystem::useShaderOf(Material &material) {
  const std::string &path = material.getShaderPath();
  CustomShader *custom = nullptr;
  if (!path.empty()) {
    if (auto it = m_customShaders.find(path); it != m_customShaders.end())
      custom = &it->second;
  }
  uint32_t handle = standardHandleFor(material);
  if (custom && custom->ok)
    handle = material.getBaseAlphaMode() == AlphaMode::Mask ? customMaskHandle(*custom) : custom->handle;
  const bool blend = custom && custom->ok && custom->code.blend;
  material.setShaderHandle(handle);
  material.setShaderBlend(blend);
  m_hasBlendMaterials = m_hasBlendMaterials || blend;
  ++m_shaderRevision;
}

void ResourceSystem::setMaterialShader(uint32_t &handle, std::string_view path) {
  const std::string canonical = path.empty() ? std::string() : canonicalShaderPath(path);
  if (canonical.empty() && (handle == 0 || getMaterial(handle).getShaderPath().empty()))
    return; // already the standard shader
  ensureOwnMaterial(handle);
  Material &material = getMaterial(handle);
  if (canonical.empty()) {
    material.shaderParams().clear();
  } else {
    loadCustomShader(canonical);
  }
  material.setShaderPath(canonical);
  useShaderOf(material);
}

void ResourceSystem::setMaterialShaderParam(uint32_t &handle, std::string_view name, const ShaderValue &value) {
  if (handle == 0 || getMaterial(handle).getShaderPath().empty()) {
    LOG_W("[Shader] Parameter \"%.*s\": the part has no custom shader (setShader first)", static_cast<int>(name.size()),
          name.data());
    return;
  }
  const CustomShader *custom = findCustomShader(getMaterial(handle).getShaderPath());
  const ShaderParamDecl *decl = nullptr;
  if (custom && custom->ok) {
    for (const ShaderParamDecl &candidate : custom->code.params)
      if (candidate.name == name)
        decl = &candidate;
    if (!decl) {
      LOG_W("[Shader] %s has no parameter \"%.*s\"", custom->path.c_str(), static_cast<int>(name.size()), name.data());
      return;
    }
    if (!shaderValueFits(value, decl->type)) {
      LOG_W("[Shader] %s: parameter \"%.*s\" cannot take that kind of value", custom->path.c_str(),
            static_cast<int>(name.size()), name.data());
      return;
    }
  }

  ensureOwnMaterial(handle);
  ShaderParam param;
  param.value = decl ? shaderValueAs(value, decl->type) : value;
  if (const std::string *texturePath = std::get_if<std::string>(&param.value))
    param.texture = texturePath->empty() ? 0 : loadTexture(EngineConfig::resolveAsset(*texturePath));
  getMaterial(handle).shaderParams()[std::string(name)] = std::move(param);
}

void ResourceSystem::setShader(Entity entity, int submesh, std::string_view path) {
  auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return;
  if (submesh < 0) {
    for (auto &h : model->materialHandles)
      setMaterialShader(h, path);
  } else if (submesh < static_cast<int>(model->materialHandles.size())) {
    setMaterialShader(model->materialHandles[submesh], path);
  } else {
    LOG_W("[Shader] Entity %d has no part %d", entity, submesh);
  }
}

void ResourceSystem::setShaderParam(Entity entity, int submesh, std::string_view name, const ShaderValue &value) {
  auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model)
    return;
  if (submesh < 0) {
    for (auto &h : model->materialHandles)
      if (h != 0 && !getMaterial(h).getShaderPath().empty())
        setMaterialShaderParam(h, name, value);
  } else if (submesh < static_cast<int>(model->materialHandles.size())) {
    setMaterialShaderParam(model->materialHandles[submesh], name, value);
  } else {
    LOG_W("[Shader] Entity %d has no part %d", entity, submesh);
  }
}

std::string ResourceSystem::getShader(Entity entity, int submesh) {
  const auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model || submesh < 0 || submesh >= static_cast<int>(model->materialHandles.size()))
    return {};
  return getMaterial(model->materialHandles[submesh]).getShaderPath();
}

std::optional<ShaderValue> ResourceSystem::getShaderParam(Entity entity, int submesh, std::string_view name) {
  const auto *model = m_componentManager.tryGet<Model>(entity);
  if (!model || submesh < 0 || submesh >= static_cast<int>(model->materialHandles.size()))
    return std::nullopt;
  const Material &material = getMaterial(model->materialHandles[submesh]);
  if (material.getShaderPath().empty())
    return std::nullopt;
  const CustomShader *custom = findCustomShader(material.getShaderPath());
  const ShaderParamDecl *decl = nullptr;
  if (custom && custom->ok)
    for (const ShaderParamDecl &candidate : custom->code.params)
      if (candidate.name == name)
        decl = &candidate;
  if (auto it = material.getShaderParams().find(std::string(name)); it != material.getShaderParams().end())
    return decl ? shaderValueAs(it->second.value, decl->type) : it->second.value;
  if (decl)
    return shaderParamDefault(*decl);
  return std::nullopt;
}

bool ResourceSystem::reloadChangedShaders() {
  bool changed = false;
  bool litFilesChanged = false;
  if (m_litVariantsReady) {
    const auto vTime = modifiedTime(EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX));
    const auto fTime = modifiedTime(EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT));
    if ((vTime != std::filesystem::file_time_type{} && vTime != m_litVertexModified) ||
        (fTime != std::filesystem::file_time_type{} && fTime != m_litFragmentModified)) {
      m_litVertexModified = vTime;
      m_litFragmentModified = fTime;
      litFilesChanged = true;
      if (reloadLitVariants()) {
        LOG_I("[Shaders] Reloaded compiled lit shader variants");
        changed = true;
      }
    }
  }
  for (auto &[path, custom] : m_customShaders) {
    if (custom.preview && !litFilesChanged)
      continue; // the editor's text runs, not the file
    const auto time = modifiedTime(custom.diskPath);
    if (!litFilesChanged && (time == custom.modified || time == std::filesystem::file_time_type{}))
      continue;
    if (!refreshCustomShader(custom))
      continue;
    LOG_I("[Shader] Reloaded %s", path.c_str());
    for (auto &[handle, material] : m_materials)
      if (material->getShaderPath() == path)
        useShaderOf(*material);
    changed = true;
  }
  return changed;
}

bool ResourceSystem::previewCustomShader(const std::string &path, const std::string &text) {
  const std::string key = canonicalShaderPath(path);
  auto [it, added] = m_customShaders.try_emplace(key);
  CustomShader &custom = it->second;
  if (added) {
    custom.path = key;
    custom.diskPath = EngineConfig::resolveAsset(key);
  }
  custom.preview = text;
  if (!refreshCustomShader(custom))
    return false;
  for (auto &[handle, material] : m_materials)
    if (material->getShaderPath() == key)
      useShaderOf(*material);
  ++m_shaderRevision;
  return true;
}

void ResourceSystem::endShaderPreview(const std::string &path) {
  auto it = m_customShaders.find(canonicalShaderPath(path));
  if (it == m_customShaders.end() || !it->second.preview)
    return;
  it->second.preview.reset();
  // The file again; if it does not compile, its materials use the standard shader, as when such a file is first
  // loaded (not the preview's text, which nothing on disk says any more)
  if (!refreshCustomShader(it->second))
    it->second.ok = false;
  for (auto &[handle, material] : m_materials)
    if (material->getShaderPath() == it->first)
      useShaderOf(*material);
  ++m_shaderRevision;
}
