#pragma once
// Resource system for loading and managing meshes, materials, shaders, and textures.

#include "foundation/core/config.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/mesh.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <glm/glm.hpp>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Material;
class Shader;
struct MtlMaterialData;
using GLuint = unsigned int;

enum class TextureSlot { Diffuse = 0, Normal = 1, Emission = 2, MetallicRoughness = 3, Occlusion = 4, Height = 5 };

// Built-in variants of the lit shader (vertexShader.vert + fragmentShader.frag). Base and AlphaMask compile at startup;
// the rest compile lazily on first use or during scene load warm-up.
enum class LitVariant : uint8_t {
  Base = 0,
  AlphaMask,
  Impostor,
  ImpostorCapture,
  Terrain,
  Decal,
  TransparentSsr,
  NoBakedBase,
  NoBakedAlphaMask,
  NoBakedImpostor,
  NoBakedTerrain,
  NoBakedDecal,
  NoBakedTransparentSsr,
  Count
};

struct ModelLoadResult {
  uint32_t meshHandle;
  std::vector<uint32_t> materialHandles;
};

// A custom surface shader file in use (see customShader.h): compiled once per file and variant, and shared by every
// material that names it
struct CustomShader {
  std::string path;     // the asset path materials name it by ("shaders/water.glsl")
  std::string diskPath; // where the file is
  std::filesystem::file_time_type modified;
  CustomShaderCode code;          // the version that last compiled
  bool ok = false;                // whether any version compiled; if not, materials draw with the standard shader
  uint32_t handle = 0;            // the shader running it (0 while it does not compile)
  uint32_t maskHandle = 0;        // the alpha-masked variant, made when a cut-out material first needs it
  uint32_t transparentHandle = 0; // the TRANSPARENT_SSR variant, made lazily when a transparent draw needs it
  // The depth-pass variant (shadow shaders with the file injected): vertex() moves what the shadow draws and
  // surface() may discard. 0 when the file says `#pragma noshadow` or the variant did not compile, in which case the
  // part casts a shadow from its original geometry (or none, for noshadow).
  uint32_t shadowHandle = 0;
  // The TAA motion-pass variant (motion.vert with vertex() injected), compiled lazily on first use. 0 when the file
  // has no vertex(), not yet needed, or compilation failed (in which case motionFailed is true and the part falls back
  // to rigid/skinned motion).
  uint32_t motionHandle = 0;
  bool motionFailed = false;
  // Text the editor gives while a shader graph is edited (previewCustomShader): used instead of the file, which is
  // then not watched, until the preview ends
  std::optional<std::string> preview;
  std::string lastError; // why the last refresh failed (empty when it compiled)
};

class ResourceSystem : public BaseSystem {
private:
  std::unordered_map<uint32_t, std::unique_ptr<Mesh>> m_meshes;
  std::unordered_map<uint32_t, std::unique_ptr<Material>> m_materials;
  std::unordered_map<uint32_t, std::unique_ptr<Shader>> m_shaders;

  std::unordered_map<std::string, GLuint> m_textures;
  std::unordered_map<std::string, uint32_t> m_meshCache;
  // Meshes being read on worker threads (preloadModel), by normalized path
  std::unordered_map<std::string, std::future<MeshData>> m_pendingMeshes;
  // Textures being read on worker threads (preloadTextures), by normalized path, until loadTexture takes them
  struct PendingTexture {
    TextureKind kind;
    std::future<DecodedImage> image;
  };
  std::unordered_map<std::string, PendingTexture> m_pendingTextures;
  // The threads that read them, which stop at the next texture once `cancelled`
  struct TextureReader {
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::future<void> done;
  };
  std::vector<TextureReader> m_textureReaders;

  // Materials loaded with each (mesh, shader); entities created from the same file share them until one of them
  // changes its copy. Kept alive by the cache.
  std::unordered_map<uint64_t, std::vector<uint32_t>> m_modelMaterials;

  // How many model slots use each material, recounted every frame by collectUnusedMaterials()
  std::unordered_map<uint32_t, uint32_t> m_materialUses;
  // Material files by canonical path, and the ones that could not be read (warned once)
  std::unordered_map<std::string, uint32_t> m_materialFiles;
  std::unordered_set<std::string> m_failedMaterialFiles;
  std::vector<uint32_t> m_pinnedMaterials;
  // See noteSceneAssets: what the open scenes used, by scene, and what those that closed did and is not freed yet
  struct SceneAssets {
    std::unordered_set<uint32_t> meshes;
    std::unordered_set<std::string> materialFiles, textures; // as m_materialFiles and m_textures have them
  };
  std::unordered_map<int, SceneAssets> m_sceneAssets;
  SceneAssets m_releasable;
  bool m_releaseWanted = false;
  std::unordered_set<std::string> m_keptModels;          // by normalized path
  std::unordered_set<std::string> m_editedMaterialFiles; // changed in memory: the file may not say the same
  bool m_hasBlendMaterials = false;
  std::unordered_map<uint32_t, uint32_t> m_maskVariants;
  std::unordered_map<uint32_t, uint32_t> m_transparentVariants;

  struct LitVariantEntry {
    std::string defines;
    uint32_t handle = 0;
    bool failed = false;
    LitVariant fallback = LitVariant::Base;
  };
  std::array<LitVariantEntry, static_cast<size_t>(LitVariant::Count)> m_litVariants{};
  std::array<std::string, static_cast<size_t>(LitVariant::Count)> m_testLitVariantDefines{};
  std::unordered_map<uint32_t, LitVariant> m_litHandleToVariant;
  std::filesystem::file_time_type m_litVertexModified{};
  std::filesystem::file_time_type m_litFragmentModified{};
  bool m_litVariantsReady = false;

  // Custom surface shaders by asset path, and by the shader handle that runs them (elements never move)
  std::unordered_map<std::string, CustomShader> m_customShaders;
  std::unordered_map<uint32_t, const CustomShader *> m_customByHandle;
  uint32_t m_shaderRevision = 0;

  size_t m_textureUploadBudget = EngineConfig::TEXTURE_UPLOAD_BUDGET;
  uint32_t m_nextMesh = 0;
  uint32_t m_nextMaterial = 0;
  uint32_t m_nextShader = 1;

  mutable int m_shaderCompileCount = 0;
  mutable double m_shaderCompileMs = 0.0;
  mutable int m_shaderFromCache = 0;
  void syncShaderCompileStats() const;

  ComponentManager &m_componentManager;

  CustomShader &loadCustomShader(const std::string &path);
  // Reads, parses and compiles the file again; false (logged) leaves what ran before as it was
  bool refreshCustomShader(CustomShader &custom);
  uint32_t customMaskHandle(CustomShader &custom);
  // Points the material at the shader its path and alpha mode call for
  void useShaderOf(Material &material);
  uint32_t standardHandleFor(const Material &material);

  // Uploads parsed data to the GPU and caches it; texture files decoded with it go into the texture cache
  uint32_t storeMesh(const std::string &path, MeshData &data, uint64_t startNs, bool readInBackground);

public:
  ResourceSystem(ComponentManager &cm);
  ~ResourceSystem();

  // Mesh / Model
  // Starts reading a model (geometry and textures) on a worker thread; a later loadMesh/loadModel of the same path
  // only uploads it, or waits for the read to finish
  void preloadModel(std::string_view path);
  // Whether a preloadModel read of this path is still going on
  bool isModelPending(std::string_view path) const;
  // Starts reading texture files on a few worker threads; a later loadTexture of the same path and kind only uploads
  // it, or waits for the read to finish. Those loaded, or being read, are skipped.
  struct TextureRequest {
    std::string path; // resolved (EngineConfig::resolveAsset)
    TextureKind kind;
  };
  void preloadTextures(const std::vector<TextureRequest> &textures);
  // How the texture of a material slot is read
  static TextureKind textureKindOf(TextureSlot slot) {
    if (slot == TextureSlot::Normal)
      return TextureKind::Normal;
    const bool data =
        slot == TextureSlot::MetallicRoughness || slot == TextureSlot::Occlusion || slot == TextureSlot::Height;
    return data ? TextureKind::Data : TextureKind::Color;
  }
  // Whether a preloadTextures read of this path is still going on
  bool isTexturePending(std::string_view path) const;
  // Lets go of the textures read ahead that nothing loaded (a scene that was dropped, or did not use them after all)
  void dropPreloadedTextures();
  size_t preloadedTextureCount() const { return m_pendingTextures.size(); }
  // Uploads background reads that finished and sends waiting texture data; call once per frame
  void update();
  // Texture bytes sent to the GPU per frame (EngineConfig::TEXTURE_UPLOAD_BUDGET by default)
  void setTextureUploadBudget(size_t bytes) { m_textureUploadBudget = bytes; }
  uint32_t loadMesh(std::string_view path);
  ModelLoadResult loadModel(std::string_view path, uint32_t shaderHandle);
  Mesh &getMesh(uint32_t handle);
  // Path a mesh was loaded from, empty if unknown
  std::string getMeshPath(uint32_t handle) const;
  // Materials a model file starts with for this shader (before any per-entity change), or null if not loaded
  const std::vector<uint32_t> *getModelMaterials(uint32_t meshHandle, uint32_t shaderHandle) const;

  // Shader
  uint32_t loadShader(std::string_view vertexPath, std::string_view fragmentPath, std::string_view defines = {});
  // The asset path a custom shader is known by: relative to assets/ without a "../assets/" in front
  static std::string canonicalShaderPath(std::string_view path);
  // Variant of `shaderHandle` used by alpha-masked (cut-out) materials; without one, masks render opaque
  void setMaskVariant(uint32_t shaderHandle, uint32_t maskShaderHandle) {
    m_maskVariants[shaderHandle] = maskShaderHandle;
  }
  // Variant of `shaderHandle` used by transparent draws that trace SSR or refraction
  void setTransparentVariant(uint32_t shaderHandle, uint32_t variantHandle) {
    m_transparentVariants[shaderHandle] = variantHandle;
  }
  void initLitVariants(uint32_t baseHandle, uint32_t maskHandle);
  uint32_t litVariant(LitVariant variant, bool logOnDemand = true);
  bool isLitVariantCompiled(LitVariant variant) const;
  bool hasLitVariantFailed(LitVariant variant) const;
  uint32_t unbakedVariantOf(uint32_t shaderHandle, bool logOnDemand = true);
  uint32_t transparentVariantOf(uint32_t shaderHandle, bool unbaked = false, bool logOnDemand = true);
  // Test-only hook: appends extra defines to a lazy lit variant before its first compile (e.g. to force failure).
  void setLitVariantExtraDefines(LitVariant variant, std::string defines);
  // Rebuilds only the lit variants that have already been compiled (used by hot reload and tests).
  bool reloadLitVariants();
  Shader &getShader(uint32_t handle);
  int shaderCompileCount() const;
  double shaderCompileMs() const;
  int shaderFromCacheCount() const;
  void logShaderCompileStats() const;

  // Custom surface shaders
  // Gives the material (copied first if shared) the shader in the file `path` (relative to assets/; "" for the
  // standard shader, which also drops its parameters). A file that does not compile is logged with its name, and the
  // material keeps drawing with the standard shader (it still remembers the path, so fixing the file brings it back).
  void setMaterialShader(uint32_t &handle, std::string_view path);
  // A value for one of the material's shader uniforms: a number, vec2/3/4, or a texture's asset path. A name the shader
  // does not declare, or a value of the wrong kind, is logged and ignored.
  void setMaterialShaderParam(uint32_t &handle, std::string_view name, const ShaderValue &value);
  // The same on an entity's parts; `submesh` -1 is all of them, an index out of range a warning
  void setShader(Entity entity, int submesh, std::string_view path);
  void setShaderParam(Entity entity, int submesh, std::string_view name, const ShaderValue &value);
  // A part's shader file ("" for the standard shader or no such part), and one of its values (the file's default when
  // the part did not set it; nothing for a name the shader does not have)
  std::string getShader(Entity entity, int submesh);
  std::optional<ShaderValue> getShaderParam(Entity entity, int submesh, std::string_view name);
  // The custom shader a shader handle runs, or null for the engine's own shaders
  const CustomShader *customShaderForHandle(uint32_t shaderHandle) const {
    auto it = m_customByHandle.find(shaderHandle);
    return it == m_customByHandle.end() ? nullptr : it->second;
  }
  // Returns the TAA motion shader handle for a custom vertex() shader, compiling it lazily on first use (0 on failure
  // or when the shader has no vertex())
  uint32_t customMotionHandle(uint32_t shaderHandle);
  bool hasCustomShaders() const { return !m_customByHandle.empty(); }
  // Points the material at the shader its path and alpha mode call for, after either changed in place
  void refreshMaterialShader(uint32_t handle) { useShaderOf(getMaterial(handle)); }
  // The shader file in use under this path (null when no material asked for it yet)
  const CustomShader *findCustomShader(std::string_view path) const;
  // Compiles again the files that changed on disk since they were read (a fixed typo shows at once; an edit that does
  // not compile is logged and the last good version keeps running). Returns whether any shader changed.
  bool reloadChangedShaders();
  // The editor's live preview of a shader graph: `text` (surface shader text) runs for every material using `path`
  // instead of what the file says, until endShaderPreview. Returns whether it compiled; when it does not, the last
  // version that did keeps running and lastError says why.
  bool previewCustomShader(const std::string &path, const std::string &text);
  // Back to the file (after Save it is the same text; after closing without saving, the saved version)
  void endShaderPreview(const std::string &path);
  // Counts every change of which shader a material draws with, so the renderer groups its draws again
  uint32_t shaderRevision() const { return m_shaderRevision; }

  // Material files (assets/materials/*.mat.json, see materialFile.h): read once and shared by every part that uses
  // them, so a change to the file's material shows on all of them; a part changed on its own gets a copy first
  // (ensureOwnMaterial), which remembers the file (Material::getSourceFile). Paths are relative to assets/.
  // The shared material of the file, or nothing (with one warning) when it cannot be read
  std::optional<uint32_t> loadMaterialFile(std::string_view path);
  // Opens the files of a scene still on its way that are not loaded yet, from `next` on, until `budgetMs` have gone by
  // (one at least). True while it opened any, false once there was nothing left to open. A file nobody uses in the end
  // (the scene was cancelled) is let go like those of a closed scene, see releaseUnused.
  bool openMaterialFilesAhead(const std::vector<std::string> &paths, size_t &next, double budgetMs);
  // The file's shared material if it is loaded already (reads nothing), and whether reading it failed
  std::optional<uint32_t> loadedMaterialFile(std::string_view path) const;
  bool materialFileFailed(std::string_view path) const;
  // The file a shared material handle was read from, "" for any other material (copies included)
  std::string materialFilePath(uint32_t handle) const;
  // Writes the material as a material file; false (with a warning) when the file cannot be written
  bool saveMaterialFile(uint32_t handle, std::string_view path);
  // Gives a part (submesh -1: every part) the file's shared material; "" gives it back the model file's own material.
  // Returns false, changing nothing, when the file cannot be read or the part does not exist.
  bool setMaterial(Entity entity, int submesh, std::string_view path);
  // The material file a part uses or was copied from ("" for the model file's own material, or no such part)
  std::string getMaterialFile(Entity entity, int submesh);
  // Editing a file's shared material in memory (the editor's inspector and its undo): the file is written only by
  // saveMaterialFile. False when the file is not loaded.
  // The shared material as the file would hold it (null when not loaded)
  nlohmann::json materialFileJson(std::string_view path);
  bool setMaterialFileJson(std::string_view path, const nlohmann::json &data);
  // Copies the values of another material (one entity's copy, as edited) into the shared material
  bool setMaterialFileValues(std::string_view path, uint32_t from);
  // Reads the file again, dropping what was changed in memory
  bool reloadMaterialFile(std::string_view path);
  // How many model parts use the file's shared material (copies of it not counted)
  int materialFileUsers(std::string_view path);
  // Applies `<model>.import.json` to every cached model-material list and every loaded instance of `modelPath` whose
  // parts still hold the model's old originals; per-entity copies stay untouched.
  void applyModelImport(const std::string &modelPath);
  static std::string canonicalMaterialPath(std::string_view path) { return canonicalShaderPath(path); }

  // Material
  uint32_t createMaterial(uint32_t shaderHandle);
  Material &getMaterial(uint32_t handle);
  // Whether the handle still names a material (unused ones are let go, see collectUnusedMaterials)
  bool hasMaterial(uint32_t handle) const { return m_materials.count(handle) > 0; }
  // The material a part of an entity's model draws with, or null (no model, part out of range)
  const Material *partMaterial(Entity entity, int submesh);

  size_t getMaterialCount() const { return m_materials.size(); }
  // Whether any live material blends; lets the renderer skip per-part alpha checks when none does
  bool hasBlendMaterials() const { return m_hasBlendMaterials; }
  size_t getTextureCount() const { return m_textures.size(); }

  // Copy-on-write: gives `handle` a material of its own if it is the default or used by another slot
  void ensureOwnMaterial(uint32_t &handle);
  // Frees materials no Model uses anymore; call once per frame, after entities were destroyed
  void collectUnusedMaterials();
  // Materials kept alive (and counted as used, so changing one copies it first) while something outside the scene
  // refers to them: the editor's Play snapshot
  void setPinnedMaterials(std::vector<uint32_t> handles) { m_pinnedMaterials = std::move(handles); }

  // ---- Letting go of what closed scenes used ----
  // What a scene's models and decals use is noted while it is open; once it has closed, releaseUnused frees what of it
  // nothing uses any more, from memory and from the GPU: meshes, material files and textures. It is read again if it is
  // needed again. Kept: what no scene used (a game's own: it may be made again at any moment), models asked for with
  // keepModel, animated models (the animation system refers to their skeletons), and material files edited in memory.
  void noteSceneAssets(int scene, const std::function<bool(Entity)> &inScene);
  void sceneClosed(int scene);
  void keepModel(std::string_view path);
  // Whether a scene closed since the last releaseUnused
  bool releaseWanted() const { return m_releaseWanted; }
  // `alsoUsed` calls its argument with each texture something outside the materials draws with. How many it freed. The
  // caller sees that no saved copy of the scene (Play's, the undo history's) needs them.
  struct Released {
    size_t meshes = 0, textures = 0;
  };
  Released releaseUnused(const std::function<void(const std::function<void(GLuint)> &)> &alsoUsed);
  bool hasMesh(uint32_t handle) const { return m_meshes.count(handle) > 0; }
  size_t getMeshCount() const { return m_meshes.size(); }

  // Material helpers
  void setMaterialMetallic(uint32_t &handle, float metallic);
  void setMaterialRoughness(uint32_t &handle, float roughness);
  void setMaterialTexture(uint32_t &handle, TextureSlot slot, GLuint tex);
  void setMaterialEmission(uint32_t &handle, const glm::vec3 &color, float strength);
  void removeMaterialTexture(uint32_t &handle, TextureSlot slot);

  // Texture
  // Normal maps load as TextureKind::Normal, metallic-roughness and occlusion maps as TextureKind::Data; one that
  // cannot be used (missing, or a grayscale height map) gives 0
  GLuint loadTexture(std::string_view path, TextureKind kind = TextureKind::Color);
  // Path a texture was loaded from ("solid_r_g_b" for solid colors), empty if unknown
  std::string getTexturePath(GLuint texture) const;

  // Entity API
  // Index of the entity's part with this name, or -1 (with a warning)
  int findSubmesh(Entity entity, std::string_view part);
  void setEmission(Entity entity, int submesh, const glm::vec3 &color, float strength);
  void setTexture(Entity entity, int submesh, TextureSlot slot, std::string_view path);
  void removeTexture(Entity entity, int submesh, TextureSlot slot);
  void setMetallic(Entity entity, int submesh, float metallic);
  void setRoughness(Entity entity, int submesh, float roughness);
  void setUnlit(Entity entity, int submesh, bool unlit);
  void setScreenReflections(Entity entity, int submesh, bool enabled);
  void setRefraction(Entity entity, int submesh, float refraction);
  // How deep a height map makes the surface look (texture coordinates; clamped to 0..Material::kMaxHeightScale)
  void setHeightScale(Entity entity, int submesh, float scale);
  // The color a diffuse texture is multiplied by (glTF baseColorFactor; alpha multiplies its alpha). A part without a
  // texture takes its color from setSolidColor instead.
  void setTint(Entity entity, int submesh, const glm::vec4 &tint);

  // Solid color helpers
  GLuint getOrCreateSolidColorTexture(const glm::vec3 &color);
  void setSolidColorToMaterial(uint32_t &handle, const glm::vec3 &color);
  void setSolidColor(Entity entity, int submesh, const glm::vec3 &color);
};