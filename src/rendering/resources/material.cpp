
// Material class implementation with texture loading and solid-color texture generation.

#include "rendering/resources/material.h"
#include "foundation/config.h"
#include "foundation/fileCache.h"
#include "foundation/guarded.h"
#include "foundation/logger.h"
#include "gpu/gpu.h"
#include "rendering/resources/textureProcessing.h"
#include "rendering/resources/textureUploader.h"
#include <memory>
#include <stb_image/stb_image.h>

static const std::vector<std::string> kSupportedExtensions = {".png", ".jpg", ".jpeg", ".bmp", ".tga"};

namespace {
struct DefaultTextures {
  gpu::Texture diffuse, white, emission;
};

// Created once and shared by every material; each Material used to create three new 1x1 textures
const DefaultTextures &defaultTextures() {
  static const DefaultTextures textures{Material::createSolidColorTexture({128, 128, 128}),
                                        Material::createSolidColorTexture({255, 255, 255}),
                                        Material::createSolidColorTexture({255, 255, 255})};
  return textures;
}
} // namespace

Material::Material() {
  const DefaultTextures &defaults = defaultTextures();
  m_diffuse = defaults.diffuse;
  m_metallicRoughness = defaults.white; // factors alone decide
  m_occlusion = defaults.white;
  m_normal = {}; // no normal map
  m_emission = defaults.emission;
  m_hasDiffuseTexture = false;
  m_diffuseColor = glm::vec3(0.8f);
}

bool Material::isDefaultTexture(gpu::Texture texture) {
  const DefaultTextures &defaults = defaultTextures();
  return texture == defaults.diffuse || texture == defaults.white || texture == defaults.emission;
}

gpu::Texture Material::getDiffuse() const { return m_diffuse; }
gpu::Texture Material::getNormal() const { return m_normal; }
gpu::Texture Material::getEmission() const { return m_emission; }
bool Material::hasDiffuseTexture() const { return m_hasDiffuseTexture; }
glm::vec3 Material::getDiffuseColor() const { return m_diffuseColor; }

void Material::setDiffuseTexture(gpu::Texture texture) {
  m_diffuse = texture;
  m_hasDiffuseTexture = true;
}
void Material::setNormalTexture(gpu::Texture texture) { m_normal = texture; }
void Material::setEmissionTexture(gpu::Texture texture) { m_emission = texture; }

void Material::setDiffuseColor(const glm::vec3 &color) { m_diffuseColor = color; }
void Material::setHasDiffuseTexture(bool value) { m_hasDiffuseTexture = value; }

glm::vec3 Material::getEmissionColor() const { return m_emissionColor; }
float Material::getEmissionStrength() const { return m_emissionStrength; }
void Material::setEmissionColor(const glm::vec3 &color) { m_emissionColor = color; }
void Material::setEmissionStrength(float strength) { m_emissionStrength = strength; }

gpu::Texture Material::createSolidColorTexture(const std::array<unsigned char, 3> &color) {
  gpu::TextureDesc desc;
  desc.name = "solid color";
  const gpu::Texture texture = gpu::createTexture(desc);
  const uint8_t rgba[4] = {color[0], color[1], color[2], 255};
  gpu::upload(texture, rgba, sizeof(rgba));
  return texture;
}

namespace {
// The requested file if it exists; otherwise the same name with another supported extension
std::string findTextureFile(const std::string &normalized) {
  if (PathUtils::isFile(normalized))
    return normalized;

  std::string basePath = std::string(PathUtils::stripExtension(normalized));
  if (basePath.empty())
    return {};
  for (const auto &ext : kSupportedExtensions) {
    std::string candidate = basePath + ext;
    if (PathUtils::exists(candidate)) {
      LOG_W("[Material] %s not found, using %s", normalized.c_str(), candidate.c_str());
      return candidate;
    }
  }
  return {};
}
} // namespace

gpu::Texture Material::loadTexture(const std::filesystem::path &path, TextureKind kind) {
  return uploadTexture(decodeTexture(path, kind));
}

namespace {
DecodedImage decodeFile(const std::string &foundPath, TextureKind kind) {
  DecodedImage image;

  // Every image is stored bottom row first (the engine's convention). Set per call and per thread: the flag is
  // otherwise global, and other loaders decode images too.
  stbi_set_flip_vertically_on_load_thread(1);

  // Grayscale color images are expanded: uploading 1 or 2 channels as RGB read past each row. Normal maps keep a
  // grayscale source as one channel, so TextureProcessing can tell a height map from a normal map. Data textures
  // (occlusion, metallic-roughness) are always RGB: the shader reads R, G and B whatever the file had.
  int width = 0, height = 0, sourceChannels = 0;
  stbi_info(foundPath.c_str(), &width, &height, &sourceChannels);
  int wanted = (sourceChannels == 2 || sourceChannels == 4) ? 4 : 3;
  if (kind == TextureKind::Normal)
    wanted = sourceChannels < 3 ? 1 : 3;
  else if (kind == TextureKind::Data)
    wanted = 3;

  int channels = 0;
  const std::unique_ptr<stbi_uc, void (*)(void *)> data(
      stbi_load(foundPath.c_str(), &width, &height, &channels, wanted), stbi_image_free);
  if (!data) {
    LOG_E("[Material] Failed to load %s: %s", foundPath.c_str(), stbi_failure_reason());
    return image;
  }

  image.width = width;
  image.height = height;
  image.channels = wanted;
  image.pixels.assign(data.get(), data.get() + static_cast<size_t>(width) * height * wanted);
  return image;
}
} // namespace

DecodedImage Material::decodeTexture(const std::filesystem::path &path, TextureKind kind) {
  DecodedImage missing;
  missing.kind = kind;
  return Guarded::read("the texture " + path.string(), [&] { return decodeTextureFile(path, kind); }, missing);
}

DecodedImage Material::decodeTextureFile(const std::filesystem::path &path, TextureKind kind) {
  std::string normalized = PathUtils::normalizeSeparators(path.string());
  std::string foundPath = findTextureFile(normalized);
  if (foundPath.empty()) {
    if (!PathUtils::stripExtension(normalized).empty())
      LOG_W("[Material] File not found: %s", normalized.c_str());
    DecodedImage missing;
    missing.kind = kind;
    return missing;
  }
  return TextureProcessing::load(FileCache::canonicalKey(foundPath), foundPath, kind,
                                 [&] { return decodeFile(foundPath, kind); });
}

gpu::Texture Material::uploadTexture(DecodedImage image) {
  // A missing color texture shows as magenta so it stands out; a missing normal map is simply no normal map
  if (image.empty() && image.kind == TextureKind::Normal)
    return {};
  return TextureUploader::upload(std::move(image));
}

bool Material::hasAlphaTexture(const std::filesystem::path &path) {
  std::string found = findTextureFile(PathUtils::normalizeSeparators(path.string()));
  int width = 0;
  int height = 0;
  int channels = 0;
  return !found.empty() && stbi_info(found.c_str(), &width, &height, &channels) && channels == 4;
}
