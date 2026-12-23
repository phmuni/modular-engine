#pragma once
// Texture set matching by filename (pure, no GL) plus roughness/metallic packing and DirectX normal flipping.

#include <optional>
#include <string>
#include <vector>

class ResourceSystem;
using Entity = int;

enum class TextureSetSlot {
  None,
  Diffuse,
  NormalGL,
  NormalDX,
  Roughness,
  Gloss,
  Metallic,
  Occlusion,
  Orm,
  Emission,
  Height,
  Ignored
};

struct TextureFileMatch {
  std::string path;
  std::string setName;
  TextureSetSlot slot = TextureSetSlot::None;
  std::string keyword;
};

struct TextureSet {
  std::string name;   // normalized set name (tokens before keyword, joined by '_')
  std::string folder; // parent directory of the files (from the first matched file)
  std::string diffuse;
  std::string normal;
  bool normalIsDirectX = false;
  std::string roughness;
  bool roughnessIsGloss = false;
  std::string metallic;
  std::string occlusion;
  std::string orm;
  std::string emission;
  std::string height;                  // height, displacement, disp or bump: white high
  std::vector<std::string> ignored;    // ignored files (opacity, mask, specular, ...)
  std::vector<std::string> duplicates; // extra files that lost to an earlier sorted name for the same slot
};

struct PreparedTextureSet {
  std::string setName;
  std::string diffuse;
  std::string normal;
  std::string emission;
  std::string metallicRoughness;
  std::string occlusion;
  std::string height;
  std::optional<float> roughnessFactor;
  std::optional<float> metallicFactor;
  bool flippedDirectXNormal = false;
  bool packedMetallicRoughness = false;
  std::vector<std::string> warnings;
};

// Pure classification of one texture filename/path (no filesystem or GL access).
TextureFileMatch classifyTextureFile(const std::string &path);

// Pure grouping of a list of file paths into texture sets by name (no filesystem or GL access).
std::vector<TextureSet> matchTextureSet(const std::vector<std::string> &paths);

// Lists image files in `folderDisk` (non-recursive) and groups them with `matchTextureSet`.
std::vector<TextureSet> scanTextureSetsInFolder(const std::string &folderDisk);

// Packs separate roughness (or gloss) and/or metallic maps into `<outputPath>` (R=255, G=roughness, B=metallic).
// Reuses an existing output file when it is at least as new as the source files. Returns outputPath on success, "" on
// failure.
std::string packMetallicRoughness(const std::string &roughnessPath, bool isGloss, const std::string &metallicPath,
                                  const std::string &outputPath, bool *reused = nullptr);

// Flips the green channel of a normal map (G = 255 - G), writing `<dir>/<stem><suffix>.png` next to `sourcePath`.
// Returns the written/reused path on success, "" on failure.
std::string flipNormalGreen(const std::string &sourcePath, const std::string &suffix, bool reuseIfNewer,
                            bool *reused = nullptr);

// Prepares a matched texture set for use on a material: packs roughness/metallic into `<set>_mr.png` when no ORM is
// present, flips DirectX normals into `<stem>_gl.png`, and sets factors per D13/D14.
PreparedTextureSet prepareTextureSet(const TextureSet &set);

// The largest side (in pixels) of an image this code packs or flips; a bigger one is refused with a warning, since two
// 16k maps would take about 1 GB while being combined.
constexpr int kMaxProcessedImageSide = 8192;

// A texture outside the project's asset folders is copied into `assets/textures/<subfolder>/` (an identical file
// already there is reused, a different one with the same name gets a free name), so scenes and material files never
// keep a path from this machine. A path already inside the asset folders is returned unchanged. Returns the disk path
// to use, or the original path when the copy fails (with a warning).
std::string copyTextureIntoAssets(const std::string &path, const std::string &subfolder = {});

// copyTextureIntoAssets for every file of a set, into `textures/<set name>/`. Returns the set with its paths updated.
TextureSet copyTextureSetIntoAssets(const TextureSet &set);

// Applies a prepared texture set to an entity's part (textures + roughness/metallic factors). A slot the set has no
// texture for is cleared, so the part shows exactly the set.
void applyPreparedTextureSet(ResourceSystem &resources, Entity entity, int submesh, const PreparedTextureSet &prepared);

// Creates a new `<folder>/<set>.mat.json` material file from the texture set containing `texturePath` (asset-relative
// or absolute disk path). Returns the written path (asset-relative when under assets/), or "" on failure.
std::string createMaterialFromTextureSet(ResourceSystem &resources, const std::string &texturePath,
                                         std::string *statusOut = nullptr);
