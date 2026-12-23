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
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <map>
#include <string>

// A value a material gives a custom shader's uniform; a texture value also holds the loaded texture
struct ShaderParam {
  ShaderValue value;
  GLuint texture = 0;
};

class Material {
public:
  Material();

  static GLuint createSolidColorTexture(const std::array<unsigned char, 3> &color);
  static GLuint loadTexture(const std::filesystem::path &path, TextureKind kind = TextureKind::Color);
  // loadTexture in two steps: decoding is thread-safe, uploading needs the GL context (main thread).
  // Decoding also builds mipmaps and converts to BC1/BC3, or BC5 for normal maps (cached; see TextureProcessing);
  // TextureKind::Data (metallic-roughness, occlusion) stays uncompressed, so its channels keep their values.
  // Uploading returns at once; large textures finish over the next frames (TextureUploader).
  // An empty color image uploads as a 1x1 magenta texture, so missing textures stand out; an empty normal map
  // uploads as nothing (0).
  static DecodedImage decodeTexture(const std::filesystem::path &path, TextureKind kind = TextureKind::Color);
  static GLuint uploadTexture(DecodedImage image);
  static bool hasAlphaTexture(const std::filesystem::path &path);
  // The textures a material has before one is set (gray diffuse, white metallic-roughness and occlusion, black
  // emission): they stand for "no texture"
  static bool isDefaultTexture(GLuint texture);

  GLuint getDiffuse() const;
  GLuint getNormal() const;
  GLuint getEmission() const;
  GLuint getMetallicRoughness() const { return m_metallicRoughness; }
  GLuint getOcclusion() const { return m_occlusion; }
  // Height map (0 for none): white is the surface, black heightScale below it, in texture coordinates; the standard
  // shader steps through it so the surface shows depth (parallax occlusion mapping)
  GLuint getHeight() const { return m_height; }
  float getHeightScale() const { return m_heightScale; }
  static constexpr float kDefaultHeightScale = 0.02f;
  static constexpr float kMaxHeightScale = 0.2f;
  // Multiply the metallic-roughness texture's B and G (glTF); a plain material has no texture, so they are the values
  float getMetallic() const { return m_metallic; }
  float getRoughness() const { return m_roughness; }
  float getOcclusionStrength() const { return m_occlusionStrength; }
  uint32_t getShaderHandle() const;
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
    for (GLuint texture : {m_diffuse, m_metallicRoughness, m_occlusion, m_normal, m_emission, m_height})
      if (texture != 0)
        visit(texture);
    for (const auto &[name, param] : m_shaderParams)
      if (param.texture != 0)
        visit(param.texture);
  }

  void setDiffuseTexture(GLuint texture);
  void setMetallicRoughnessTexture(GLuint texture) { m_metallicRoughness = texture; }
  void setOcclusionTexture(GLuint texture) { m_occlusion = texture; }
  void setHeightTexture(GLuint texture) { m_height = texture; }
  void setHeightScale(float scale) {
    m_heightScale = std::isfinite(scale) ? std::clamp(scale, 0.0f, kMaxHeightScale) : kDefaultHeightScale;
  }
  void setNormalTexture(GLuint texture);
  void setEmissionTexture(GLuint texture);

  void setMetallic(float metallic) { m_metallic = metallic; }
  void setRoughness(float roughness) { m_roughness = roughness; }
  void setOcclusionStrength(float strength) { m_occlusionStrength = strength; }
  void setShaderHandle(uint32_t handle);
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

  // Custom surface shader (see customShader.h): the asset path of its file ("" for the standard shader; the shader
  // handle then runs it, or the standard shader when the file did not compile) and the values for its uniforms.
  // Set through ResourceSystem::setMaterialShader and setMaterialShaderParam, which keep the handle in step.
  // The material file (assets/materials/*.mat.json) this material is, or was copied from when one entity changed it
  // (see ResourceSystem::loadMaterialFile); "" for a material from a model file. Copies keep it.
  const std::string &getSourceFile() const { return m_sourceFile; }
  void setSourceFile(std::string path) { m_sourceFile = std::move(path); }

  const std::string &getShaderPath() const { return m_shaderPath; }
  void setShaderPath(std::string path) { m_shaderPath = std::move(path); }
  void setShaderBlend(bool blend) { m_shaderBlend = blend; }
  const std::map<std::string, ShaderParam> &getShaderParams() const { return m_shaderParams; }
  std::map<std::string, ShaderParam> &shaderParams() { return m_shaderParams; }

private:
  GLuint m_diffuse = 0;
  GLuint m_metallicRoughness = 0; // G = roughness, B = metallic (glTF)
  GLuint m_occlusion = 0;         // R = ambient occlusion (glTF; an ORM texture can be both)
  GLuint m_normal = 0;
  GLuint m_emission = 0;
  GLuint m_height = 0;
  float m_heightScale = kDefaultHeightScale;
  float m_metallic = 0.0f;
  float m_roughness = 0.5f;
  float m_occlusionStrength = 1.0f;
  uint32_t m_shaderHandle = 0;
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
