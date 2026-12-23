#pragma once
// What the files of the render system share: which draws a model has, what the camera sees, the texture units.

#include "components/hidden.h"
#include "components/model.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/shader.h"
#include "systems/render/resourceSystem.h"
#include <cstdint>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <string>

struct TransparentDraw {
  Entity entity;
  uint32_t indexStart;
  uint32_t indexCount;
  uint32_t materialHandle;
  float distance;
  float opacity;
  uint32_t shaderHandle;
};

// While it lives, draws reach the driver but no pixel
struct NothingDrawn {
  GLboolean enabled = glIsEnabled(GL_SCISSOR_TEST);
  GLint box[4] = {};
  NothingDrawn() {
    glGetIntegerv(GL_SCISSOR_BOX, box);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 0, 0);
  }
  ~NothingDrawn() {
    glScissor(box[0], box[1], box[2], box[3]);
    if (!enabled)
      glDisable(GL_SCISSOR_TEST);
  }
  NothingDrawn(const NothingDrawn &) = delete;
  NothingDrawn &operator=(const NothingDrawn &) = delete;
};

// Calls fn(indexStart, indexCount, materialHandle) for each run of parts that are contiguous in the index buffer and
// currently use the same material, among the parts whose material handle passes `include`. Parts sharing a material
// are laid out together, so this is usually one draw per material; a part given a material of its own just becomes
// its own run. With `singlePartIncluded`, a single-part mesh skips `include` (it saves a material lookup per entity
// when the caller knows the answer). The ranges are those of the level of detail `level`, whose parts are laid out in
// the same order as the original's.
template <typename Include, typename Fn>
void forEachDrawRange(const Mesh &mesh, const Model &model, int level, bool singlePartIncluded, Include &&include,
                      Fn &&fn) {
  const auto &submeshes = mesh.getSubmeshes();
  auto materialOf = [&](uint32_t part) {
    return part < model.materialHandles.size() ? model.materialHandles[part] : 0;
  };

  if (submeshes.size() == 1) {
    const IndexRange range = mesh.partRange(0, level);
    if (model.isPartVisible(0) && (singlePartIncluded || include(materialOf(0))) && range.count > 0)
      fn(range.start, range.count, materialOf(0));
    return;
  }

  bool open = false;
  uint32_t start = 0, end = 0, material = 0;

  for (uint32_t index : mesh.getDrawOrder()) {
    const IndexRange part = mesh.partRange(index, level);
    if (part.count == 0)
      continue; // nothing left of it at this level; its neighbors stay contiguous
    const uint32_t partMaterial = materialOf(index);
    if (!model.isPartVisible(index) || !include(partMaterial)) {
      if (open)
        fn(start, end - start, material);
      open = false;
      continue;
    }

    if (open && part.start == end && partMaterial == material) {
      end += part.count;
      continue;
    }
    if (open)
      fn(start, end - start, material);
    open = true;
    start = part.start;
    end = part.start + part.count;
    material = partMaterial;
  }
  if (open)
    fn(start, end - start, material);
}

// Entities without a Transform or marked Hidden are never drawn.
inline bool isHidden(ComponentManager &componentManager, Entity entity) {
  return componentManager.has<Hidden>(entity) || !componentManager.has<Transform>(entity);
}

// Frustum planes (ax + by + cz + d >= 0 inside), extracted from a view-projection matrix
struct Frustum {
  glm::vec4 planes[6];

  explicit Frustum(const glm::mat4 &viewProjection) {
    const glm::mat4 m = glm::transpose(viewProjection);
    planes[0] = m[3] + m[0];
    planes[1] = m[3] - m[0];
    planes[2] = m[3] + m[1];
    planes[3] = m[3] - m[1];
    planes[4] = m[3] + m[2];
    planes[5] = m[3] - m[2];
    for (auto &plane : planes)
      plane /= glm::length(glm::vec3(plane));
  }

  bool intersectsSphere(const glm::vec3 &center, float radius) const {
    for (const auto &plane : planes)
      if (glm::dot(glm::vec3(plane), center) + plane.w < -radius)
        return false;
    return true;
  }
};

// The largest scale along any axis: rotation keeps a bounding sphere's radius, scale stretches it by this much
inline float maxScaleOf(const glm::mat4 &modelMatrix) {
  return glm::sqrt(glm::max(glm::max(glm::dot(glm::vec3(modelMatrix[0]), glm::vec3(modelMatrix[0])),
                                     glm::dot(glm::vec3(modelMatrix[1]), glm::vec3(modelMatrix[1]))),
                            glm::dot(glm::vec3(modelMatrix[2]), glm::vec3(modelMatrix[2]))));
}

// Mesh bounds moved to world space
inline bool isMeshVisible(const Frustum &frustum, const Mesh &mesh, const glm::mat4 &modelMatrix) {
  const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
  return frustum.intersectsSphere(center, mesh.getBoundsRadius() * maxScaleOf(modelMatrix));
}

inline glm::mat3 calculateNormalMatrix(const glm::mat4 &modelMatrix) {
  return glm::transpose(glm::inverse(glm::mat3(modelMatrix)));
}

// Uniform names for each sun shadow cascade, built once
struct CascadeUniforms {
  std::string matrix, split, texel;
};
inline const CascadeUniforms kCascadeUniforms[4] = {
    {"cascadeMatrices[0]", "cascadeSplits[0]", "cascadeTexels[0]"},
    {"cascadeMatrices[1]", "cascadeSplits[1]", "cascadeTexels[1]"},
    {"cascadeMatrices[2]", "cascadeSplits[2]", "cascadeTexels[2]"},
    {"cascadeMatrices[3]", "cascadeSplits[3]", "cascadeTexels[3]"},
};
static_assert(EngineConfig::SHADOW_CASCADES >= 1 && EngineConfig::SHADOW_CASCADES <= 4,
              "the shader's cascade arrays hold 4");

// Texture units 0-3 hold material textures and 4 the directional shadow map; the point shadows' cube map array
// (one cube per slot) follows
inline constexpr int kPointShadowUnit = 5;
// The ambient occlusion texture takes unit 15 and screen-space reflections take unit 14 (the last two of the 16 units
// a fragment shader is guaranteed on OpenGL 4.1)
inline constexpr int kSsrUnit = 14;
inline constexpr int kAmbientOcclusionUnit = 15;
// With TAA, which smooths what is too fine for the pixels, the textures are read this much sharper (in mip levels)
inline constexpr float kTaaTextureBias = -0.5f;
// The material's occlusion map takes the unit after the point shadows (0 to 4: diffuse, metallic-roughness, emission,
// normal, the sun's shadow map)
inline constexpr int kOcclusionUnit = kPointShadowUnit + 1;
// Then the baked light probes, the cube map array of the sky's lighting and the cubemaps, and the BRDF table
inline constexpr int kLightVolumeUnit =
    kOcclusionUnit + 1; // the baked light probes (the sky's reflections share the cubemaps')
inline constexpr int kProbeUnit = kLightVolumeUnit + 1;
inline constexpr int kBrdfUnit = kProbeUnit + 1;
// Custom shaders' texture parameters take the units after those, up to SSR's (units 10..13: 4 textures)
inline constexpr int kFirstCustomTextureUnit = kBrdfUnit + 1;
// The lightmaps, after the joint buffer's: a unit past 15 is as good as any, as long as no shader uses more than 16
inline constexpr int kLightmapUnit = 17;
// A material's height map, after the joint buffers (16 and 18); bound only for materials that have one
inline constexpr int kHeightUnit = 19;
inline constexpr int kMaxCustomTextures = kSsrUnit - kFirstCustomTextureUnit;

// The values a material gives its custom shader's uniforms; the ones it did not set get the file's defaults, since
// the program keeps whatever the last material put there
inline void applyShaderParams(const Shader &shader, const Material &material, const CustomShader &custom,
                              GLuint whiteTexture) {
  int unit = kFirstCustomTextureUnit;
  for (const ShaderParamDecl &decl : custom.code.params) {
    const auto found = material.getShaderParams().find(decl.name);
    const ShaderParam *param = found == material.getShaderParams().end() ? nullptr : &found->second;
    const glm::vec4 value = param ? shaderValueAsVec4(param->value) : decl.defaultValue;
    switch (decl.type) {
    case ShaderParamType::Float:
      shader.setFloat(decl.name, value.x);
      break;
    case ShaderParamType::Vec2:
      shader.setVec2(decl.name, glm::vec2(value));
      break;
    case ShaderParamType::Vec3:
      shader.setVec3(decl.name, glm::vec3(value));
      break;
    case ShaderParamType::Vec4:
      shader.setVec4(decl.name, value);
      break;
    case ShaderParamType::Texture:
      if (unit < kFirstCustomTextureUnit + kMaxCustomTextures)
        shader.setTex(decl.name, param && param->texture ? param->texture : whiteTexture, unit++, GL_TEXTURE_2D, false);
      break;
    }
  }
}

// Cube faces in GL order (+X, -X, +Y, -Y, +Z, -Z): where each looks and which way is up, as cube maps expect
inline const glm::vec3 kCubeFaceDirections[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
inline const glm::vec3 kCubeFaceUps[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
inline constexpr float kPointShadowNear = 0.05f;

inline constexpr float kSoftOpacityEnter = 0.95f;
inline constexpr float kSoftOpacityExit = 0.90f;
