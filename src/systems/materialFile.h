#pragma once
// Material files (assets/materials/*.mat.json): a shader with its values, the base color, the five textures and the
// PBR values, shared by every model part that names the file (see ResourceSystem::loadMaterialFile).
//
// {
//   "format": "modular-engine-material", "version": 1,
//   "shader": "shaders/examples/water.glsl",          // omitted: the standard shader
//   "shaderParams": {"waveHeight": 0.4},
//   "color": [1, 1, 1, 1],          // tints the diffuse texture; without one it is the color itself (alpha optional)
//   "textures": {"diffuse": "...", "normal": "...", "emission": "...", "metallicRoughness": "...", "occlusion": "..."},
//   "metallic": 0, "roughness": 0.5, "occlusionStrength": 1,
//   "emission": {"color": [0, 0, 0], "strength": 0},
//   "alpha": "opaque" | "mask" | "blend", "alphaCutoff": 0.5,
//   "doubleSided": false, "unlit": false, "screenReflections": true, "refraction": 0
// }
// Texture paths are relative to assets/, like a scene's.

#include "rendering/resources/customShader.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <optional>
#include <string>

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

// The material as a file's JSON. A texture without a file (embedded in a .glb) cannot be named and is left out with a
// warning naming `source`.
nlohmann::json toJson(ResourceSystem &resources, const Material &material, const std::string &source);

} // namespace MaterialFile
