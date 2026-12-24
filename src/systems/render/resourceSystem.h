#pragma once
// Resource system for loading and managing meshes, materials, shaders, and textures.

#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/surfaceShaders.h"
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
struct MtlMaterialData;

enum class TextureSlot { Diffuse = 0, Normal = 1, Emission = 2, MetallicRoughness = 3, Occlusion = 4, Height = 5 };

struct ModelLoadResult {
  uint32_t meshHandle;
  std::vector<uint32_t> materialHandles;
};

// A custom surface shader file in use (see customShader.h), shared by every material that names it
struct CustomShader {
  std::string path;     // the asset path materials name it by ("shaders/water.glsl")
  std::string diskPath; // where the file is
  std::filesystem::file_time_type modified;
  uint32_t surface = 0;   // what its materials are drawn as (Material::getSurface)
  CustomShaderCode code;  // the version that last compiled
  SurfaceShaders shaders; // that version's
  bool ok = false;        // whether any version compiled; if not, materials draw with the standard shader
  // Text the editor gives while a shader graph is edited (previewCustomShader): used instead of the file, which is
  // then not watched, until the preview ends
  std::optional<std::string> preview;
  std::string lastError; // why the last refresh failed (empty when it compiled)
};

class ResourceSystem : public BaseSystem {
private:
  std::unordered_map<uint32_t, std::unique_ptr<Mesh>> m_meshes;
  std::unordered_map<uint32_t, std::unique_ptr<Material>> m_materials;

  std::unordered_map<std::string, gpu::Texture> m_textures;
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

  // Materials loaded with each mesh; entities created from the same file share them until one of them
  // changes its copy. Kept alive by the cache.
  std::unordered_map<uint32_t, std::vector<uint32_t>> m_modelMaterials;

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
  size_t m_colorsMade = 0;                               // since the last releaseUnusedColors
  std::unordered_set<std::string> m_keptModels;          // by normalized path
  std::unordered_set<std::string> m_editedMaterialFiles; // changed in memory: the file may not say the same
  bool m_hasBlendMaterials = false;

  SurfaceShaders m_standardShaders;
  std::unordered_map<std::string, CustomShader> m_customShaders; // by asset path (elements never move)
  std::vector<CustomShader *> m_surfaces;                        // surface 1 is the first
  std::filesystem::file_time_type m_shadersModified{};           // the newest of the engine's own files

  size_t m_textureUploadBudget = EngineConfig::TEXTURE_UPLOAD_BUDGET;
  uint32_t m_nextMesh = 0;
  uint32_t m_nextMaterial = 0;

  mutable int m_shaderCompileCount = 0;
  mutable double m_shaderCompileMs = 0.0;
  mutable int m_shaderFromCache = 0;
  void syncShaderCompileStats() const;

  ComponentManager &m_componentManager;

  CustomShader &loadCustomShader(const std::string &path);
  CustomShader &customShaderAt(const std::string &path); // added when new, not read yet
  // Reads, parses and compiles the file again; false (logged) leaves what ran before as it was
  bool refreshCustomShader(CustomShader &custom);
  void useShaderOf(Material &material);
  void refreshMaterialsOf(const CustomShader &custom);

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
  ModelLoadResult loadModel(std::string_view path);
  Mesh &getMesh(uint32_t handle);
  // Path a mesh was loaded from, empty if unknown
  std::string getMeshPath(uint32_t handle) const;
  // Materials a model file starts with (before any per-entity change), or null if not loaded
  const std::vector<uint32_t> *getModelMaterials(uint32_t meshHandle) const;

  // Shaders
  // What a surface (Material::getSurface) is drawn with in a pass, compiled when first asked for. Where a material's
  // own shader has nothing to say, or does not compile, that is the standard surface's.
  const Shader &surfaceShader(uint32_t surface, SurfacePass pass);
  // The material's own shader behind a surface, or null for the standard one
  const CustomShader *customShader(uint32_t surface) const { return surface == 0 ? nullptr : m_surfaces[surface - 1]; }
  bool hasCustomShaders() const { return !m_surfaces.empty(); }
  int shaderCompileCount() const;
  double shaderCompileMs() const;
  int shaderFromCacheCount() const;
  void logShaderCompileStats() const;

  // Custom surface shaders
  // Gives the material (copied first if shared) the shader in the file `path` (relative to assets/; "" for the
  // standard shader, which also drops its parameters). A file that does not compile is logged with its name, and the
  // material keeps drawing with the standard shader (it still remembers the path, so fixing the file brings it back).
  void setMaterialShader(uint32_t &handle, std::string_view path);
  // A value for one of the material's shader parameters: a number, vec2/3/4, or a texture's asset path. A name the
  // shader does not declare, or a value of the wrong kind, is logged and ignored.
  void setMaterialShaderParam(uint32_t &handle, std::string_view name, const ShaderValue &value);
  // The same on an entity's parts; `submesh` -1 is all of them, an index out of range a warning
  void setShader(Entity entity, int submesh, std::string_view path);
  void setShaderParam(Entity entity, int submesh, std::string_view name, const ShaderValue &value);
  // A part's shader file ("" for the standard shader or no such part), and one of its values (the file's default when
  // the part did not set it; nothing for a name the shader does not have)
  std::string getShader(Entity entity, int submesh);
  std::optional<ShaderValue> getShaderParam(Entity entity, int submesh, std::string_view name);
  // Points the material at the surface its shader path calls for, after either changed in place
  void refreshMaterialShader(uint32_t handle) { useShaderOf(getMaterial(handle)); }
  // The asset path a custom shader is known by: relative to assets/ without a "../assets/" in front
  static std::string canonicalShaderPath(std::string_view path);
  // The shader file in use under this path (null when no material asked for it yet)
  const CustomShader *findCustomShader(std::string_view path) const;
  // Compiles again the files that changed on disk since they were read, the engine's own included (a fixed typo shows
  // at once; an edit that does not compile is logged and the last good version keeps running). Returns whether any
  // shader changed.
  bool reloadChangedShaders();
  // The editor's live preview of a shader graph: `text` (surface shader text) runs for every material using `path`
  // instead of what the file says, until endShaderPreview. Returns whether it compiled; when it does not, the last
  // version that did keeps running and lastError says why.
  bool previewCustomShader(const std::string &path, const std::string &text);
  // Back to the file (after Save it is the same text; after closing without saving, the saved version)
  void endShaderPreview(const std::string &path);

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
  uint32_t createMaterial();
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
  Released releaseUnused(const std::function<void(const std::function<void(gpu::Texture)> &)> &alsoUsed);
  // The colors made for materials (setSolidColor) are a texture each: once kColorsMade new ones were (a color that
  // changes every frame), frees those nothing draws with, or they would fill the GPU's texture table. Once per frame.
  static constexpr size_t kColorsMade = 256;
  void releaseUnusedColors(const std::function<void(const std::function<void(gpu::Texture)> &)> &alsoUsed);
  bool hasMesh(uint32_t handle) const { return m_meshes.count(handle) > 0; }
  size_t getMeshCount() const { return m_meshes.size(); }

  // Material helpers
  void setMaterialMetallic(uint32_t &handle, float metallic);
  void setMaterialRoughness(uint32_t &handle, float roughness);
  void setMaterialTexture(uint32_t &handle, TextureSlot slot, gpu::Texture tex);
  void setMaterialEmission(uint32_t &handle, const glm::vec3 &color, float strength);
  void removeMaterialTexture(uint32_t &handle, TextureSlot slot);

  // Texture
  // Normal maps load as TextureKind::Normal, metallic-roughness and occlusion maps as TextureKind::Data; one that
  // cannot be used (missing, or a grayscale height map) gives 0
  gpu::Texture loadTexture(std::string_view path, TextureKind kind = TextureKind::Color);
  // Path a texture was loaded from ("solid_r_g_b" for solid colors), empty if unknown
  std::string getTexturePath(gpu::Texture texture) const;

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
  gpu::Texture getOrCreateSolidColorTexture(const glm::vec3 &color);
  void setSolidColorToMaterial(uint32_t &handle, const glm::vec3 &color);
  void setSolidColor(Entity entity, int submesh, const glm::vec3 &color);
};