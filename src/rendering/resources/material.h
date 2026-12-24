#pragma once
// PBR metallic-roughness material: base color (diffuse), metallic-roughness, occlusion, normal, emission and height
// textures.

#include "rendering/resources/alphaMode.h"
#include "rendering/resources/customShader.h"
#include "rendering/resources/decodedImage.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <glm/glm.hpp>
#include <map>
#include <string>

// A value a material gives a custom shader's parameter; a texture value also holds the loaded texture
struct ShaderParam {
  ShaderValue value;
  gpu::Texture texture;
};

class Material {
public:
  Material();

  static gpu::Texture createSolidColorTexture(const std::array<unsigned char, 3> &color);
  static gpu::Texture loadTexture(const std::filesystem::path &path, TextureKind kind = TextureKind::Color);
  // loadTexture in two steps: decoding is thread-safe, uploading is for the main thread.
  // Decoding also builds mipmaps and converts to BC1/BC3, or BC5 for normal maps (cached; see TextureProcessing);
  // TextureKind::Data (metallic-roughness, occlusion) stays uncompressed, so its channels keep their values.
  // Uploading returns at once; large textures finish over the next frames (TextureUploader).
  // An empty color image uploads as a 1x1 magenta texture, so missing textures stand out; an empty normal map
  // uploads as none.
  static DecodedImage decodeTexture(const std::filesystem::path &path, TextureKind kind = TextureKind::Color);
  static gpu::Texture uploadTexture(DecodedImage image);
  static bool hasAlphaTexture(const std::filesystem::path &path);
  // The textures a material has before one is set (gray diffuse, white for the others): they stand for "no texture"
  static bool isDefaultTexture(gpu::Texture texture);

  gpu::Texture getDiffuse() const;
  gpu::Texture getNormal() const;
  gpu::Texture getEmission() const;
  gpu::Texture getMetallicRoughness() const { return m_metallicRoughness; }
  gpu::Texture getOcclusion() const { return m_occlusion; }
  // Height map (none: flat): white is the surface, black heightScale below it, in texture coordinates; the standard
  // shader steps through it so the surface shows depth (parallax occlusion mapping)
  gpu::Texture getHeight() const { return m_height; }
  float getHeightScale() const { return m_heightScale; }
  static constexpr float kDefaultHeightScale = 0.02f;
  static constexpr float kMaxHeightScale = 0.2f;
  // Multiply the metallic-roughness texture's B and G (glTF); a plain material has no texture, so they are the values
  float getMetallic() const { return m_metallic; }
  float getRoughness() const { return m_roughness; }
  float getOcclusionStrength() const { return m_occlusionStrength; }
  // The surface it is drawn as (ResourceSystem::surfaceShader): 0 the standard one, else its own shader's
  uint32_t getSurface() const { return m_surface; }
  bool hasDiffuseTexture() const;
  glm::vec3 getDiffuseColor() const;
  glm::vec3 getEmissionColor() const;
  float getEmissionStrength() const;
  glm::vec4 getBaseColorFactor() const { return m_baseColorFactor; }
  // A custom shader that asks for blending (`#pragma blend`) makes the material blend, whatever its file said
  AlphaMode getAlphaMode() const { return m_shaderBlend ? AlphaMode::Blend : m_alphaMode; }
  // The alpha mode the model file gave, without a shader's blending
  AlphaMode getBaseAlphaMode() const { return m_alphaMode; }
  float getAlphaCutoff() const { return m_alphaCutoff; }
  bool isDoubleSided() const { return m_doubleSided; }
  bool isUnlit() const { return m_unlit; }
  bool screenReflections() const { return m_screenReflections; }
  float getRefraction() const { return m_refraction; }

  // Calls visit(texture) with every texture it draws with, defaults included
  template <typename Visit> void forEachTexture(Visit visit) const {
    for (gpu::Texture texture : {m_diffuse, m_metallicRoughness, m_occlusion, m_normal, m_emission, m_height})
      if (texture)
        visit(texture);
    for (const auto &[name, param] : m_shaderParams)
      if (param.texture)
        visit(param.texture);
  }

  // Every slot with `from` gets `to`, all else as it is
  void replaceTexture(gpu::Texture from, gpu::Texture to) {
    for (gpu::Texture *texture : {&m_diffuse, &m_metallicRoughness, &m_occlusion, &m_normal, &m_emission, &m_height})
      if (*texture == from)
        *texture = to;
  }
  void setDiffuseTexture(gpu::Texture texture);
  void setMetallicRoughnessTexture(gpu::Texture texture) { m_metallicRoughness = texture; }
  void setOcclusionTexture(gpu::Texture texture) { m_occlusion = texture; }
  void setHeightTexture(gpu::Texture texture) { m_height = texture; }
  void setHeightScale(float scale) {
    m_heightScale = std::isfinite(scale) ? std::clamp(scale, 0.0f, kMaxHeightScale) : kDefaultHeightScale;
  }
  void setNormalTexture(gpu::Texture texture);
  void setEmissionTexture(gpu::Texture texture);

  void setMetallic(float metallic) { m_metallic = metallic; }
  void setRoughness(float roughness) { m_roughness = roughness; }
  void setOcclusionStrength(float strength) { m_occlusionStrength = strength; }
  void setSurface(uint32_t surface) { m_surface = surface; }
  void setDiffuseColor(const glm::vec3 &color);
  void setHasDiffuseTexture(bool value);
  void setEmissionColor(const glm::vec3 &color);
  void setEmissionStrength(float strength);
  void setBaseColorFactor(const glm::vec4 &factor) { m_baseColorFactor = factor; }
  void setAlphaMode(AlphaMode mode) { m_alphaMode = mode; }
  void setAlphaCutoff(float cutoff) { m_alphaCutoff = cutoff; }
  void setDoubleSided(bool doubleSided) { m_doubleSided = doubleSided; }
  void setUnlit(bool unlit) { m_unlit = unlit; }
  void setScreenReflections(bool enabled) { m_screenReflections = enabled; }
  void setRefraction(float refraction) {
    m_refraction = std::isfinite(refraction) ? std::clamp(refraction, 0.0f, 1.0f) : 0.0f;
  }

  // The material file (assets/materials/*.mat.json) this material is, or was copied from when one entity changed it
  // (see ResourceSystem::loadMaterialFile); "" for a material from a model file. Copies keep it.
  const std::string &getSourceFile() const { return m_sourceFile; }
  void setSourceFile(std::string path) { m_sourceFile = std::move(path); }

  // Custom surface shader (see customShader.h): the asset path of its file ("" for the standard one) and the values for
  // its parameters. Set through ResourceSystem::setMaterialShader and setMaterialShaderParam, which keep the surface in
  // step: the standard one while the file does not compile.
  const std::string &getShaderPath() const { return m_shaderPath; }
  void setShaderPath(std::string path) { m_shaderPath = std::move(path); }
  void setShaderBlend(bool blend) { m_shaderBlend = blend; }
  const std::map<std::string, ShaderParam> &getShaderParams() const { return m_shaderParams; }
  std::map<std::string, ShaderParam> &shaderParams() { return m_shaderParams; }

private:
  static DecodedImage decodeTextureFile(const std::filesystem::path &path, TextureKind kind);

  gpu::Texture m_diffuse;
  gpu::Texture m_metallicRoughness; // G = roughness, B = metallic (glTF)
  gpu::Texture m_occlusion;         // R = ambient occlusion (glTF; an ORM texture can be both)
  gpu::Texture m_normal;
  gpu::Texture m_emission;
  gpu::Texture m_height;
  float m_heightScale = kDefaultHeightScale;
  float m_metallic = 0.0f;
  float m_roughness = 0.5f;
  float m_occlusionStrength = 1.0f;
  uint32_t m_surface = 0;
  bool m_hasDiffuseTexture = false;
  glm::vec3 m_diffuseColor{0.8f};
  glm::vec3 m_emissionColor{0.0f};
  float m_emissionStrength = 0.0f;
  glm::vec4 m_baseColorFactor{1.0f};
  AlphaMode m_alphaMode = AlphaMode::Opaque;
  float m_alphaCutoff = 0.5f;
  bool m_doubleSided = false;
  bool m_unlit = false;
  bool m_screenReflections = true;
  float m_refraction = 0.0f;
  std::string m_shaderPath;
  std::string m_sourceFile;
  bool m_shaderBlend = false;
  std::map<std::string, ShaderParam> m_shaderParams;
};
