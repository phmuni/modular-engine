#pragma once
// Material files (assets/materials/*.mat.json): a shader with its values, the base color, the six textures and the
// PBR values, shared by every model part that names the file (see ResourceSystem::loadMaterialFile).
//
// {
//   "format": "modular-engine-material", "version": 1,
//   "shader": "shaders/examples/water.glsl",          // omitted: the standard shader
//   "shaderParams": {"waveHeight": 0.4},
//   "color": [1, 1, 1, 1],          // tints the diffuse texture; without one it is the color itself (alpha optional)
//   "textures": {"diffuse": "...", "normal": "...", "emission": "...", "metallicRoughness": "...", "occlusion": "...",
//                "height": "..."},     // height: white high, black heightScale below (standard shader only)
//   "metallic": 0, "roughness": 0.5, "occlusionStrength": 1,
//   "emission": {"color": [0, 0, 0], "strength": 0},
//   "alpha": "opaque" | "mask" | "blend", "alphaCutoff": 0.5,
//   "doubleSided": false, "unlit": false, "screenReflections": true, "refraction": 0, "heightScale": 0.02
// }
// Texture paths are relative to assets/, like a scene's.

#include "rendering/resources/customShader.h"
#include "rendering/resources/decodedImage.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class Material;
class ResourceSystem;

namespace MaterialFile {

inline constexpr const char *kFormat = "modular-engine-material";
inline constexpr int kVersion = 1;

// A custom shader value as JSON: a number, an array of 2 to 4 numbers, or a texture's path
nlohmann::json shaderValueToJson(const ShaderValue &value);
std::optional<ShaderValue> shaderValueFromJson(const nlohmann::json &data);

// Fills the material `handle` (a fresh one, used by nothing yet) from a file's JSON. A key of the wrong type is a
// warning naming `source`, and that value keeps its default.
void apply(ResourceSystem &resources, uint32_t handle, const nlohmann::json &data, const std::string &source);

// The texture files apply() will load, resolved, in its order and with the kind each is read as
std::vector<std::pair<std::string, TextureKind>> texturesOf(const nlohmann::json &data);

// The material as a file's JSON. A texture without a file (embedded in a .glb) cannot be named and is left out with a
// warning naming `source`.
nlohmann::json toJson(ResourceSystem &resources, const Material &material, const std::string &source);

// Defaults of a fresh material file (gray color, roughness 0.5, metallic 0, opaque).
nlohmann::json defaultJson();

// Makes a file stem safe: letters, digits, '_', '-', space; anything else becomes '_'. Falls back to "Material".
std::string safeName(const std::string &name);

// Returns a free "<folderDisk>/<safeName>[ N]<suffix>" path on disk (suffix defaults to ".mat.json").
std::string uniquePath(const std::string &folderDisk, const std::string &name,
                       const std::string &suffix = ".mat.json");

// Path relative to assets/ (drops leading "../assets/"). Outside every asset folder: keeps relative paths, warns and
// keeps normalized absolute paths.
std::string assetRelativePath(const std::string &path, const std::string &source = {});

// Atomic write (temp file + rename) of JSON with 2-space indent.
bool writeJsonFile(const std::string &diskPath, const nlohmann::json &data);

// Writes a new default material file into `folder` (asset-relative folder like "" or "materials", or an absolute
// directory path) with a safe, non-colliding name. Returns the asset-relative path (or disk path if outside assets/),
// or empty string on failure.
std::string createMaterialFile(const std::string &folder, const std::string &name = "New Material");

} // namespace MaterialFile
