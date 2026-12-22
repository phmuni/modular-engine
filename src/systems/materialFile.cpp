#include "systems/materialFile.h"

#include "foundation/core/engineName.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/material.h"
#include "systems/resourceSystem.h"
#include <cctype>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>

namespace MaterialFile {
namespace {
using json = nlohmann::json;

constexpr std::pair<TextureSlot, const char *> kSlots[] = {{TextureSlot::Diffuse, "diffuse"},
                                                           {TextureSlot::Normal, "normal"},
                                                           {TextureSlot::Emission, "emission"},
                                                           {TextureSlot::MetallicRoughness, "metallicRoughness"},
                                                           {TextureSlot::Occlusion, "occlusion"},
                                                           {TextureSlot::Height, "height"}};

GLuint textureIn(const Material &material, TextureSlot slot) {
  switch (slot) {
  case TextureSlot::Diffuse: return material.hasDiffuseTexture() ? material.getDiffuse() : 0;
  case TextureSlot::Normal: return material.getNormal();
  case TextureSlot::Emission: return material.getEmission();
  case TextureSlot::MetallicRoughness: return material.getMetallicRoughness();
  case TextureSlot::Occlusion: return material.getOcclusion();
  case TextureSlot::Height: return material.getHeight();
  }
  return 0;
}

// The texture in a slot, 0 for none (the material's default stands for none)
GLuint ownTextureIn(const Material &material, TextureSlot slot) {
  const GLuint texture = textureIn(material, slot);
  return Material::isDefaultTexture(texture) ? 0 : texture;
}

void warn(const std::string &source, const char *key, const char *expected) {
  LOG_W("[Material] %s: \"%s\" should be %s; it is skipped", source.c_str(), key, expected);
}

// A number at `key`, or nothing (with a warning when the key is there with another type)
std::optional<float> number(const json &data, const char *key, const std::string &source) {
  if (!data.contains(key))
    return std::nullopt;
  if (!data[key].is_number()) {
    warn(source, key, "a number");
    return std::nullopt;
  }
  return data[key].get<float>();
}

std::optional<bool> boolean(const json &data, const char *key, const std::string &source) {
  if (!data.contains(key))
    return std::nullopt;
  if (!data[key].is_boolean()) {
    warn(source, key, "true or false");
    return std::nullopt;
  }
  return data[key].get<bool>();
}

// An array of `minSize` to `maxSize` numbers; missing components are 1 (an alpha left out is opaque)
std::optional<glm::vec4> numbers(const json &data, const char *key, size_t minSize, size_t maxSize,
                                 const std::string &source) {
  if (!data.contains(key))
    return std::nullopt;
  const json &value = data[key];
  bool ok = value.is_array() && value.size() >= minSize && value.size() <= maxSize;
  glm::vec4 result(1.0f);
  for (size_t i = 0; ok && i < value.size(); ++i) {
    ok = value[i].is_number();
    if (ok)
      result[static_cast<int>(i)] = value[i].get<float>();
  }
  if (!ok) {
    warn(source, key, minSize == maxSize ? "an array of 3 numbers" : "an array of 3 or 4 numbers");
    return std::nullopt;
  }
  return result;
}

json array(const glm::vec3 &v) { return json::array({v.x, v.y, v.z}); }
} // namespace

json shaderValueToJson(const ShaderValue &value) {
  if (const float *n = std::get_if<float>(&value))
    return *n;
  if (const glm::vec2 *v = std::get_if<glm::vec2>(&value))
    return json::array({v->x, v->y});
  if (const glm::vec3 *v = std::get_if<glm::vec3>(&value))
    return json::array({v->x, v->y, v->z});
  if (const glm::vec4 *v = std::get_if<glm::vec4>(&value))
    return json::array({v->x, v->y, v->z, v->w});
  return std::get<std::string>(value);
}

std::optional<ShaderValue> shaderValueFromJson(const json &data) {
  if (data.is_number())
    return data.get<float>();
  if (data.is_string())
    return data.get<std::string>();
  if (data.is_array() && data.size() >= 2 && data.size() <= 4) {
    float v[4] = {0, 0, 0, 0};
    for (size_t i = 0; i < data.size(); ++i) {
      if (!data[i].is_number())
        return std::nullopt;
      v[i] = data[i].get<float>();
    }
    if (data.size() == 2)
      return glm::vec2(v[0], v[1]);
    if (data.size() == 3)
      return glm::vec3(v[0], v[1], v[2]);
    return glm::vec4(v[0], v[1], v[2], v[3]);
  }
  return std::nullopt;
}

std::vector<std::pair<std::string, TextureKind>> texturesOf(const json &data) {
  std::vector<std::pair<std::string, TextureKind>> textures;
  if (!data.is_object() || !data.contains("textures") || !data["textures"].is_object())
    return textures;
  for (const auto &[slot, name] : kSlots) {
    const auto path = data["textures"].find(name);
    if (path != data["textures"].end() && path->is_string() && !path->get_ref<const std::string &>().empty())
      textures.emplace_back(EngineConfig::resolveAsset(path->get<std::string>()), ResourceSystem::textureKindOf(slot));
  }
  return textures;
}

void apply(ResourceSystem &resources, uint32_t handle, const json &data, const std::string &source) {
  if (!data.is_object()) {
    LOG_W("[Material] %s is not a JSON object; the material keeps its defaults", source.c_str());
    return;
  }
  if (data.contains("format") &&
      !(data["format"].is_string() && EngineName::isFormat(data["format"].get<std::string>(), "material")))
    LOG_W("[Material] %s: \"format\" is not \"%s\"; reading it anyway", source.c_str(), kFormat);

  // The handle is new and used by nothing, so the helpers below change it in place (no copy-on-write)
  uint32_t h = handle;
  if (data.contains("textures")) {
    if (!data["textures"].is_object()) {
      warn(source, "textures", "an object");
    } else {
      for (const auto &[slot, name] : kSlots) {
        if (!data["textures"].contains(name))
          continue;
        const json &path = data["textures"][name];
        if (!path.is_string() || path.get<std::string>().empty()) {
          warn(source, name, "a texture path");
          continue;
        }
        const GLuint texture = resources.loadTexture(EngineConfig::resolveAsset(path.get<std::string>()), ResourceSystem::textureKindOf(slot));
        if (texture == 0) {
          LOG_W("[Material] %s: cannot use the %s texture %s", source.c_str(), name, path.get<std::string>().c_str());
          continue;
        }
        resources.setMaterialTexture(h, slot, texture);
      }
    }
  }

  Material &material = resources.getMaterial(h);
  if (const auto color = numbers(data, "color", 3, 4, source)) {
    if (material.hasDiffuseTexture()) {
      material.setBaseColorFactor(*color);
    } else {
      material.setDiffuseColor(glm::vec3(*color));
      material.setBaseColorFactor(glm::vec4(1.0f, 1.0f, 1.0f, color->a));
    }
  }
  if (const auto v = number(data, "metallic", source))
    material.setMetallic(glm::clamp(*v, 0.0f, 1.0f));
  if (const auto v = number(data, "roughness", source))
    material.setRoughness(glm::clamp(*v, 0.0f, 1.0f));
  if (const auto v = number(data, "occlusionStrength", source))
    material.setOcclusionStrength(glm::clamp(*v, 0.0f, 1.0f));
  if (data.contains("emission")) {
    const json &emission = data["emission"];
    if (!emission.is_object()) {
      warn(source, "emission", "an object with color and strength");
    } else {
      if (const auto color = numbers(emission, "color", 3, 3, source))
        material.setEmissionColor(glm::vec3(*color));
      if (const auto strength = number(emission, "strength", source))
        material.setEmissionStrength(std::max(*strength, 0.0f));
    }
  }
  if (data.contains("alpha")) {
    const std::string mode = data["alpha"].is_string() ? data["alpha"].get<std::string>() : std::string();
    if (mode == "opaque")
      material.setAlphaMode(AlphaMode::Opaque);
    else if (mode == "mask")
      material.setAlphaMode(AlphaMode::Mask);
    else if (mode == "blend")
      material.setAlphaMode(AlphaMode::Blend);
    else
      warn(source, "alpha", "\"opaque\", \"mask\" or \"blend\"");
  }
  if (const auto v = number(data, "alphaCutoff", source))
    material.setAlphaCutoff(glm::clamp(*v, 0.0f, 1.0f));
  if (const auto v = boolean(data, "doubleSided", source))
    material.setDoubleSided(*v);
  if (const auto v = boolean(data, "unlit", source))
    material.setUnlit(*v);
  if (const auto v = boolean(data, "screenReflections", source))
    material.setScreenReflections(*v);
  if (const auto v = number(data, "refraction", source))
    material.setRefraction(*v);
  if (const auto v = number(data, "heightScale", source))
    material.setHeightScale(*v);

  // The shader last: it picks its variant from the alpha mode, and its values need it set
  std::string shader;
  if (data.contains("shader")) {
    if (data["shader"].is_string())
      shader = data["shader"].get<std::string>();
    else
      warn(source, "shader", "a shader file's path");
  }
  if (!shader.empty() && shader != "standard") {
    resources.setMaterialShader(h, shader);
    if (data.contains("shaderParams")) {
      if (!data["shaderParams"].is_object()) {
        warn(source, "shaderParams", "an object");
      } else {
        for (const auto &[name, value] : data["shaderParams"].items()) {
          if (const std::optional<ShaderValue> parsed = shaderValueFromJson(value))
            resources.setMaterialShaderParam(h, name, *parsed);
          else
            warn(source, name.c_str(), "a number, an array of 2 to 4 numbers or a texture path");
        }
      }
    }
  } else {
    resources.refreshMaterialShader(h);
  }
}

json toJson(ResourceSystem &resources, const Material &material, const std::string &source) {
  json data;
  data["format"] = kFormat;
  data["version"] = kVersion;
  if (!material.getShaderPath().empty()) {
    data["shader"] = material.getShaderPath();
    json params = json::object();
    for (const auto &[name, param] : material.getShaderParams())
      params[name] = shaderValueToJson(param.value);
    if (!params.empty())
      data["shaderParams"] = std::move(params);
  }

  const bool textured = material.hasDiffuseTexture() &&
                        resources.getTexturePath(material.getDiffuse()).rfind("solid_", 0) != 0;
  const glm::vec4 factor = material.getBaseColorFactor();
  // A solid color texture (setColor) is the color itself, as is the diffuse color without a texture
  if (textured)
    data["color"] = json::array({factor.r, factor.g, factor.b, factor.a});
  else
    data["color"] = json::array({material.getDiffuseColor().r, material.getDiffuseColor().g,
                                 material.getDiffuseColor().b, factor.a});

  json textures = json::object();
  for (const auto &[slot, name] : kSlots) {
    const GLuint texture = ownTextureIn(material, slot);
    if (texture == 0 || (slot == TextureSlot::Diffuse && !textured))
      continue;
    const std::string path = resources.getTexturePath(texture);
    if (path.empty()) {
      LOG_W("[Material] %s: the %s texture has no file (embedded in the model?); it is left out", source.c_str(), name);
      continue;
    }
    textures[name] = assetRelativePath(path, source);
  }
  if (!textures.empty())
    data["textures"] = std::move(textures);

  data["metallic"] = material.getMetallic();
  data["roughness"] = material.getRoughness();
  if (material.getOcclusionStrength() != 1.0f)
    data["occlusionStrength"] = material.getOcclusionStrength();
  if (material.getEmissionStrength() > 0.0f || material.getEmissionColor() != glm::vec3(0.0f))
    data["emission"] = {{"color", array(material.getEmissionColor())}, {"strength", material.getEmissionStrength()}};
  const AlphaMode alpha = material.getBaseAlphaMode();
  data["alpha"] = alpha == AlphaMode::Mask ? "mask" : alpha == AlphaMode::Blend ? "blend" : "opaque";
  if (alpha == AlphaMode::Mask)
    data["alphaCutoff"] = material.getAlphaCutoff();
  if (material.isDoubleSided())
    data["doubleSided"] = true;
  if (material.isUnlit())
    data["unlit"] = true;
  if (!material.screenReflections())
    data["screenReflections"] = false;
  if (material.getRefraction() > 0.0f)
    data["refraction"] = material.getRefraction();
  if (material.getHeight() != 0 || material.getHeightScale() != Material::kDefaultHeightScale)
    data["heightScale"] = material.getHeightScale();
  return data;
}

json defaultJson() {
  json data;
  data["format"] = kFormat;
  data["version"] = kVersion;
  data["color"] = json::array({0.8f, 0.8f, 0.8f, 1.0f});
  data["metallic"] = 0.0f;
  data["roughness"] = 0.5f;
  data["alpha"] = "opaque";
  return data;
}

std::string safeName(const std::string &name) {
  std::string out;
  out.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c) || c == '_' || c == '-' || c == ' ')
      out.push_back(static_cast<char>(c));
    else
      out.push_back('_');
  }
  while (!out.empty() && out.front() == ' ')
    out.erase(out.begin());
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out.empty() ? std::string("Material") : out;
}

std::string uniquePath(const std::string &folderDisk, const std::string &name, const std::string &suffix) {
  namespace fs = std::filesystem;
  const std::string base = safeName(name);
  const fs::path dir(folderDisk);
  std::error_code ec;
  fs::path candidate = dir / (base + suffix);
  if (!fs::exists(candidate, ec))
    return PathUtils::normalizeSeparators(candidate.string());
  for (int n = 2; n < 100000; ++n) {
    candidate = dir / (base + " " + std::to_string(n) + suffix);
    if (!fs::exists(candidate, ec))
      return PathUtils::normalizeSeparators(candidate.string());
  }
  return PathUtils::normalizeSeparators(candidate.string());
}

std::string assetRelativePath(const std::string &path, const std::string &source) {
  if (path.empty())
    return {};
  const std::string rel = EngineConfig::relativePath(path);
  if (rel.compare(0, EngineConfig::ASSETS_PREFIX.size(), EngineConfig::ASSETS_PREFIX) == 0)
    return rel.substr(EngineConfig::ASSETS_PREFIX.size());
  // Outside the project (escaping past the parent of bin/, or on another drive): warn and write the absolute path
  if (std::filesystem::path(rel).is_absolute() || rel.compare(0, 6, "../../") == 0) {
    if (!source.empty())
      LOG_W("[Material] %s: %s is outside the asset folders; writing its absolute path", source.c_str(), path.c_str());
    return PathUtils::normalizeSeparators(std::filesystem::path(path).lexically_normal().string());
  }
  return rel;
}

bool writeJsonFile(const std::string &diskPath, const json &data) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path target(diskPath);
  if (target.has_parent_path())
    fs::create_directories(target.parent_path(), ec);
  const std::string tmp = diskPath + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out || !(out << data.dump(2) << '\n')) {
      LOG_W("[Material] Cannot write %s", diskPath.c_str());
      fs::remove(tmp, ec);
      return false;
    }
    out.flush();
    if (!out) {
      LOG_W("[Material] Cannot flush %s", diskPath.c_str());
      fs::remove(tmp, ec);
      return false;
    }
  }
  fs::rename(tmp, target, ec);
  if (ec) {
    LOG_W("[Material] Cannot rename %s to %s: %s", tmp.c_str(), diskPath.c_str(), ec.message().c_str());
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}

std::string createMaterialFile(const std::string &folder, const std::string &name) {
  namespace fs = std::filesystem;
  const bool isAbs = !folder.empty() && fs::path(folder).is_absolute();
  const std::string folderDisk =
      isAbs ? folder : EngineConfig::resolveAsset(folder);
  const std::string diskPath = uniquePath(folderDisk, name, ".mat.json");
  if (!writeJsonFile(diskPath, defaultJson()))
    return {};
  if (isAbs)
    return diskPath;
  const std::string filename = fs::path(diskPath).filename().generic_string();
  std::string relFolder = PathUtils::normalizeSeparators(folder);
  while (!relFolder.empty() && relFolder.back() == '/')
    relFolder.pop_back();
  return relFolder.empty() ? filename : (relFolder + "/" + filename);
}

} // namespace MaterialFile
