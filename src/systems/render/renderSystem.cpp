#include "systems/render/renderSystem.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/skybox.h"
#include "components/terrain.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "foundation/sortKey.h"
#include "rendering/lightBaker.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/textureUploader.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneSky.h"
#include "systems/render/trailSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <iterator>
#include <string>
#include <tuple>
#include <unordered_set>

namespace {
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
bool isHidden(ComponentManager &componentManager, Entity entity) {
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
float maxScaleOf(const glm::mat4 &modelMatrix) {
  return glm::sqrt(glm::max(glm::max(glm::dot(glm::vec3(modelMatrix[0]), glm::vec3(modelMatrix[0])),
                                     glm::dot(glm::vec3(modelMatrix[1]), glm::vec3(modelMatrix[1]))),
                            glm::dot(glm::vec3(modelMatrix[2]), glm::vec3(modelMatrix[2]))));
}

// Mesh bounds moved to world space
bool isMeshVisible(const Frustum &frustum, const Mesh &mesh, const glm::mat4 &modelMatrix) {
  const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
  return frustum.intersectsSphere(center, mesh.getBoundsRadius() * maxScaleOf(modelMatrix));
}

glm::mat3 calculateNormalMatrix(const glm::mat4 &modelMatrix) {
  return glm::transpose(glm::inverse(glm::mat3(modelMatrix)));
}

// Uniform names for each sun shadow cascade, built once
struct CascadeUniforms {
  std::string matrix, split, texel;
};
const CascadeUniforms kCascadeUniforms[4] = {
    {"cascadeMatrices[0]", "cascadeSplits[0]", "cascadeTexels[0]"},
    {"cascadeMatrices[1]", "cascadeSplits[1]", "cascadeTexels[1]"},
    {"cascadeMatrices[2]", "cascadeSplits[2]", "cascadeTexels[2]"},
    {"cascadeMatrices[3]", "cascadeSplits[3]", "cascadeTexels[3]"},
};
static_assert(EngineConfig::SHADOW_CASCADES >= 1 && EngineConfig::SHADOW_CASCADES <= 4,
              "the shader's cascade arrays hold 4");

// Texture units 0-3 hold material textures and 4 the directional shadow map; the point shadows' cube map array
// (one cube per slot) follows
constexpr int kPointShadowUnit = 5;
// The ambient occlusion texture takes unit 15 and screen-space reflections take unit 14 (the last two of the 16 units
// a fragment shader is guaranteed on OpenGL 4.1)
constexpr int kSsrUnit = 14;
constexpr int kAmbientOcclusionUnit = 15;
// With TAA, which smooths what is too fine for the pixels, the textures are read this much sharper (in mip levels)
constexpr float kTaaTextureBias = -0.5f;
// The material's occlusion map takes the unit after the point shadows (0 to 4: diffuse, metallic-roughness, emission,
// normal, the sun's shadow map)
constexpr int kOcclusionUnit = kPointShadowUnit + 1;
// Then the baked light probes, the cube map array of the sky's lighting and the cubemaps, and the BRDF table
constexpr int kLightVolumeUnit =
    kOcclusionUnit + 1; // the baked light probes (the sky's reflections share the cubemaps')
constexpr int kProbeUnit = kLightVolumeUnit + 1;
constexpr int kBrdfUnit = kProbeUnit + 1;
// Custom shaders' texture parameters take the units after those, up to SSR's (units 10..13: 4 textures)
constexpr int kFirstCustomTextureUnit = kBrdfUnit + 1;
// The lightmaps, after the joint buffer's: a unit past 15 is as good as any, as long as no shader uses more than 16
constexpr int kLightmapUnit = 17;
// A material's height map, after the joint buffers (16 and 18); bound only for materials that have one
constexpr int kHeightUnit = 19;
constexpr int kMaxCustomTextures = kSsrUnit - kFirstCustomTextureUnit;

// The values a material gives its custom shader's uniforms; the ones it did not set get the file's defaults, since
// the program keeps whatever the last material put there
void applyShaderParams(const Shader &shader, const Material &material, const CustomShader &custom,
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
const glm::vec3 kCubeFaceDirections[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const glm::vec3 kCubeFaceUps[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
constexpr float kPointShadowNear = 0.05f;

constexpr float kSoftOpacityEnter = 0.95f;
constexpr float kSoftOpacityExit = 0.90f;
} // namespace

void RenderSystem::setShadowShaderHandle(uint32_t handle) { m_shadowShaderHandle = handle; }

template <typename SameRun, typename DrawRun> void RenderSystem::drawInstanceRuns(SameRun sameRun, DrawRun drawRun) {
  auto byKey = [](const InstanceItem &a, const InstanceItem &b) {
    return std::tie(a.meshHandle, a.indexStart, a.indexCount, a.materialHandle, a.probes) <
           std::tie(b.meshHandle, b.indexStart, b.indexCount, b.materialHandle, b.probes);
  };
  std::stable_sort(m_instanceItems.begin(), m_instanceItems.end(), byKey);

  for (size_t start = 0; start < m_instanceItems.size();) {
    size_t end = start + 1;
    while (end < m_instanceItems.size() && sameRun(m_instanceItems[start], m_instanceItems[end]))
      ++end;

    m_instanceData.clear();
    for (size_t i = start; i < end; ++i)
      m_instanceData.push_back(m_instanceItems[i].instance);

    const int count = static_cast<int>(end - start);
    m_renderer.uploadInstances(m_instanceData.data(), count);
    drawRun(m_instanceItems[start], count);
    start = end;
  }
}

void RenderSystem::markBatchesDirty() { m_batchesDirty = true; }

void RenderSystem::gatherShadowCasters(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                       TransformSystem &transformSystem) {
  if (m_shadowCastersGathered)
    return;
  m_shadowCastersGathered = true;
  m_shadowCasters.clear();
  m_customShadowCasters.clear();
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (isHidden(componentManager, entity) || leftOut(model))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(componentManager.get<Transform>(entity));
    // An impostor's shadow is its mesh's, as detailed as the mesh would be: one that changed as it becomes one shows
    const int level = drawLevel(model, mesh);
    // Parts with a custom shader are drawn through its shadow variant, so its vertex() movement and its discards
    // show in the shadow. A part that says `#pragma noshadow` casts none (when all of a model's parts do, the whole
    // model); one whose variant did not compile casts the shadow of its original geometry. Models with hidden parts
    // also split into their visible ranges here so hidden parts cast no shadow.
    const bool hasHidden = model.hasHiddenParts();
    if ((resourceSystem.hasCustomShaders() && !model.materialHandles.empty()) || hasHidden) {
      auto customOf = [&](uint32_t material) -> const CustomShader * {
        if (!resourceSystem.hasCustomShaders() || material == 0)
          return nullptr;
        return resourceSystem.customShaderForHandle(resourceSystem.getMaterial(material).getShaderHandle());
      };
      const bool anyCustom = std::any_of(model.materialHandles.begin(), model.materialHandles.end(),
                                         [&](uint32_t material) { return customOf(material) != nullptr; });
      if (anyCustom || hasHidden) {
        CustomShadowCaster caster{model.meshHandle,
                                  modelMatrix,
                                  glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f)),
                                  mesh.getBoundsRadius() * maxScaleOf(modelMatrix),
                                  mesh.isSkinned() && m_animation ? m_animation->getJointMatrices(entity) : nullptr,
                                  jointOffsetOf(entity),
                                  level,
                                  {},
                                  {}};
        auto isPlain = [&](uint32_t material) {
          const CustomShader *custom = customOf(material);
          return !custom || (custom->code.castsShadow && custom->shadowHandle == 0);
        };
        auto isCustom = [&](uint32_t material) {
          const CustomShader *custom = customOf(material);
          return custom && custom->code.castsShadow && custom->shadowHandle != 0;
        };
        forEachDrawRange(mesh, model, level, false, isPlain, [&](uint32_t start, uint32_t count, uint32_t material) {
          caster.plain.push_back({start, count, material, nullptr});
        });
        forEachDrawRange(mesh, model, level, false, isCustom, [&](uint32_t start, uint32_t count, uint32_t material) {
          caster.custom.push_back({start, count, material, customOf(material)});
        });
        if (!caster.plain.empty() || !caster.custom.empty())
          m_customShadowCasters.push_back(std::move(caster));
        return;
      }
    }
    m_shadowCasters.push_back({model.meshHandle, modelMatrix,
                               glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f)),
                               mesh.getBoundsRadius() * maxScaleOf(modelMatrix),
                               mesh.isSkinned() && m_animation ? m_animation->getJointMatrices(entity) : nullptr,
                               jointOffsetOf(entity), level});
  });
  // Sorted once, so every pass finds the instances of a mesh at a level next to each other
  std::sort(m_shadowCasters.begin(), m_shadowCasters.end(), [](const ShadowCaster &a, const ShadowCaster &b) {
    return std::tie(a.meshHandle, a.level) < std::tie(b.meshHandle, b.level);
  });
}

void RenderSystem::drawShadowCasters(Shader &depthShader, const glm::mat4 &viewProjection,
                                     ResourceSystem &resourceSystem) {
  const Frustum frustum(viewProjection);
  depthShader.setMat4("lightSpaceMatrix", viewProjection);
  const bool instanced = depthShader.supportsInstancing();
  depthShader.setInt("useInstancing", instanced ? 1 : 0);

  // Instances of one mesh at one level of detail go out together, skinned ones too (each with where its joints
  // start); the list is sorted by mesh and level
  uint32_t runMesh = 0;
  int runLevel = 0;
  m_instanceData.clear();
  auto flush = [&] {
    if (m_instanceData.empty())
      return;
    const Mesh &mesh = resourceSystem.getMesh(runMesh);
    const IndexRange range = mesh.lodRange(runLevel);
    m_renderer.uploadInstances(m_instanceData.data(), static_cast<int>(m_instanceData.size()));
    m_renderer.drawIndexRangeInstanced(mesh, range.start, range.count, static_cast<int>(m_instanceData.size()));
    m_instanceData.clear();
  };

  for (const ShadowCaster &caster : m_shadowCasters) {
    if (!frustum.intersectsSphere(caster.center, caster.radius))
      continue;
    if (!instanced) {
      depthShader.setInt("jointOffset", caster.jointOffset);
      depthShader.setMat4("model", caster.model);
      const Mesh &mesh = resourceSystem.getMesh(caster.meshHandle);
      const IndexRange range = mesh.lodRange(caster.level);
      m_renderer.drawIndexRange(mesh, range.start, range.count);
      continue;
    }
    if (caster.meshHandle != runMesh || caster.level != runLevel)
      flush();
    runMesh = caster.meshHandle;
    runLevel = caster.level;
    m_instanceData.push_back({caster.model, {}, caster.jointOffset});
  }
  flush();
  if (!m_customShadowCasters.empty())
    drawCustomShadowCasters(depthShader, viewProjection, resourceSystem);
}

void RenderSystem::drawTerrainShadows(Shader &depthShader, const glm::mat4 &viewProjection, const glm::vec3 &eye,
                                      ComponentManager &componentManager, ResourceSystem &resourceSystem) {
  if (m_terrains.empty() || !m_terrainShadowShader)
    return;
  Shader &shader = resourceSystem.getShader(m_terrainShadowShader);
  shader.use();
  shader.setMat4("view", viewProjection);
  shader.setMat4("projection", glm::mat4(1.0f));
  const Frustum frustum(viewProjection);
  m_terrains.draw(shader, m_renderer, componentManager, {eye, frustum.planes, terrainDetail()}, true);
  depthShader.use();
}

// Models with custom-shader parts, one at a time (the shadow variant moves vertices from per-draw uniforms)
void RenderSystem::drawCustomShadowCasters(Shader &depthShader, const glm::mat4 &viewProjection,
                                           ResourceSystem &resourceSystem) {
  const Frustum frustum(viewProjection);
  auto setPose = [&](Shader &shader, const CustomShadowCaster &caster) {
    shader.setInt("useInstancing", 0);
    shader.setMat4("model", caster.model);
    shader.setInt("jointOffset", caster.jointOffset);
  };

  // The standard depth shader first, for the parts without a shadow shader of their own
  const bool instanced = depthShader.supportsInstancing();
  for (const CustomShadowCaster &caster : m_customShadowCasters) {
    if (caster.plain.empty() || !frustum.intersectsSphere(caster.center, caster.radius))
      continue;
    setPose(depthShader, caster);
    for (const ShadowRange &range : caster.plain)
      m_renderer.drawIndexRange(resourceSystem.getMesh(caster.meshHandle), range.indexStart, range.indexCount);
  }
  depthShader.setInt("useInstancing", instanced ? 1 : 0);

  // Then each shadow variant, with the values of the part it draws
  bool usedCustom = false;
  uint32_t boundShader = 0;
  for (const CustomShadowCaster &caster : m_customShadowCasters) {
    if (caster.custom.empty() || !frustum.intersectsSphere(caster.center, caster.radius))
      continue;
    const glm::mat3 normalMatrix = calculateNormalMatrix(caster.model);
    for (const ShadowRange &range : caster.custom) {
      Shader &shader = resourceSystem.getShader(range.shader->shadowHandle);
      if (range.shader->shadowHandle != boundShader) {
        shader.use();
        boundShader = range.shader->shadowHandle;
        shader.setMat4("lightSpaceMatrix", viewProjection);
        shader.setFloat("time", m_shaderTime);
        shader.setVec3("viewPos", m_shadowViewPos);
      }
      usedCustom = true;
      setPose(shader, caster);
      shader.setMat3("normalMatrix", normalMatrix);
      applyShaderParams(shader, resourceSystem.getMaterial(range.material), *range.shader,
                        resourceSystem.getMaterial(0).getEmission());
      m_renderer.drawIndexRange(resourceSystem.getMesh(caster.meshHandle), range.indexStart, range.indexCount);
    }
  }
  if (usedCustom)
    depthShader.use(); // the caller goes on drawing with it (the next cascade or face)
}

glm::vec3 RenderSystem::areaSunDirection(const glm::vec3 &sceneDirection) const {
  const auto unit = [](const glm::vec3 &v, const glm::vec3 &fallback) {
    return glm::length(v) > 1e-4f ? glm::normalize(v) : fallback;
  };
  const glm::vec3 target = unit(m_areaEnv.sunDirection, glm::vec3(0.0f, -1.0f, 0.0f));
  return unit(glm::mix(unit(sceneDirection, target), target, m_areaEnv.sunWeight), target);
}

RenderSystem::DirectionalShadow RenderSystem::renderDirectionalShadow(ComponentManager &componentManager,
                                                                      ResourceSystem &resourceSystem,
                                                                      TransformSystem &transformSystem,
                                                                      LightSystem &lightSystem, const Camera &camera,
                                                                      const glm::mat4 &view, float aspect) {
  DirectionalShadow shadow;
  const Light *sun = nullptr;
  glm::vec3 sunDirection(0.0f, -1.0f, 0.0f); // in the world: the light's direction turned by its entity
  if (const Entity sunEntity = lightSystem.shadowSun(componentManager, m_entityManager); sunEntity != -1) {
    sun = &componentManager.get<Light>(sunEntity);
    sunDirection = LightSystem::worldDirection(*sun, componentManager.tryGet<Transform>(sunEntity));
  }
  // An area's sun casts the shadow only where the place has no sun at all: with suns none of which casts it, the area
  // turns the first one and there is no sun shadow, as the place asked
  const bool useAreaSun = !sun && !m_capturing && m_areaEnv.sunWeight > 0.0f && m_areaEnv.sunShadows &&
                          !lightSystem.anySun(componentManager, m_entityManager);
  if ((!sun && !useAreaSun) || m_shadowShaderHandle == 0) {
    if (!m_capturing)
      m_farCascade.valid = false;
    return shadow;
  }
  if (useAreaSun)
    sunDirection = areaSunDirection(m_areaEnv.sunDirection);
  else if (!m_capturing && m_areaEnv.sunWeight > 0.0f)
    sunDirection = areaSunDirection(sunDirection); // the shadow falls where the lighting says it does
  shadow.active = true;

  gatherShadowCasters(componentManager, resourceSystem, transformSystem);
  constexpr int cascades = EngineConfig::SHADOW_CASCADES;
  constexpr float size = static_cast<float>(EngineConfig::SHADOW_CASCADE_SIZE);
  const float nearPlane = EngineConfig::CAMERA_NEAR;
  const float farPlane =
      std::min(std::isfinite(camera.shadowDistance) ? std::clamp(camera.shadowDistance, 1.0f, 2000.0f)
                                                    : EngineConfig::SHADOW_DISTANCE,
               std::max(camera.viewDistance, 1.0f));
  const glm::mat4 cameraToWorld = glm::inverse(view);
  const float tanY = std::tan(glm::radians(camera.fov) * 0.5f);
  const float tanX = tanY * aspect;
  const glm::vec3 lightDir = glm::normalize(sunDirection);
  const glm::vec3 up = std::abs(lightDir.y) > 0.99f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);

  Shader &depthShader = resourceSystem.getShader(m_shadowShaderHandle);
  depthShader.use();

  float sliceNear = nearPlane;
  float mapNear = nearPlane; // the map also covers the end of the slice before, which blends into it
  for (int cascade = 0; cascade < cascades; ++cascade) {
    // Split between even and logarithmic spacing: logarithmic keeps the texel size proportional to distance
    const float t = static_cast<float>(cascade + 1) / cascades;
    const float even = nearPlane + (farPlane - nearPlane) * t;
    const float logarithmic = nearPlane * std::pow(farPlane / nearPlane, t);
    const float sliceFar = glm::mix(even, logarithmic, EngineConfig::SHADOW_CASCADE_SPLIT);

    // The slice's corners in the world, and a sphere around them. A sphere keeps the map the same size however the
    // camera turns, so shadow edges do not swim; rounding the radius keeps it from changing by tiny amounts.
    glm::vec3 corners[8];
    glm::vec3 center(0.0f);
    for (int i = 0; i < 8; ++i) {
      const float depth = (i & 4) ? sliceFar : mapNear;
      const glm::vec4 local((i & 1 ? 1.0f : -1.0f) * depth * tanX, (i & 2 ? 1.0f : -1.0f) * depth * tanY, -depth, 1.0f);
      corners[i] = glm::vec3(cameraToWorld * local);
      center += corners[i] / 8.0f;
    }
    float radius = 0.0f;
    for (const glm::vec3 &corner : corners)
      radius = std::max(radius, glm::length(corner - center));
    radius = std::ceil(radius * 16.0f) / 16.0f;

    // The last one, where little moves that can be told, is drawn every other frame while the view hardly moves
    const bool last = cascade == cascades - 1;
    if (last && !m_capturing) {
      FarCascade &far = m_farCascade;
      const bool same = far.valid && far.radius == radius && far.split == sliceFar && far.lightDir == lightDir &&
                        glm::length(center - far.center) < radius * 0.02f;
      if (m_farCascadeEveryOther && same) {
        far.valid = false; // drawn again the next time
        shadow.matrices[cascade] = far.matrix;
        shadow.splits[cascade] = sliceFar;
        shadow.texels[cascade] = 2.0f * radius / size;
        continue;
      }
    }
    if (last)
      m_farCascade.valid = false; // of a capture, the map is not this view's

    // Looking along the light from just outside the sphere, pulled back further so casters up to
    // SHADOW_CASTER_REACH beyond it still land in the map
    const float reach = EngineConfig::SHADOW_CASTER_REACH * std::max(farPlane / EngineConfig::SHADOW_DISTANCE, 1.0f);
    const glm::mat4 lightView = glm::lookAt(center - lightDir * (radius + reach), center, up);
    glm::mat4 lightProjection = glm::ortho(-radius, radius, -radius, radius, 0.0f, 2.0f * radius + reach);

    // Snap to whole texels: as the camera moves the map slides in texel steps instead of re-sampling the scene
    // a fraction of a texel off each frame, which makes edges shimmer
    const glm::vec4 origin = lightProjection * lightView * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec2 texelOrigin = glm::vec2(origin) * (size * 0.5f);
    const glm::vec2 snap = (glm::round(texelOrigin) - texelOrigin) * (2.0f / size);
    lightProjection[3][0] += snap.x;
    lightProjection[3][1] += snap.y;

    shadow.matrices[cascade] = lightProjection * lightView;
    shadow.splits[cascade] = sliceFar;
    shadow.texels[cascade] = 2.0f * radius / size;

    m_renderer.beginShadowPass(cascade);
    drawShadowCasters(depthShader, shadow.matrices[cascade], resourceSystem);
    drawTerrainShadows(depthShader, shadow.matrices[cascade], m_shadowViewPos, componentManager, resourceSystem);
    if (last && !m_capturing)
      m_farCascade = {true, shadow.matrices[cascade], center, lightDir, radius, sliceFar};
    mapNear = glm::mix(sliceFar, sliceNear, EngineConfig::SHADOW_CASCADE_BLEND);
    sliceNear = sliceFar;
  }
  m_renderer.endShadowPass();
  return shadow;
}

namespace {
// 64-bit FNV-1a over raw bytes, then a final mix so nearby inputs spread over all bits
uint64_t hashBytes(const void *data, size_t size, uint64_t hash = 1469598103934665603ull) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  hash ^= hash >> 33;
  hash *= 0xff51afd7ed558ccdull;
  return hash ^ (hash >> 33);
}
} // namespace

// The light's position and range, plus the mesh and matrix of every caster within range: everything the cube map
// depends on. Casters are combined by addition, so the order the ECS lists them in does not matter.
uint64_t RenderSystem::pointShadowSignature(const PointShadowCaster &light) const {
  struct LightKey {
    glm::vec3 position;
    float range;
  } lightKey{light.position, light.range};
  uint64_t casters = 0;
  uint32_t count = 0;
  for (const ShadowCaster &caster : m_shadowCasters) {
    if (glm::length(caster.center - light.position) > caster.radius + light.range)
      continue;
    uint64_t meshHash = hashBytes(&caster.meshHandle, sizeof(caster.meshHandle));
    meshHash = hashBytes(&caster.level, sizeof(caster.level), meshHash); // another level, another silhouette
    if (caster.joints && !caster.joints->empty()) // an animated pose changes the shadow without moving the model
      meshHash = hashBytes(caster.joints->data(), caster.joints->size() * sizeof(glm::mat4), meshHash);
    casters += hashBytes(&caster.model, sizeof(caster.model), meshHash);
    ++count;
  }
  // Models with custom-shader parts: their shadow also depends on the shader's clock and on the values of the parts
  // (an animated dissolve), so the cube map is drawn again whenever those change, which is every frame with a clock
  // running
  for (const CustomShadowCaster &caster : m_customShadowCasters) {
    if (glm::length(caster.center - light.position) > caster.radius + light.range)
      continue;
    uint64_t meshHash = hashBytes(&caster.meshHandle, sizeof(caster.meshHandle));
    meshHash = hashBytes(&caster.level, sizeof(caster.level), meshHash);
    if (caster.joints && !caster.joints->empty())
      meshHash = hashBytes(caster.joints->data(), caster.joints->size() * sizeof(glm::mat4), meshHash);
    meshHash = hashBytes(&caster.model, sizeof(caster.model), meshHash);
    meshHash = hashBytes(&m_shaderTime, sizeof(m_shaderTime), meshHash);
    meshHash = hashBytes(&m_shadowViewPos, sizeof(m_shadowViewPos), meshHash);
    for (const ShadowRange &range : caster.custom) {
      const uint32_t shadowHandle = range.shader->shadowHandle;
      meshHash = hashBytes(&shadowHandle, sizeof(shadowHandle), meshHash);
      for (const auto &[name, param] : m_resourceSystemForSignature->getMaterial(range.material).getShaderParams()) {
        const glm::vec4 value = shaderValueAsVec4(param.value);
        meshHash = hashBytes(name.data(), name.size(), meshHash);
        meshHash = hashBytes(&value, sizeof(value), meshHash);
        meshHash = hashBytes(&param.texture, sizeof(param.texture), meshHash);
      }
    }
    for (const ShadowRange &range : caster.plain)
      meshHash = hashBytes(&range.indexStart, sizeof(range.indexStart), meshHash);
    casters += meshHash;
    ++count;
  }
  uint64_t signature = hashBytes(&lightKey, sizeof(lightKey));
  signature = hashBytes(&casters, sizeof(casters), signature);
  signature = hashBytes(&count, sizeof(count), signature);
  return signature == 0 ? 1 : signature; // 0 means "nothing rendered yet"
}

void RenderSystem::renderPointShadows(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                      TransformSystem &transformSystem, const std::vector<PointShadowCaster> &casters) {
  m_pointShadowCount = static_cast<int>(casters.size());
  m_pointShadowUpdates = 0;
  if (casters.empty() || m_shadowShaderHandle == 0)
    return;

  gatherShadowCasters(componentManager, resourceSystem, transformSystem);
  m_resourceSystemForSignature = &resourceSystem;
  Shader &depthShader = resourceSystem.getShader(m_shadowShaderHandle);
  bool rendering = false;
  for (const PointShadowCaster &caster : casters) {
    // Unchanged since this slot's cube map was rendered: keep it
    const uint64_t signature =
        pointShadowSignature(caster) ^ m_terrains.shadowHash(componentManager, caster.position, caster.range);
    if (signature == m_pointShadowSignatures[caster.slot])
      continue;
    m_pointShadowSignatures[caster.slot] = signature;
    ++m_pointShadowUpdates;
    if (!rendering) {
      depthShader.use();
      rendering = true;
    }

    // The far plane is the light's range; the shader rebuilds the same depth from the distance to compare
    const glm::mat4 projection = glm::perspective(glm::radians(90.0f), 1.0f, kPointShadowNear, caster.range);
    for (int face = 0; face < 6; ++face) {
      const glm::mat4 view =
          glm::lookAt(caster.position, caster.position + kCubeFaceDirections[face], kCubeFaceUps[face]);
      m_renderer.beginPointShadowFace(caster.slot, face);
      drawShadowCasters(depthShader, projection * view, resourceSystem);
      drawTerrainShadows(depthShader, projection * view, caster.position, componentManager, resourceSystem);
    }
  }
  if (rendering)
    m_renderer.endShadowPass();
}

int RenderSystem::drawLevel(const Model &model, const Mesh &mesh) const {
  if (m_capturing || !model.lod)
    return 0;
  return std::clamp(model.lodLevel, 0, mesh.lodCount() - 1);
}

void RenderSystem::updateLods(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                              TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection) {
  // Pixels that one unit across, at distance 1, takes on the render target (an orthographic view: at any distance)
  const float pixelsPerUnit = 0.5f * static_cast<float>(m_renderer.getRenderHeight()) * projection[1][1];
  const bool orthographic = projection[3][3] == 1.0f;
  const glm::vec3 viewPos = glm::vec3(glm::inverse(view)[3]);
  const float threshold = kLodPixelThreshold * m_lodBias;
  // A model goes to a coarser level only when it is well under the threshold, and back to a finer one as soon as it
  // is over, so one standing at a boundary does not change level every frame
  constexpr float kCoarserBelow = 0.8f;

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const int levels = mesh.lodCount();
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!model.lod || threshold <= 0.0f || levels < 2 || !transform || isHidden(componentManager, entity)) {
      model.lodLevel = 0;
      return;
    }
    const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    const float scale = maxScaleOf(modelMatrix);
    // The closest the model gets to the camera: its bounds' surface (an animated mesh's bounds are 1.5 times the
    // pose's)
    const float radius = mesh.getBoundsRadius() * (mesh.isSkinned() ? 1.0f / 1.5f : 1.0f) * scale;
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    const float distance = orthographic ? 1.0f : std::max(glm::length(center - viewPos) - radius, 1e-3f);
    auto pixels = [&](int level) { return mesh.lodError(level) * scale * pixelsPerUnit / distance; };

    int level = levels - 1;
    while (level > 0 && pixels(level) >= threshold)
      --level;
    const int current = std::clamp(model.lodLevel, 0, levels - 1);
    while (level > current && pixels(level) >= threshold * kCoarserBelow)
      --level;
    model.lodLevel = level;
  });
}

int RenderSystem::impostorFade(const Model &model) const {
  if (m_capturing || model.impostorFade <= 0.0f)
    return 0;
  if (model.impostorFade >= 1.0f)
    return kFadeSteps;
  return std::clamp(static_cast<int>(model.impostorFade * kFadeSteps), 1, kFadeSteps - 1);
}

void RenderSystem::updateImpostors(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                   TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                                   float deltaTime) {
  m_impostors.beginFrame();
  m_impostorModels.clear();
  const bool orthographic = projection[3][3] == 1.0f;
  const bool active = m_impostorsEnabled && m_lodBias > 0.0f && !orthographic;
  const float pixelsPerUnit = 0.5f * static_cast<float>(m_renderer.getRenderHeight()) * projection[1][1];
  const glm::vec3 viewPos = glm::vec3(glm::inverse(view)[3]);
  const float limit = kImpostorPixels * m_lodBias;
  // Becomes one only when well under the limit, so one standing there does not change every frame
  constexpr float kEnterBelow = 0.9f;
  // Becoming one or no longer takes this long (see impostorFade); at once when the size is far past the limit (a cut
  // to another view, something new)
  constexpr float kFadeSeconds = 0.5f, kCutBelow = 0.75f, kCutAbove = 1.25f;
  // A mesh this cheap is drawn as it is, and a camera this far below one sees what the pictures do not show
  constexpr int kMinMeshTriangles = 128;
  constexpr float kLowestView = -0.4f;

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const bool before = model.drawnAsImpostor;
    const float fadeBefore = model.impostorFade;
    model.drawnAsImpostor = false;
    model.impostorFade = 0.0f;
    if (!active || model.impostor == ImpostorMode::No || !model.lod || model.opacity < kSoftOpacityEnter)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || isHidden(componentManager, entity) || model.hasHiddenParts() || leftOut(model))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    if (mesh.isSkinned())
      return;
    const bool always = model.impostor == ImpostorMode::Yes;
    const int triangles = static_cast<int>(mesh.lodTriangles(drawLevel(model, mesh)));
    if (!always && (triangles < kMinMeshTriangles || m_lightmaps.surfaceOf(entity).w >= 0.0f))
      return;
    const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    const float radius = mesh.getBoundsRadius() * maxScaleOf(modelMatrix);
    const float distance = glm::length(viewPos - center);
    if (distance <= radius)
      return;
    const float size = 2.0f * radius * pixelsPerUnit / distance;
    const bool wanted = size <= limit * (before ? 1.0f : kEnterBelow);
    if (!wanted && (fadeBefore <= 0.0f || size > limit * kCutAbove))
      return;
    if (std::abs(glm::determinant(glm::mat3(modelMatrix))) < 1e-12f)
      return;
    const glm::vec3 eye = glm::vec3(glm::inverse(modelMatrix) * glm::vec4(viewPos, 1.0f)) - mesh.getBoundsCenter();
    if (eye.y < kLowestView * glm::length(eye))
      return;
    const Impostors::Atlas *atlas = m_impostors.request(model, resourceSystem, triangles, always);
    if (!atlas)
      return;
    model.drawnAsImpostor = wanted;
    const float step = deltaTime / kFadeSeconds;
    model.impostorFade = !wanted                                          ? std::max(fadeBefore - step, 0.0f)
                         : fadeBefore <= 0.0f && size < limit * kCutBelow ? 1.0f
                                                                          : std::min(fadeBefore + step, 1.0f);
    if (const int fade = impostorFade(model))
      m_impostorModels.push_back({entity, atlas, distance, fade});
  });
  // Drawn one atlas at a time, the near ones first, as they hide the ones behind
  std::sort(m_impostorModels.begin(), m_impostorModels.end(), [](const ImpostorModel &a, const ImpostorModel &b) {
    return std::tie(a.atlas, b.fade, a.distance, a.entity) < std::tie(b.atlas, a.fade, b.distance, b.entity);
  });

  if (active && m_impostors.hasWanted()) {
    PROFILE_GPU("impostor pictures");
    const uint32_t captureHandle = resourceSystem.litVariant(LitVariant::ImpostorCapture);
    if (captureHandle)
      m_impostors.captureWanted(resourceSystem.getShader(captureHandle), m_renderer, resourceSystem);
  }
}

void RenderSystem::rebuildRenderBatches(ComponentManager &componentManager, ResourceSystem &resourceSystem) {
  m_renderBatches.clear();

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (isHidden(componentManager, entity) || model.opacity < kSoftOpacityEnter)
      return;

    // One entry per shader the entity's parts use
    for (size_t i = 0; i < model.materialHandles.size(); ++i) {
      RenderBatch &batch = m_renderBatches[resourceSystem.getMaterial(model.materialHandles[i]).getShaderHandle()];
      if (batch.empty() || batch.back() != entity)
        batch.push_back(entity);
    }
  });

  m_batchesDirty = false;
}

SkySlots resolveSkySlots(const std::vector<SkyCandidate> &areas, const SkySlots &previous) {
  struct Entry {
    int key;
    int order; // -1 for scene, 0..N-1 for input order
    float coeff;
  };
  std::vector<Entry> coeffs;
  coeffs.push_back({-1, -1, 1.0f});

  struct Indexed {
    const SkyCandidate *candidate;
    int order;
  };
  std::vector<Indexed> sorted;
  sorted.reserve(areas.size());
  for (int i = 0; i < static_cast<int>(areas.size()); ++i) {
    if (areas[i].weight > 0.0f)
      sorted.push_back({&areas[i], i});
  }
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const Indexed &a, const Indexed &b) { return a.candidate->priority < b.candidate->priority; });

  for (const Indexed &item : sorted) {
    const float w = std::clamp(item.candidate->weight, 0.0f, 1.0f);
    if (w <= 0.0f)
      continue;
    for (Entry &e : coeffs)
      e.coeff *= (1.0f - w);
    auto it = std::find_if(coeffs.begin(), coeffs.end(), [&](const Entry &e) { return e.key == item.candidate->key; });
    if (it != coeffs.end())
      it->coeff += w;
    else
      coeffs.push_back({item.candidate->key, item.order, w});
  }

  std::vector<Entry> positive;
  for (const Entry &e : coeffs) {
    if (e.coeff > 1e-6f)
      positive.push_back(e);
  }
  std::sort(positive.begin(), positive.end(), [](const Entry &a, const Entry &b) {
    if (a.coeff != b.coeff)
      return a.coeff > b.coeff;
    if (a.key == -1)
      return true;
    if (b.key == -1)
      return false;
    return a.order < b.order;
  });

  SkySlots out;
  if (positive.empty())
    return out;
  if (positive.size() == 1) {
    out.a = positive[0].key;
    out.b = -2;
    out.blend = 0.0f;
    return out;
  }

  const Entry &first = positive[0];
  const Entry &second = positive[1];
  const float sum = first.coeff + second.coeff;
  if (previous.a == second.key && previous.b == first.key) {
    out.a = previous.a;
    out.b = previous.b;
    out.blend = sum > 0.0f ? first.coeff / sum : 0.0f;
  } else {
    out.a = first.key;
    out.b = second.key;
    out.blend = sum > 0.0f ? second.coeff / sum : 0.0f;
  }
  return out;
}

ResolvedAreaEnvironment evaluateAreaEnvironment(const SceneWorld &world, const glm::vec3 &point) {
  ResolvedAreaEnvironment out;
  struct Candidate {
    const SceneArea *area;
    int index;
    float weight;
  };
  std::vector<Candidate> active;
  for (int i = 0; i < static_cast<int>(world.areas.size()); ++i) {
    const SceneArea &area = world.areas[i];
    if (!area.environment.enabled || !area.hasBounds)
      continue;
    const glm::vec3 clamped = glm::clamp(point, area.min, area.max);
    const float dist = glm::length(point - clamped);
    float weight = 0.0f;
    if (dist <= 0.0f) {
      weight = 1.0f;
    } else if (area.environment.blendDistance > 0.0f && dist < area.environment.blendDistance) {
      const float t = 1.0f - dist / area.environment.blendDistance;
      weight = t * t * (3.0f - 2.0f * t); // smoothstep
    }
    if (weight > 0.0f)
      active.push_back({&area, i, weight});
  }
  if (active.empty())
    return out;

  std::stable_sort(active.begin(), active.end(), [](const Candidate &a, const Candidate &b) {
    return a.area->environment.priority < b.area->environment.priority;
  });

  for (const Candidate &c : active) {
    const AreaEnvironment &env = c.area->environment;
    const float w = c.weight;
    if (env.overrideSkyColor) {
      out.skyColor = out.skyColorWeight > 0.0f ? glm::mix(out.skyColor, env.skyColor, w) : env.skyColor;
      out.skyColorWeight = std::max(out.skyColorWeight, w);
    }
    if (env.overrideSky && !env.skyPath.empty()) {
      out.skies.push_back({c.index, env.priority, w, env.skyPath, env.skyIntensity, env.skyRotation});
    }
    if (env.overrideAmbient) {
      if (out.ambientWeight > 0.0f) {
        out.ambientColor = glm::mix(out.ambientColor, env.ambientColor, w);
        out.ambientIntensity = glm::mix(out.ambientIntensity, env.ambientIntensity, w);
        out.environmentIntensity = glm::mix(out.environmentIntensity, env.environmentIntensity, w);
      } else {
        out.ambientColor = env.ambientColor;
        out.ambientIntensity = env.ambientIntensity;
        out.environmentIntensity = env.environmentIntensity;
      }
      out.ambientWeight = std::max(out.ambientWeight, w);
    }
    if (env.overrideFog) {
      if (out.fogWeight > 0.0f) {
        out.fogColor = glm::mix(out.fogColor, env.fogColor, w);
        out.fogStart = glm::mix(out.fogStart, env.fogStart, w);
        out.fogFinish = glm::mix(out.fogFinish, env.fogFinish, w);
        out.fogDensity = glm::mix(out.fogDensity, env.fogDensity, w);
        if (w >= 0.5f) {
          out.fogEnabled = env.fogEnabled;
          out.fogMode = env.fogMode;
        }
      } else {
        out.fogEnabled = env.fogEnabled;
        out.fogMode = env.fogMode;
        out.fogColor = env.fogColor;
        out.fogStart = env.fogStart;
        out.fogFinish = env.fogFinish;
        out.fogDensity = env.fogDensity;
      }
      out.fogWeight = std::max(out.fogWeight, w);
    }
    if (env.overrideSun) {
      const glm::vec3 dir =
          glm::length(env.sunDirection) > 1e-4f ? glm::normalize(env.sunDirection) : glm::vec3(0.0f, -1.0f, 0.0f);
      if (out.sunWeight > 0.0f) {
        out.sunColor = glm::mix(out.sunColor, env.sunColor, w);
        out.sunIntensity = glm::mix(out.sunIntensity, env.sunIntensity, w);
        const glm::vec3 blended = glm::mix(out.sunDirection, dir, w);
        out.sunDirection = glm::length(blended) > 1e-4f ? glm::normalize(blended) : dir;
      } else {
        out.sunColor = env.sunColor;
        out.sunIntensity = env.sunIntensity;
        out.sunDirection = dir;
      }
      out.sunWeight = std::max(out.sunWeight, w);
      out.sunShadows = env.sunShadows;
    }
    if (env.overrideMusic && !env.music.empty() && w >= 0.5f) {
      out.music = env.music;
      out.musicPriority = env.priority;
      out.musicVolume = env.musicVolume;
      out.musicFade = env.musicFade;
    }
  }
  return out;
}

RenderSystem::~RenderSystem() {
  for (auto &[path, entry] : m_areaSkyCache) {
    if (entry.decodeFuture.valid())
      entry.decodeFuture.wait();
  }
}

void RenderSystem::shutdownIbl() {
  shutdownAreaSkyCache();
  m_ibl.shutdown();
}

void RenderSystem::shutdownAreaSkyCache() {
  for (auto &[path, entry] : m_areaSkyCache) {
    if (entry.decodeFuture.valid())
      entry.decodeFuture.wait();
    if (entry.prefiltered) {
      glDeleteTextures(1, &entry.prefiltered);
      entry.prefiltered = 0;
    }
  }
  m_areaSkyCache.clear();
  if (!m_retiredAreaSkyTextures.empty())
    glDeleteTextures(static_cast<GLsizei>(m_retiredAreaSkyTextures.size()), m_retiredAreaSkyTextures.data());
  m_retiredAreaSkyTextures.clear();
  m_areaSkySceneId = -1;
  m_areaSkyScenePaths.clear();
  m_activeSlotAPath.clear();
  m_activeSlotBPath.clear();
  m_lastSkySlots = SkySlots{};
  m_lastSkyFadeTime = -1.0f;
}

int RenderSystem::areaSkyCount(AreaSkyState state) const {
  int count = 0;
  for (const auto &[path, entry] : m_areaSkyCache) {
    if (entry.state == state)
      ++count;
  }
  return count;
}

int RenderSystem::areaSkyDecodesInFlight() const {
  int count = 0;
  for (const auto &[path, entry] : m_areaSkyCache)
    if (entry.decodeFuture.valid())
      ++count;
  return count;
}

AreaSkyState RenderSystem::areaSkyState(const std::string &path) const {
  if (path.empty())
    return AreaSkyState::None;
  if (auto it = m_areaSkyCache.find(path); it != m_areaSkyCache.end())
    return it->second.state;
  const std::string resolved = EngineConfig::resolveAsset(path);
  if (auto it = m_areaSkyCache.find(resolved); it != m_areaSkyCache.end())
    return it->second.state;
  return AreaSkyState::None;
}

bool RenderSystem::areaSkyReady(const std::string &path) const { return areaSkyState(path) == AreaSkyState::Ready; }

void RenderSystem::evictAreaSkyCache() {
  if (m_areaSkyCache.size() <= kMaxAreaSkyEntries)
    return;
  // Every sky the focus is near is kept, not only the two in the slots: evicting one would decode and build it again
  // the next frame, over and over. The cache then holds more than kMaxAreaSkyEntries until the focus moves on.
  std::unordered_set<std::string> inUse{m_activeSlotAPath, m_activeSlotBPath};
  for (const SkyCandidate &cand : m_areaEnv.skies)
    inUse.insert(EngineConfig::resolveAsset(cand.path));
  while (m_areaSkyCache.size() > kMaxAreaSkyEntries) {
    auto victim = m_areaSkyCache.end();
    for (auto it = m_areaSkyCache.begin(); it != m_areaSkyCache.end(); ++it) {
      if (it->second.state != AreaSkyState::Ready || it->second.decodeFuture.valid())
        continue;
      if (inUse.count(it->first))
        continue;
      if (victim == m_areaSkyCache.end() || it->second.lastUsedFrame < victim->second.lastUsedFrame)
        victim = it;
    }
    if (victim == m_areaSkyCache.end())
      break;
    // Deleted next frame: the cube map array may still name it until setSky runs later in this frame
    if (victim->second.prefiltered)
      m_retiredAreaSkyTextures.push_back(victim->second.prefiltered);
    m_areaSkyCache.erase(victim);
  }
}

void RenderSystem::updateAreaSkyCache(ResourceSystem &resourceSystem, bool gammaCorrect) {
  ++m_areaSkyFrame;
  if (!m_retiredAreaSkyTextures.empty()) {
    glDeleteTextures(static_cast<GLsizei>(m_retiredAreaSkyTextures.size()), m_retiredAreaSkyTextures.data());
    m_retiredAreaSkyTextures.clear();
  }

  // Advance 0.5 s appear fade for entries that became ready while the focus was in their blend zone
  const auto nowWall = std::chrono::steady_clock::now();
  float fadeDt = 0.0f;
  if (m_lastSkyFadeTime >= 0.0f) {
    const float shaderDt = m_shaderTime >= m_lastSkyFadeTime ? (m_shaderTime - m_lastSkyFadeTime) : 0.0f;
    const float wallDt = std::chrono::duration<float>(nowWall - m_lastSkyFadeWall).count();
    fadeDt = std::clamp(shaderDt > 0.0f ? shaderDt : wallDt, 0.0f, 0.1f);
  }
  m_lastSkyFadeTime = m_shaderTime;
  m_lastSkyFadeWall = nowWall;
  m_areaSkySceneShownTime += fadeDt;
  if (fadeDt > 0.0f) {
    for (auto &[path, entry] : m_areaSkyCache) {
      if (entry.state == AreaSkyState::Ready && entry.appear < 1.0f)
        entry.appear = std::min(1.0f, entry.appear + fadeDt / 0.5f);
    }
  }

  // Queues the decode; it starts below when fewer than kMaxAreaSkyDecodes run
  auto kickPath = [&](const std::string &relPath) {
    if (relPath.empty())
      return;
    const std::string resolved = EngineConfig::resolveAsset(relPath);
    if (m_areaSkyCache.find(resolved) != m_areaSkyCache.end())
      return;
    AreaSkyEntry entry;
    entry.state = AreaSkyState::Decoding;
    entry.lastUsedFrame = m_areaSkyFrame;
    entry.panoramaTexture = resourceSystem.loadTexture(resolved);
    m_areaSkyCache.emplace(resolved, std::move(entry));
  };

  // Start background decoding for every area sky listed in the active scene
  if (m_entityManager) {
    const int activeScene = m_entityManager->activeScene();
    if (activeScene != m_areaSkySceneId) {
      for (auto it = m_areaSkyCache.begin(); it != m_areaSkyCache.end();) {
        if (it->second.state == AreaSkyState::Failed)
          it = m_areaSkyCache.erase(it);
        else
          ++it;
      }
      m_areaSkySceneId = activeScene;
      m_areaSkySceneShownTime = 0.0f;
      m_areaSkyScenePaths.clear();
    }
    std::vector<std::string> currentPaths;
    if (const EntityManager::Scene *scene = m_entityManager->findScene(activeScene)) {
      for (const SceneArea &area : scene->world.areas) {
        if (area.environment.enabled && area.environment.overrideSky && !area.environment.skyPath.empty())
          currentPaths.push_back(area.environment.skyPath);
      }
    }
    if (currentPaths != m_areaSkyScenePaths) {
      m_areaSkyScenePaths = std::move(currentPaths);
      for (const std::string &relPath : m_areaSkyScenePaths)
        kickPath(relPath);
    }
  }
  for (const SkyCandidate &cand : m_areaEnv.skies)
    kickPath(cand.path);

  // Maps built with the other gamma setting are rebuilt (the scene sky is too, see Ibl::update); they stay in use
  // until the new ones are made, so the sky does not drop out meanwhile
  std::vector<std::string> waiting; // queued paths, those the focus is near first
  for (const SkyCandidate &cand : m_areaEnv.skies) {
    const std::string resolved = EngineConfig::resolveAsset(cand.path);
    auto it = m_areaSkyCache.find(resolved);
    if (it != m_areaSkyCache.end() && std::find(waiting.begin(), waiting.end(), resolved) == waiting.end() &&
        !it->second.decodeFuture.valid() &&
        (it->second.state == AreaSkyState::Decoding ||
         (it->second.state == AreaSkyState::Ready && it->second.gamma != gammaCorrect)))
      waiting.push_back(resolved);
  }
  // Then first loads before rebuilds of skies far from the focus
  for (const bool rebuilds : {false, true})
    for (const auto &[path, entry] : m_areaSkyCache)
      if (!entry.decodeFuture.valid() &&
          (rebuilds ? entry.state == AreaSkyState::Ready && entry.gamma != gammaCorrect
                    : entry.state == AreaSkyState::Decoding) &&
          std::find(waiting.begin(), waiting.end(), path) == waiting.end())
        waiting.push_back(path);
  int running = areaSkyDecodesInFlight();
  if (!waiting.empty() && running < kMaxAreaSkyDecodes) {
    const int maxSize = TextureUploader::maxTextureSize();
    for (const std::string &path : waiting) {
      if (running >= kMaxAreaSkyDecodes)
        break;
      m_areaSkyCache.find(path)->second.decodeFuture = std::async(std::launch::async, Ibl::decode, path, maxSize);
      ++running;
    }
    m_areaSkyPeakDecodes = std::max(m_areaSkyPeakDecodes, running);
  }

  // At most one GPU map build per frame, outside any render pass
  for (auto &[path, entry] : m_areaSkyCache) {
    if ((entry.state != AreaSkyState::Decoding && entry.state != AreaSkyState::Ready) || !entry.decodeFuture.valid())
      continue;
    if (entry.decodeFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      continue;
    const bool rebuild = entry.state == AreaSkyState::Ready;
    Ibl::DecodedImage decoded = entry.decodeFuture.get();
    if (!decoded.ok()) {
      LOG_W("[Ibl] Cannot read the area sky image %s: %s", path.c_str(), decoded.error.c_str());
      if (rebuild)
        entry.gamma = gammaCorrect; // keeps the maps it has; not tried again until the setting changes
      else
        entry.state = AreaSkyState::Failed;
      continue;
    }
    Ibl::Maps maps = m_ibl.buildMaps(decoded, gammaCorrect);
    if (!maps.ok()) {
      LOG_W("[Ibl] Cannot read the area sky image %s: failed to build maps", path.c_str());
      if (rebuild)
        entry.gamma = gammaCorrect;
      else
        entry.state = AreaSkyState::Failed;
      break;
    }
    if (entry.prefiltered)
      m_retiredAreaSkyTextures.push_back(entry.prefiltered);
    entry.irradianceTexels = std::move(maps.irradianceTexels);
    entry.prefiltered = maps.prefiltered;
    entry.gamma = gammaCorrect;
    entry.revision = m_areaSkyNextRevision++;
    entry.state = AreaSkyState::Ready;
    entry.lastUsedFrame = m_areaSkyFrame;
    ++m_areaSkyBuildCount;
    m_lastAreaSkyDecodeMs = decoded.decodeMs;
    m_lastAreaSkyGpuMs = maps.gpuMs;
    if (rebuild) {
      LOG_I("[Ibl] Area sky lighting from %s rebuilt for the gamma setting in %.1f ms", path.c_str(), maps.gpuMs);
      break;
    }
    bool inBlendZone = false;
    for (const SkyCandidate &cand : m_areaEnv.skies) {
      if (EngineConfig::resolveAsset(cand.path) == path) {
        inBlendZone = true;
        break;
      }
    }
    const bool partOfLoad = m_areaSkySceneShownTime < kAreaSkyLoadWindow;
    entry.appear = inBlendZone && !partOfLoad ? 0.0f : 1.0f;
    LOG_I("[Ibl] Area sky lighting from %s: decoded %dx%d in %.1f ms, maps made in %.1f ms", path.c_str(),
          decoded.width, decoded.height, decoded.decodeMs, maps.gpuMs);
    evictAreaSkyCache();
    break;
  }
}

namespace {
struct AreaSkyAtPoint {
  std::string path;
  float intensity = 1.0f;
  float rotation = 0.0f;
};

// Returns the highest-priority area sky containing `point` at full weight (inside its box), or nullopt.
std::optional<AreaSkyAtPoint> findAreaSkyAt(const EntityManager *entityManager, const glm::vec3 &point) {
  if (!entityManager)
    return std::nullopt;
  const EntityManager::Scene *scene = entityManager->findScene(entityManager->activeScene());
  if (!scene || scene->world.areas.empty())
    return std::nullopt;
  const ResolvedAreaEnvironment env = evaluateAreaEnvironment(scene->world, point);
  for (auto it = env.skies.rbegin(); it != env.skies.rend(); ++it) {
    if (it->weight >= 1.0f - 1e-6f && !it->path.empty())
      return AreaSkyAtPoint{it->path, it->intensity, it->rotation};
  }
  return std::nullopt;
}
} // namespace

void RenderSystem::renderPipeline(SystemManager &systemManager, ComponentManager &componentManager) {
  updateAreaSkyCache(systemManager.getSystem<ResourceSystem>(),
                     systemManager.getSystem<StateSystem>().isToggled(Toggle::GammaCorrect));
  auto areaSkyPathAt = [this](const glm::vec3 &pos) -> std::string {
    const auto info = findAreaSkyAt(m_entityManager, pos);
    return info ? info->path : std::string();
  };
  // The probes of the open scenes: their baked files are read now, and those with none are captured before this frame
  // is drawn (the capture draws the scene itself, see drawPipeline)
  if (!m_bakedLightWaits) {
    PROFILE_SCOPE("cubemaps");
    m_cubemaps.update(componentManager, areaSkyPathAt);
  }
  if (!m_bakedLightWaits) {
    PROFILE_SCOPE("light probes");
    m_lightProbes.update(componentManager);
  }
  {
    PROFILE_SCOPE("lightmaps");
    m_lightmaps.update(componentManager, systemManager.getSystem<ResourceSystem>());
  }
  m_decals.update(componentManager, systemManager.getSystem<ResourceSystem>(), m_decalTime, m_decalSurfaces,
                  m_decalRunning);
  m_lightProbes.updateFlickers(componentManager, m_shaderTime);
  m_lightmaps.updateFlickers(componentManager, m_shaderTime);
  systemManager.getSystem<LightSystem>().setTime(m_shaderTime);
  systemManager.getSystem<LightSystem>().setLightmaps(m_lightmaps.empty() ? nullptr : &m_lightmaps);
  bool captured = false;
  for (Entity entity : m_cubemaps.takePendingCaptures()) {
    // A probe inside an area with a sky waits until that area sky is Ready (do not capture with the wrong sky)
    if (const Transform *t = componentManager.tryGet<Transform>(entity)) {
      if (const auto areaSky = findAreaSkyAt(m_entityManager, t->position)) {
        const AreaSkyState st = areaSkyState(areaSky->path);
        if (st == AreaSkyState::None || st == AreaSkyState::Decoding) {
          m_cubemaps.requeueCapture(entity);
          continue;
        }
      }
    }
    PROFILE_GPU("probe capture");
    if (std::optional<ProbeData> data = captureProbe(systemManager, componentManager, entity)) {
      const Cubemap *probe = componentManager.tryGet<Cubemap>(entity);
      m_cubemaps.setData(entity, std::move(*data), probe ? probe->bakedPath : std::string(), true);
      captured = true;
    }
  }
  if (captured)
    m_cubemaps.update(componentManager, areaSkyPathAt); // the array, with what was captured
  drawPipeline(systemManager, componentManager, nullptr);
}

void RenderSystem::bakeSky(ComponentManager &componentManager, bool gammaCorrect, LightBakeScene &scene) {
  const Skybox *sky = findSceneSky(componentManager, m_entityManager);
  const float strength = sky ? std::max(sky->environmentIntensity, 0.0f) : 0.0f;
  if (strength <= 0.0f)
    return;
  m_ibl.update(sky->path.empty() ? std::string() : EngineConfig::resolveAsset(sky->path), gammaCorrect);
  if (!m_ibl.hasMaps()) {
    scene.skyColor = (gammaCorrect ? glm::pow(sky->color, glm::vec3(2.2f)) : sky->color) * strength;
    return;
  }
  scene.skyColor = glm::vec3(sky->intensity * strength);
  scene.skyRotation = glm::radians(sky->rotation);
  scene.skySize = Ibl::kPrefilterSize;
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previous);
  glBindTexture(GL_TEXTURE_CUBE_MAP, m_ibl.prefiltered());
  std::vector<glm::vec4> texels(static_cast<size_t>(scene.skySize) * scene.skySize);
  for (int face = 0; face < 6; ++face) {
    glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA, GL_FLOAT, texels.data());
    scene.skyFaces[face].assign(texels.begin(), texels.end());
  }
  glBindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(previous));
}

std::optional<ProbeData> RenderSystem::captureProbe(SystemManager &systemManager, ComponentManager &componentManager,
                                                    Entity entity) {
  const Cubemap *probe = componentManager.tryGet<Cubemap>(entity);
  const Transform *transform = componentManager.tryGet<Transform>(entity);
  if (!probe || !transform || m_capturing)
    return std::nullopt;
  ProbeCapture capture;
  capture.position = transform->position;
  capture.resolution = Cubemap::clampResolution(probe->resolution);
  if (const auto areaSky = findAreaSkyAt(m_entityManager, transform->position)) {
    capture.areaSkyPath = areaSky->path;
    capture.areaSkyIntensity = areaSky->intensity;
    capture.areaSkyRotation = areaSky->rotation;
  }
  capture.result.hash = probeHash(transform->position, *probe, capture.areaSkyPath);
  capture.result.resolution = capture.resolution;
  m_capturing = true;
  drawPipeline(systemManager, componentManager, &capture);
  m_capturing = false;
  if (!capture.ok)
    return std::nullopt;
  return std::move(capture.result);
}

void RenderSystem::drawPipeline(SystemManager &systemManager, ComponentManager &componentManager,
                                ProbeCapture *capture) {
  auto &renderer = getRenderer();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  auto &lightSystem = systemManager.getSystem<LightSystem>();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  // What an earlier frame found hidden says nothing about this one (a probe's capture draws everything)
  m_occluded.clear();
  m_occlusionStats = {};

  // A probe's capture sees from its own camera: 90 degrees, one face of the cube at a time (set below)
  const Entity cameraEntity = capture ? Entity(-1) : cameraSystem.getActiveCamera();
  if (cameraEntity == -1 && !capture)
    return;
  m_animation = systemManager.hasSystem<AnimationSystem>() ? &systemManager.getSystem<AnimationSystem>() : nullptr;
  {
    PROFILE_GPU("joints");
    gatherJoints(componentManager, resourceSystem);
  }

  Camera camera;
  glm::mat4 view(1.0f), projection(1.0f);
  if (capture) {
    camera.position = capture->position;
    camera.fov = 90.0f;
    camera.aspectRatio = 1.0f;
  } else {
    camera = componentManager.get<Camera>(cameraEntity);
    view = cameraSystem.getViewMatrix(camera);
    projection = cameraSystem.getProjectionMatrix(camera);
  }
  // Drawn shifted by a part of a pixel, for the temporal antialiasing to gather
  const glm::mat4 unjitteredProjection = projection;
  const bool taa = m_taaEnabled && !capture;
  if (taa) {
    projection = m_taa.begin(view, projection, renderer.getRenderWidth(), renderer.getRenderHeight(),
                             renderer.getViewWidth(), renderer.getViewHeight(), cameraEntity);
    m_taaUpscaling = m_taa.upscaling();
  } else if (!capture) {
    m_taaUpscaling = false;
  }
  m_movingItems.clear();
  m_movingModels = 0;
  // From the view matrix rather than Camera::position, which a relative camera offsets by its Transform
  glm::vec3 viewPos = glm::vec3(glm::inverse(view)[3]);
  Frustum frustum(projection * view);
  m_culledCount = 0;

  auto &state = systemManager.getSystem<StateSystem>();
  const bool shadowsEnabled = state.isToggled(Toggle::Shadows);
  const bool gammaCorrect = state.isToggled(Toggle::GammaCorrect);

  // Every model's level of detail, once for all the passes of the frame (a capture draws full detail)
  if (!capture) {
    PROFILE_SCOPE("lod");
    updateLods(componentManager, resourceSystem, transformSystem, view, projection);
    updateImpostors(componentManager, resourceSystem, transformSystem, view, projection,
                    systemManager.getSystem<TimeSystem>().getUnscaledDeltaTime());
  }
  // Which models the opaque geometry hides from the camera (the shadow passes below draw them all)
  if (!capture) {
    PROFILE_SCOPE("occlusion");
    updateOcclusion(componentManager, resourceSystem, transformSystem, view, projection, frustum.planes);
  }
  m_renderer.setOcclusionCulled(m_occlusionStats.culled);

  // Shadow passes
  m_terrains.update(componentManager);
  const int trianglesBeforeShadows = m_renderer.getStats().triangles;
  m_shadowCastersGathered = false;
  m_shadowViewPos = viewPos;
  DirectionalShadow sunShadow;
  if (shadowsEnabled && !capture) { // a capture fits the cascades to each of its faces, below
    PROFILE_GPU("sun shadow");
    sunShadow =
        renderDirectionalShadow(componentManager, resourceSystem, transformSystem, lightSystem, camera, view,
                                cameraSystem.viewAspect() > 0.0f ? cameraSystem.viewAspect() : camera.aspectRatio);
  }
  // The lights this view uses and the shadowed ones among them; a capture sees from everywhere (no frustum)
  {
    PROFILE_SCOPE("lights");
    lightSystem.collectLights(componentManager, shadowsEnabled, EngineConfig::MAX_POINT_SHADOWS, viewPos,
                              capture ? nullptr : frustum.planes, m_entityManager);
  }
  {
    PROFILE_GPU("point shadows");
    renderPointShadows(componentManager, resourceSystem, transformSystem, lightSystem.pointShadows());
  }
  if (!capture)
    m_shadowTriangles = m_renderer.getStats().triangles - trianglesBeforeShadows;
  int effectiveLightCount = static_cast<int>(lightSystem.getLights().size());
  // A scene with no lights is lit by a plain ambient; a sun an area adds to it fades that ambient out by its weight
  float noLightBlend = 0.0f;
  std::vector<GpuLight> dirLights = lightSystem.directionalLights();
  if (!capture && m_areaEnv.sunWeight > 0.0f) {
    const float w = m_areaEnv.sunWeight;
    if (!dirLights.empty()) {
      const glm::vec3 baseCol(dirLights[0].data[1]);
      const float baseInt = dirLights[0].data[1].w;
      dirLights[0].data[1] =
          glm::vec4(glm::mix(baseCol, m_areaEnv.sunColor, w), glm::mix(baseInt, m_areaEnv.sunIntensity, w));
      dirLights[0].data[2] = glm::vec4(areaSunDirection(glm::vec3(dirLights[0].data[2])), 0.0f);
    } else {
      GpuLight sun;
      sun.data[0] = glm::vec4(0.0f);
      sun.data[1] = glm::vec4(m_areaEnv.sunColor, m_areaEnv.sunIntensity * w);
      sun.data[2] = glm::vec4(areaSunDirection(m_areaEnv.sunDirection), 0.0f);
      sun.data[3] = glm::vec4(-1.0f, 0.0f, 0.0f, static_cast<float>(LightType::Directional));
      sun.data[4] = glm::vec4(0.0f, 0.0f, 0.0f, -1.0f);
      dirLights.push_back(sun);
      if (effectiveLightCount == 0)
        noLightBlend = 1.0f - w;
      ++effectiveLightCount;
    }
  }
  auto buildClusters = [&](int width, int height) {
    PROFILE_GPU("clusters"); // built on the CPU; the GPU time is the upload of its buffers
    m_clusters.build(view, projection, width, height, dirLights, lightSystem.clusterLights());
  };
  if (!capture)
    buildClusters(renderer.getRenderWidth(), renderer.getRenderHeight()); // a capture builds them for each face

  // The first Skybox's color is the sky behind everything (shown as written: the scene target is linear). The
  // panorama, if it has one, draws over it.
  glm::vec3 skyColor(0.0f);
  std::string iblImage; // the sky's panorama, when it lights the scene
  glm::vec3 iblColor(0.0f);
  float iblStrength = 0.0f, iblSkyIntensity = 1.0f, iblRotation = 0.0f;
  SsaoSettings ssao = m_ssaoSettings; // the scene's Skybox, if it has one, sets radius and intensity below
  bool ssrEnabled = false; // only a scene whose Skybox asks for SSR gets it (and the player must allow it, below)
  SsrSettings ssr = m_ssrSettings;
  m_environment = SceneEnvironment();
  bool skyFound = false;
  if (!capture && cameraSystem.activeCameraGeneration() != m_lastActiveCameraGen) {
    m_lastActiveCameraGen = cameraSystem.activeCameraGeneration();
    invalidateTemporalHistory();
  }
  if (Skybox *sceneSky = findSceneSky(componentManager, m_entityManager)) {
    Skybox &skybox = *sceneSky;
    skyFound = true;
    skyColor = skybox.color;
    // Fog color and ambient go through the same conversion as the sky, so a fog that matches the sky matches exactly
    auto toScene = [&](const glm::vec3 &color) { return gammaCorrect ? glm::pow(color, glm::vec3(2.2f)) : color; };
    const Fog &fog = skybox.fog;
    if (fog.enabled) {
      m_environment.fogMode = fog.mode == FogMode::Exponential ? 2 : 1;
      m_environment.fogColor = toScene(fog.matchSky ? skybox.color : fog.color);
      m_environment.fogStart = fog.start;
      m_environment.fogFinish = std::max(fog.finish, fog.start + 1e-3f);
      m_environment.fogDensity = std::max(fog.density, 0.0f);
    }
    m_environment.ambient = toScene(skybox.ambientColor) * std::max(skybox.ambientIntensity, 0.0f);
    m_environment.air = skybox.volumetricFog.clamped();
    ssao.radius = skybox.ssaoRadius;
    ssao.intensity = skybox.ssaoIntensity;
    ssrEnabled = m_ssrEnabled && skybox.ssrEnabled;
    ssr = skybox.ssr;

    // Image-based lighting (see below): what the sky gives the scene's lighting
    iblStrength = std::max(skybox.environmentIntensity, 0.0f);
    if (iblStrength > 0.0f) {
      if (!skybox.path.empty())
        iblImage = EngineConfig::resolveAsset(skybox.path);
      iblSkyIntensity = skybox.intensity;
      iblRotation = glm::radians(skybox.rotation);
      iblColor = toScene(skybox.color);
    }
  }
  if (capture || m_fogQuality == VolumetricFogQuality::Off || !(m_environment.air.density > 0.0f))
    m_environment.air.enabled = false;
  // Blend per-area environment overrides smoothly over the active scene's base environment
  if (!capture) {
    auto toScene = [&](const glm::vec3 &color) { return gammaCorrect ? glm::pow(color, glm::vec3(2.2f)) : color; };
    if (m_areaEnv.skyColorWeight > 0.0f) {
      skyColor = glm::mix(skyColor, m_areaEnv.skyColor, m_areaEnv.skyColorWeight);
      if (iblImage.empty())
        iblColor = toScene(skyColor);
    }
    if (m_areaEnv.ambientWeight > 0.0f) {
      const float w = m_areaEnv.ambientWeight;
      const glm::vec3 targetAmbient = toScene(m_areaEnv.ambientColor) * std::max(m_areaEnv.ambientIntensity, 0.0f);
      m_environment.ambient = glm::mix(m_environment.ambient, targetAmbient, w);
      iblStrength = glm::mix(iblStrength, std::max(m_areaEnv.environmentIntensity, 0.0f), w);
      if (iblStrength > 0.0f && iblImage.empty())
        iblColor = toScene(skyColor);
    }
    if (m_areaEnv.fogWeight > 0.0f) {
      const float w = m_areaEnv.fogWeight;
      const glm::vec3 targetFogColor = toScene(m_areaEnv.fogColor);
      if (m_areaEnv.fogEnabled) {
        if (m_environment.fogMode == 0) {
          m_environment.fogMode = m_areaEnv.fogMode == 1 ? 2 : 1;
          m_environment.fogColor = targetFogColor;
          if (m_environment.fogMode == 2) {
            m_environment.fogDensity = std::max(m_areaEnv.fogDensity, 0.0f) * w;
          } else {
            // Smoothly pull linear fog in from far away
            m_environment.fogStart = glm::mix(500.0f, m_areaEnv.fogStart, w);
            m_environment.fogFinish =
                std::max(glm::mix(1000.0f, m_areaEnv.fogFinish, w), m_environment.fogStart + 1e-3f);
          }
        } else {
          m_environment.fogColor = glm::mix(m_environment.fogColor, targetFogColor, w);
          m_environment.fogStart = glm::mix(m_environment.fogStart, m_areaEnv.fogStart, w);
          m_environment.fogFinish =
              std::max(glm::mix(m_environment.fogFinish, m_areaEnv.fogFinish, w), m_environment.fogStart + 1e-3f);
          m_environment.fogDensity = glm::mix(m_environment.fogDensity, std::max(m_areaEnv.fogDensity, 0.0f), w);
          if (w >= 0.5f)
            m_environment.fogMode = m_areaEnv.fogMode == 1 ? 2 : 1;
        }
      } else if (m_environment.fogMode != 0) {
        if (w >= 0.99f) {
          m_environment.fogMode = 0;
        } else if (m_environment.fogMode == 2) {
          m_environment.fogDensity *= (1.0f - w);
        } else {
          m_environment.fogStart = glm::mix(m_environment.fogStart, 500.0f, w);
          m_environment.fogFinish =
              std::max(glm::mix(m_environment.fogFinish, 1000.0f, w), m_environment.fogStart + 1e-3f);
        }
      }
    }
  }
  // The sky lights the scene: from its image as cube maps (mode 2), or with its color from every direction (mode 1; an
  // image that cannot be read leaves that). A black sky with no image adds nothing, and neither does an intensity of
  // 0, so those scenes light exactly as without it.
  m_ibl.update(iblImage, gammaCorrect);
  const Skybox *sceneSkyComp = findSceneSky(componentManager, m_entityManager);
  const std::string sceneSkyPath = sceneSkyComp ? sceneSkyComp->path : std::string();
  const float sceneSkyIntensity = sceneSkyComp ? sceneSkyComp->intensity : 1.0f;
  const float sceneSkyRotation = sceneSkyComp ? glm::radians(sceneSkyComp->rotation) : 0.0f;
  if (!sceneSkyPath.empty() && sceneSkyPath != m_skyboxPath) {
    m_skyboxPath = sceneSkyPath;
    m_skyboxTexture = resourceSystem.loadTexture(EngineConfig::resolveAsset(sceneSkyPath));
    glBindTexture(GL_TEXTURE_2D, m_skyboxTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  } else if (sceneSkyPath.empty()) {
    m_skyboxPath.clear();
    m_skyboxTexture = 0;
  }
  int sceneMode = 0;
  glm::vec3 sceneIblColor(0.0f);
  float sceneIblRotation = 0.0f;
  if (iblStrength > 0.0f) {
    if (m_ibl.hasMaps()) {
      sceneMode = 2;
      sceneIblColor = glm::vec3(iblSkyIntensity * iblStrength);
      sceneIblRotation = iblRotation;
    } else if (iblColor.x > 0.0f || iblColor.y > 0.0f || iblColor.z > 0.0f) {
      sceneMode = 1;
      sceneIblColor = iblColor * iblStrength;
    }
  }

  m_drawSky = DrawSkyState{};
  if (capture) {
    const AreaSkyEntry *capEntry = nullptr;
    if (!capture->areaSkyPath.empty()) {
      const std::string resolved = EngineConfig::resolveAsset(capture->areaSkyPath);
      auto it = m_areaSkyCache.find(resolved);
      if (it != m_areaSkyCache.end() && it->second.state == AreaSkyState::Ready)
        capEntry = &it->second;
    }
    if (capEntry) {
      const float capEnvStrength = skyFound ? iblStrength : 1.0f;
      m_cubemaps.setSky(&capEntry->irradianceTexels, capEntry->prefiltered, capEntry->revision);
      m_cubemaps.setSkyB(nullptr, 0, -1);
      m_environment.environmentMode = (capEnvStrength > 0.0f && capture->areaSkyIntensity > 0.0f) ? 2 : 0;
      m_environment.environmentColor = glm::vec3(capture->areaSkyIntensity * capEnvStrength);
      m_environment.environmentRotation = glm::radians(capture->areaSkyRotation);
      m_drawSky.modeA = capEntry->panoramaTexture != 0 ? 1 : 0;
      m_drawSky.texA = capEntry->panoramaTexture;
      m_drawSky.intensityA = capture->areaSkyIntensity;
      m_drawSky.rotationA = glm::radians(capture->areaSkyRotation);
    } else {
      m_cubemaps.setSky(m_ibl.hasMaps() ? &m_ibl.irradianceTexels() : nullptr, m_ibl.prefiltered(),
                        m_ibl.generations());
      m_cubemaps.setSkyB(nullptr, 0, -1);
      m_environment.environmentMode = sceneMode;
      m_environment.environmentColor = sceneIblColor;
      m_environment.environmentRotation = sceneIblRotation;
      m_drawSky.modeA = (!sceneSkyPath.empty() && m_skyboxTexture != 0) ? 1 : 0;
      m_drawSky.texA = m_skyboxTexture;
      m_drawSky.intensityA = sceneSkyIntensity;
      m_drawSky.rotationA = sceneSkyRotation;
    }
    m_environment.environmentModeB = 0;
    m_environment.environmentColorB = glm::vec3(0.0f);
    m_environment.environmentRotationB = 0.0f;
    m_environment.skyBlend = 0.0f;
    m_drawSky.blend = 0.0f;
  } else {
    std::vector<SkyCandidate> readySkies;
    std::unordered_map<int, const AreaSkyEntry *> readyEntries;
    std::unordered_map<int, std::string> readyPaths;
    for (const SkyCandidate &cand : m_areaEnv.skies) {
      const std::string resolved = EngineConfig::resolveAsset(cand.path);
      auto it = m_areaSkyCache.find(resolved);
      if (it == m_areaSkyCache.end() || it->second.state != AreaSkyState::Ready)
        continue;
      it->second.lastUsedFrame = m_areaSkyFrame;
      const float w = cand.weight * it->second.appear;
      if (w <= 0.0f)
        continue;
      readySkies.push_back({cand.key, cand.priority, w, resolved, cand.intensity, cand.rotation});
      readyEntries[cand.key] = &it->second;
      readyPaths[cand.key] = resolved;
    }
    m_lastSkySlots = resolveSkySlots(readySkies, m_lastSkySlots);

    const float areaEnvStrength = (skyFound || m_areaEnv.ambientWeight > 0.0f) ? iblStrength : 1.0f;
    auto fillSlot = [&](int key, int &mode, glm::vec3 &color, float &rotation, const std::vector<uint16_t> *&irr,
                        GLuint &pref, int &rev, std::string &activePath, int &drawMode, GLuint &drawTex,
                        float &drawIntensity, float &drawRotation) {
      mode = 0;
      color = glm::vec3(0.0f);
      rotation = 0.0f;
      irr = nullptr;
      pref = 0;
      rev = -1;
      activePath.clear();
      drawMode = 0;
      drawTex = 0;
      drawIntensity = 1.0f;
      drawRotation = 0.0f;
      if (key == -2)
        return;
      if (key == -1) {
        mode = sceneMode;
        color = sceneIblColor;
        rotation = sceneIblRotation;
        if (m_ibl.hasMaps()) {
          irr = &m_ibl.irradianceTexels();
          pref = m_ibl.prefiltered();
          rev = m_ibl.generations();
        }
        if (!sceneSkyPath.empty() && m_skyboxTexture != 0) {
          drawMode = 1;
          drawTex = m_skyboxTexture;
          drawIntensity = sceneSkyIntensity;
          drawRotation = sceneSkyRotation;
        }
        return;
      }
      auto itEntry = readyEntries.find(key);
      if (itEntry == readyEntries.end())
        return;
      const AreaSkyEntry *entry = itEntry->second;
      const SkyCandidate *cand = nullptr;
      for (const SkyCandidate &c : readySkies) {
        if (c.key == key) {
          cand = &c;
          break;
        }
      }
      if (!cand)
        return;
      if (areaEnvStrength > 0.0f && cand->intensity > 0.0f) {
        mode = 2;
        color = glm::vec3(cand->intensity * areaEnvStrength);
        rotation = glm::radians(cand->rotation);
        irr = &entry->irradianceTexels;
        pref = entry->prefiltered;
        rev = entry->revision;
        activePath = readyPaths[key];
      }
      if (entry->panoramaTexture != 0) {
        drawMode = 1;
        drawTex = entry->panoramaTexture;
        drawIntensity = cand->intensity;
        drawRotation = glm::radians(cand->rotation);
      }
    };

    const std::vector<uint16_t> *irrA = nullptr, *irrB = nullptr;
    GLuint prefA = 0, prefB = 0;
    int revA = -1, revB = -1;
    fillSlot(m_lastSkySlots.a, m_environment.environmentMode, m_environment.environmentColor,
             m_environment.environmentRotation, irrA, prefA, revA, m_activeSlotAPath, m_drawSky.modeA, m_drawSky.texA,
             m_drawSky.intensityA, m_drawSky.rotationA);
    fillSlot(m_lastSkySlots.b, m_environment.environmentModeB, m_environment.environmentColorB,
             m_environment.environmentRotationB, irrB, prefB, revB, m_activeSlotBPath, m_drawSky.modeB, m_drawSky.texB,
             m_drawSky.intensityB, m_drawSky.rotationB);
    m_environment.skyBlend = m_lastSkySlots.blend;
    m_drawSky.blend = m_lastSkySlots.blend;

    m_cubemaps.setSky(irrA, prefA, revA);
    if (m_environment.skyBlend > 0.0f)
      m_cubemaps.setSkyB(irrB, prefB, revB);
    else
      m_cubemaps.setSkyB(nullptr, 0, -1);
  }
  if (m_environment.environmentMode != 0 || (m_environment.skyBlend > 0.0f && m_environment.environmentModeB != 0) ||
      !m_cubemaps.empty() || m_lightProbes.volumeCount() > 0 || !m_lightmaps.empty() || (ssrEnabled && !capture))
    m_ibl.ensureBrdf();
  if (gammaCorrect)
    skyColor = glm::pow(skyColor, glm::vec3(2.2f));
  m_drawSky.clearColor = skyColor;

  // Main pass - grouped by shader
  // A part given another shader (or a shader that was fixed) belongs to another batch
  if (resourceSystem.shaderRevision() != m_seenShaderRevision) {
    m_seenShaderRevision = resourceSystem.shaderRevision();
    m_batchesDirty = true;
  }
  if (m_batchesDirty) {
    rebuildRenderBatches(componentManager, resourceSystem);
  }

  // Whether this frame's lit passes get ambient occlusion or screen-space reflections (computed just before them)
  bool aoActive = false;
  bool ssrActive = false;
  const float renderWidth = static_cast<float>(renderer.getRenderWidth());
  const float renderHeight = static_cast<float>(renderer.getRenderHeight());

  const bool unbaked = m_cubemaps.empty() && m_lightProbes.volumeCount() == 0 && m_lightmaps.empty() && !m_lightHeatMap;
  auto litShader = [&](uint32_t handle) -> Shader & {
    return resourceSystem.getShader(unbaked ? resourceSystem.unbakedVariantOf(handle) : handle);
  };

  // The sun's shadow, the lamps' and where each cluster's lights are
  auto setLights = [&](const Shader &shader) {
    shader.setInt("useShadows", sunShadow.active ? 1 : 0);
    shader.setInt("cascadeCount", EngineConfig::SHADOW_CASCADES);
    shader.setVec3("viewForward", glm::normalize(camera.front));
    for (int cascade = 0; cascade < EngineConfig::SHADOW_CASCADES; ++cascade) {
      shader.setMat4(kCascadeUniforms[cascade].matrix, sunShadow.matrices[cascade]);
      shader.setFloat(kCascadeUniforms[cascade].split, sunShadow.splits[cascade]);
      shader.setFloat(kCascadeUniforms[cascade].texel, sunShadow.texels[cascade]);
    }
    shader.setTex("shadowMap", renderer.getDepthMap(), 4, GL_TEXTURE_2D_ARRAY);
    shader.setTex("pointShadowMaps", renderer.getPointShadowMap(), kPointShadowUnit, GL_TEXTURE_CUBE_MAP_ARRAY);
    shader.setInt("gammaCorrect", gammaCorrect ? 1 : 0);
    m_clusters.setUniforms(shader);
  };

  const float taaTextureBias =
      taa ? (kTaaTextureBias + (m_taa.upscaling() ? std::log2(static_cast<float>(renderer.getRenderWidth()) /
                                                              static_cast<float>(renderer.getViewWidth()))
                                                  : 0.0f))
          : 0.0f;
  // The probes the program in use has set (kNone: none), so a run of draws with the same ones sets them once
  uint32_t appliedProbes = Cubemaps::kNone;
  auto configureShader = [&](Shader &shader, bool receiveAo = false, bool receiveSsr = false) {
    shader.setInt("depthOnly", 0);
    shader.setInt("prepassWriteSurface", 0);
    shader.setFloat("textureBias", taaTextureBias);
    shader.setInt("aoTexture", kAmbientOcclusionUnit);
    shader.setInt("useAmbientOcclusion", receiveAo ? 1 : 0);
    if (receiveAo) {
      shader.setTex("aoTexture", m_ssao.texture(), kAmbientOcclusionUnit);
      shader.setVec2("aoTexel", glm::vec2(1.0f / renderWidth, 1.0f / renderHeight));
    }
    shader.setInt("ssrTexture", kSsrUnit);
    shader.setInt("useScreenReflections", receiveSsr ? 1 : 0);
    if (receiveSsr) {
      shader.setTex("ssrTexture", m_ssr.texture(), kSsrUnit, GL_TEXTURE_2D, false);
      shader.setVec2("ssrTexel", glm::vec2(1.0f / renderWidth, 1.0f / renderHeight));
    }
    shader.setMat4("view", view);
    shader.setMat4("projection", projection);
    shader.setVec3("viewPos", viewPos);
    setLights(shader);
    shader.setInt("jointOffset", -1);
    shader.setFloat("pointShadowTexel", 2.0f / static_cast<float>(EngineConfig::POINT_SHADOW_SIZE));
    shader.setInt("fogMode", m_environment.fogMode);
    if (m_environment.fogMode != 0) {
      shader.setVec3("fogColor", m_environment.fogColor);
      shader.setFloat("fogStart", m_environment.fogStart);
      shader.setFloat("fogFinish", m_environment.fogFinish);
      shader.setFloat("fogDensity", m_environment.fogDensity);
    }
    shader.setVec3("sceneAmbient", m_environment.ambient);
    shader.setInt("iblMode", m_environment.environmentMode);
    shader.setVec3("iblColor", m_environment.environmentColor);
    shader.setFloat("iblRotation", m_environment.environmentRotation);
    shader.setInt("iblModeB", m_environment.environmentModeB);
    shader.setVec3("iblColorB", m_environment.environmentColorB);
    shader.setFloat("iblRotationB", m_environment.environmentRotationB);
    shader.setFloat("skyBlend", m_environment.skyBlend);
    shader.setFloat("iblMaxLod", static_cast<float>(Ibl::kPrefilterLevels - 1));
    // The samplers always hold the right kinds of texture (black stand-ins when there is no environment or probe)
    shader.setTex("lightVolumes", m_lightProbes.texture(), kLightVolumeUnit, GL_TEXTURE_3D, false);
    m_lightProbes.apply(shader, viewPos);
    shader.setTex("lightmaps", m_lightmaps.texture(), kLightmapUnit, GL_TEXTURE_2D_ARRAY, false);
    m_lightmaps.apply(shader);
    shader.setTex("probeCubes", m_cubemaps.texture(), kProbeUnit, GL_TEXTURE_CUBE_MAP_ARRAY);
    shader.setTex("iblBrdf", m_ibl.brdfLut(), kBrdfUnit, GL_TEXTURE_2D, false);
    // No probe until a draw says which light it (applyProbes)
    shader.setInt("probeCount", 0);
    appliedProbes = Cubemaps::kNone;
    shader.setFloat("time", m_shaderTime); // only custom surface shaders have it

    shader.setInt("numLights", effectiveLightCount);
    shader.setFloat("noLightBlend", noLightBlend);
    shader.setInt("lightHeatMap", m_lightHeatMap && !capture ? 1 : 0);
  };

  // Alpha-to-coverage smooths the edges of cut-out surfaces (alpha-mask materials, custom shaders using cutBelow) in
  // the opaque pass when MSAA is on. Blending draws and see-through models never use it.
  bool opaquePass = true;
  bool coverageOn = false;
  auto applyMaterial = [&](Shader &shader, const Material &material, float opacity) {
    shader.setTex("material.diffuse", material.getDiffuse(), 0);
    shader.setTex("material.metallicRoughness", material.getMetallicRoughness(), 1);
    shader.setTex("material.occlusionMap", material.getOcclusion(), kOcclusionUnit);
    shader.setTex("material.normal", material.getNormal(), 3);
    shader.setInt("useNormalMap", material.getNormal() != 0 ? 1 : 0);
    shader.setTex("material.emission", material.getEmission(), 2);
    // Without a height map the sampler keeps whatever the unit holds: heightScale 0 never reads it
    if (material.getHeight() != 0 && material.getHeightScale() > 0.0f) {
      shader.setTex("heightMap", material.getHeight(), kHeightUnit, GL_TEXTURE_2D, false);
      shader.setFloat("heightScale", material.getHeightScale());
    } else {
      shader.setFloat("heightScale", 0.0f);
    }
    shader.setFloat("material.metallic", material.getMetallic());
    shader.setFloat("material.roughness", material.getRoughness());
    shader.setFloat("material.occlusionStrength", material.getOcclusionStrength());
    shader.setVec3("material.emissionColor", material.getEmissionColor());
    shader.setFloat("material.emissionStrength", material.getEmissionStrength());
    shader.setInt("useSolidDiffuseColor", material.hasDiffuseTexture() ? 0 : 1);
    shader.setVec3("solidDiffuseColor", material.getDiffuseColor());
    shader.setFloat("opacity", opacity);
    shader.setVec4("baseColorFactor", material.getBaseColorFactor());
    shader.setInt("alphaMode", static_cast<int>(material.getAlphaMode()));
    shader.setFloat("alphaCutoff", material.getAlphaCutoff());
    shader.setInt("doubleSided", material.isDoubleSided() ? 1 : 0);
    shader.setInt("unlit", material.isUnlit() ? 1 : 0);
    shader.setFloat("materialRefraction", material.getRefraction());
    bool cutout = material.getAlphaMode() == AlphaMode::Mask;
    if (resourceSystem.hasCustomShaders())
      if (const CustomShader *custom = resourceSystem.customShaderForHandle(material.getShaderHandle())) {
        applyShaderParams(shader, material, *custom, resourceSystem.getMaterial(0).getEmission());
        cutout = cutout || custom->code.cutout;
      }
    const bool coverage = cutout && opaquePass && opacity >= 1.0f && renderer.alphaToCoverageAvailable() && !capture;
    shader.setInt("alphaToCoverage", coverage ? 1 : 0);
    if (coverage != coverageOn) {
      coverageOn = coverage;
      renderer.setAlphaToCoverage(coverage);
    }
    renderer.setFaceCulling(!material.isDoubleSided());
  };

  // Blending parts are left to the transparent pass, even on opaque models
  const bool anyBlend = resourceSystem.hasBlendMaterials();
  auto isBlend = [&](uint32_t material) {
    return resourceSystem.getMaterial(material).getAlphaMode() == AlphaMode::Blend;
  };

  // The depth prepass draws the opaque parts with the same programs, stopping after what decides coverage
  // (depthOnly), so displacement from vertex(), skinning, instancing, alpha mask and discards match the lit pass.
  // When SSR is on, it also binds materials and writes view-space normals and roughness to attachment 1.
  bool depthPass = false;
  bool prepassWithSurface = false;
  const glm::mat3 prepassViewNormal = glm::mat3(view);
  // The lit pass's whole setup, then depthOnly: the programs' samplers (2D, the shadow array, the point-light cubes)
  // must be on their own units even when nothing is sampled, or a draw before the first lit pass of a program finds
  // them all on unit 0 with different types, which the driver refuses (GL_INVALID_OPERATION)
  auto configureDepth = [&](Shader &shader) {
    configureShader(shader);
    shader.setInt("depthOnly", 1);
    shader.setInt("prepassWriteSurface", prepassWithSurface ? 1 : 0);
    if (prepassWithSurface)
      shader.setMat3("prepassViewNormal", prepassViewNormal);
    // Depth alone skips most materials (bindMaterial): no height map left over from the last lit draw may step through
    // every one of them for nothing
    if (!prepassWithSurface)
      shader.setFloat("heightScale", 0.0f);
    shader.setFloat("time", m_shaderTime);
  };
  // Without SSR, only parts that can discard need their material in the prepass; with SSR, every opaque part binds its
  // material so normal maps, roughness maps and unlit flags match the lit pass.
  auto bindMaterial = [&](Shader &shader, const Material &material, float opacity) {
    if (depthPass && !prepassWithSurface && material.getAlphaMode() != AlphaMode::Mask &&
        !(resourceSystem.hasCustomShaders() && resourceSystem.customShaderForHandle(material.getShaderHandle()))) {
      renderer.setFaceCulling(!material.isDoubleSided());
      return;
    }
    applyMaterial(shader, material, opacity);
  };

  // The probes that light a thing, by its world bounds: none in the depth prepass and in a probe's own capture (first
  // bounce only), and the walk is skipped when the scene has no probes
  const bool probesWanted = !capture && !m_cubemaps.empty();
  auto selectProbes = [&](const Mesh &mesh, const glm::mat4 &modelMatrix) -> uint32_t {
    if (!probesWanted || depthPass)
      return Cubemaps::kNone;
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
    return m_cubemaps.select(center, mesh.getBoundsRadius() * maxScaleOf(modelMatrix));
  };
  auto applyProbes = [&](const Shader &shader, uint32_t selection) {
    if (selection == appliedProbes)
      return;
    appliedProbes = selection;
    m_cubemaps.apply(shader, selection);
  };

  // Per-draw path: shaders without instancing support and transparent models
  auto drawRange = [&](Shader &shader, Entity entity, uint32_t indexStart, uint32_t indexCount, uint32_t materialHandle,
                       float opacity, bool unseenToo = false) {
    const auto *transform = componentManager.tryGet<Transform>(entity);
    const auto *model = componentManager.tryGet<Model>(entity);
    if (!transform || !model)
      return;

    const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
    glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    if (!unseenToo && !isMeshVisible(frustum, mesh, modelMatrix)) {
      if (!depthPass)
        ++m_culledCount;
      return;
    }
    if (!unseenToo && isOccluded(entity))
      return;

    applyProbes(shader, selectProbes(mesh, modelMatrix));
    shader.setInt("useInstancing", 0);
    shader.setMat4("MVP", projection * view * modelMatrix);
    shader.setMat4("model", modelMatrix);
    shader.setMat3("normalMatrix", calculateNormalMatrix(modelMatrix));
    shader.setVec4("lightmapPlace", m_lightmaps.surfaceOf(entity));
    bindMaterial(shader, resourceSystem.getMaterial(materialHandle), opacity);
    const int jointOffset = jointOffsetOf(entity);
    if (jointOffset >= 0)
      shader.setInt("jointOffset", jointOffset);

    renderer.drawIndexRange(mesh, indexStart, indexCount);
    if (jointOffset >= 0)
      shader.setInt("jointOffset", -1);
  };

  auto drawTerrains = [&] {
    if (m_terrains.empty())
      return;
    const uint32_t terrainHandle =
        resourceSystem.litVariant(unbaked ? LitVariant::NoBakedTerrain : LitVariant::Terrain);
    if (!terrainHandle)
      return;
    Shader &shader = resourceSystem.getShader(terrainHandle);
    shader.use();
    if (depthPass)
      configureDepth(shader);
    else
      configureShader(shader, aoActive, ssrActive);
    shader.setFloat("opacity", 1.0f);
    shader.setInt("alphaMode", 0);
    shader.setInt("alphaToCoverage", 0);
    shader.setInt("doubleSided", 0);
    shader.setInt("unlit", 0);
    if (coverageOn) {
      coverageOn = false;
      renderer.setAlphaToCoverage(false);
    }
    renderer.setFaceCulling(true);
    m_terrains.draw(shader, renderer, componentManager, {viewPos, frustum.planes, terrainDetail()}, false);
  };

  auto drawDecals = [&] {
    if (m_capturing || m_decals.batches().empty())
      return;
    const GLuint vao = m_decals.vertexArray();
    const uint32_t decalHandle = resourceSystem.litVariant(unbaked ? LitVariant::NoBakedDecal : LitVariant::Decal);
    if (!decalHandle)
      return;
    Shader &shader = resourceSystem.getShader(decalHandle);
    shader.use();
    configureShader(shader, aoActive);
    shader.setInt("useInstancing", 0);
    shader.setFloat("decalTime", m_decals.now());
    const Material &plain = resourceSystem.getMaterial(0);
    applyMaterial(shader, plain, 1.0f);
    shader.setVec3("solidDiffuseColor", glm::vec3(1.0f));
    shader.setVec4("baseColorFactor", glm::vec4(1.0f));
    shader.setInt("alphaMode", static_cast<int>(AlphaMode::Blend));
    shader.setInt("unlit", 0);
    renderer.beginTransparentPass();
    for (const Decals::Batch &batch : m_decals.batches()) {
      const auto *transform = componentManager.tryGet<Transform>(batch.entity);
      const auto *model = componentManager.tryGet<Model>(batch.entity);
      const bool ground = componentManager.has<Terrain>(batch.entity);
      if (!transform || (!model && !ground) || isHidden(componentManager, batch.entity) || isOccluded(batch.entity) ||
          (model && !ground && (leftOut(*model) || drawnAsImpostor(*model) || model->opacity < kSoftOpacityEnter)))
        continue;
      const glm::mat4 modelMatrix = ground ? glm::translate(glm::mat4(1.0f), transform->position)
                                           : transformSystem.calculateModelMatrix(*transform);
      const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(batch.center, 1.0f));
      const float radius = batch.radius * maxScaleOf(modelMatrix);
      // On an animated model: wherever the bones took it, it is drawn when the model is
      const int jointOffset = batch.skinned ? jointOffsetOf(batch.entity) : -1;
      if ((batch.skinned && jointOffset < 0) || (!batch.skinned && !frustum.intersectsSphere(center, radius)))
        continue;
      shader.setInt("jointOffset", jointOffset);
      applyProbes(shader, ground || !probesWanted
                              ? Cubemaps::kNone
                              : selectProbes(resourceSystem.getMesh(model->meshHandle), modelMatrix));
      shader.setMat4("MVP", projection * view * modelMatrix);
      shader.setMat4("model", modelMatrix);
      shader.setMat3("normalMatrix", calculateNormalMatrix(modelMatrix));
      shader.setVec4("lightmapPlace", m_lightmaps.surfaceOf(batch.entity));
      shader.setInt("useSolidDiffuseColor", batch.texture ? 0 : 1);
      shader.setTex("material.diffuse", batch.texture ? batch.texture : plain.getDiffuse(), 0);
      shader.setTex("material.normal", batch.normalMap, 3);
      shader.setInt("useNormalMap", batch.normalMap ? 1 : 0);
      shader.setFloat("material.roughness", batch.roughness);
      shader.setFloat("material.metallic", batch.metallic);
      shader.setInt("doubleSided", batch.bothSides ? 1 : 0);
      renderer.setFaceCulling(!batch.bothSides);
      const bool multiply = batch.blend == DecalBlend::Multiply;
      shader.setInt("decalMultiply", multiply ? 1 : 0);
      if (multiply)
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
      else
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      renderer.drawTriangles(vao, batch.first, batch.count);
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    shader.setInt("jointOffset", -1);
    renderer.endTransparentPass();
    renderer.setFaceCulling(true);
  };

  // See m_impostorsExpected: the pictures of one of the scene's models, and a part of one for each shader they use
  struct Pictures : Impostors { // for this frame only
    ~Pictures() { shutdown(); }
  } warmImpostors;
  const Impostors::Atlas *warmAtlas = nullptr;
  std::vector<TransparentDraw> warmMeshes;
  const int warmFor = renderer.getMsaa() * 8 + (unbaked ? 4 : 0) + (m_ssaoEnabled ? 2 : 0) + (ssrEnabled ? 1 : 0);
  if (m_impostorsExpected && m_impostorsEnabled && m_lodBias > 0.0f && projection[3][3] != 1.0f && !capture &&
      !m_impostorsWarmedFor.count(warmFor)) {
    const uint32_t captureHandle = resourceSystem.litVariant(LitVariant::ImpostorCapture);
    warmImpostors.beginFrame();
    componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
      const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
      if (!captureHandle || model.impostor == ImpostorMode::No || !model.lod || mesh.isSkinned() ||
          !componentManager.tryGet<Transform>(entity))
        return;
      if (!warmAtlas)
        warmAtlas = warmImpostors.captureNow(model, resourceSystem.getShader(captureHandle), renderer, resourceSystem);
      forEachDrawRange(
          mesh, model, 0, true, [](uint32_t) { return true; },
          [&](uint32_t start, uint32_t, uint32_t material) {
            const uint32_t standard = resourceSystem.getMaterial(material).getShaderHandle();
            const uint32_t handle = unbaked ? resourceSystem.unbakedVariantOf(standard) : standard;
            if (std::none_of(warmMeshes.begin(), warmMeshes.end(),
                             [&](const TransparentDraw &each) { return each.shaderHandle == handle; }))
              warmMeshes.push_back({entity, start, 3, material, 0.0f, 0.5f, handle});
          });
    });
    if (warmAtlas) {
      m_impostorsWarmedFor.insert(warmFor);
      ++m_impostorWarmUps;
    } else {
      m_impostorsExpected = false; // none can have pictures after all: not looked for again until more is loaded
    }
  }

  // Far models, as pictures of themselves; or, with `fading`, those that still let their mesh through (impostorFade)
  auto drawImpostors = [&](bool fading) {
    if (m_capturing || (m_impostorModels.empty() && !warmAtlas))
      return;
    const uint32_t impostorHandle =
        resourceSystem.litVariant(unbaked ? LitVariant::NoBakedImpostor : LitVariant::Impostor);
    if (!impostorHandle)
      return;
    Shader &shader = resourceSystem.getShader(impostorHandle);
    shader.use();
    if (depthPass)
      configureDepth(shader);
    else
      configureShader(shader, aoActive, !fading && ssrActive);
    shader.setFloat("LightmapCode", -1.0f);
    shader.setFloat("opacity", 1.0f);
    shader.setInt("alphaMode", static_cast<int>(AlphaMode::Mask));
    shader.setFloat("alphaCutoff", 0.5f);
    shader.setInt("doubleSided", 0);
    shader.setInt("unlit", 0);
    const bool coverage = opaquePass && renderer.alphaToCoverageAvailable();
    shader.setInt("alphaToCoverage", coverage ? 1 : 0);
    if (coverage != coverageOn) {
      coverageOn = coverage;
      renderer.setAlphaToCoverage(coverage);
    }
    renderer.setFaceCulling(false);

    const Impostors::Atlas *atlas = nullptr;
    uint32_t probes = Cubemaps::kNone;
    int fade = kFadeSteps;
    m_impostorInstances.clear();
    auto flush = [&] {
      if (m_impostorInstances.empty())
        return;
      applyProbes(shader, probes);
      shader.setFloat("opacity", std::min(static_cast<float>(fade) / kSolidFade, 1.0f));
      m_impostors.draw(*atlas, shader, renderer, m_impostorInstances);
      m_impostorInstances.clear();
    };
    for (const ImpostorModel &each : m_impostorModels) {
      if (fading != (each.fade < kSolidFade))
        continue;
      const auto *transform = componentManager.tryGet<Transform>(each.entity);
      const auto *model = componentManager.tryGet<Model>(each.entity);
      if (!transform || !model)
        continue;
      const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
      const glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
      if (!isMeshVisible(frustum, mesh, modelMatrix)) {
        if (!depthPass && !fading) // a fading one's mesh is counted instead
          ++m_culledCount;
        continue;
      }
      if (isOccluded(each.entity))
        continue;
      const uint32_t selection = selectProbes(mesh, modelMatrix);
      if (each.atlas != atlas || selection != probes || (fading && each.fade != fade))
        flush();
      fade = each.fade;
      atlas = each.atlas;
      probes = selection;
      m_impostorInstances.push_back({modelMatrix, calculateNormalMatrix(modelMatrix)});
    }
    flush();
    if (warmAtlas) {
      const NothingDrawn unseen;
      applyProbes(shader, Cubemaps::kNone);
      m_impostorInstances.assign(1, {glm::mat4(1.0f), glm::mat3(1.0f)});
      m_impostors.draw(*warmAtlas, shader, renderer, m_impostorInstances);
      m_impostorInstances.clear();
    }
    renderer.setFaceCulling(true);
  };

  // The cut-out parts drawOpaque left for last: their depth alone, then lit only where that is the nearest
  auto drawCutOuts = [&] {
    auto sameRun = [](const InstanceItem &a, const InstanceItem &b) {
      return a.meshHandle == b.meshHandle && a.indexStart == b.indexStart && a.indexCount == b.indexCount &&
             a.materialHandle == b.materialHandle && a.probes == b.probes;
    };
    for (const bool lit : {false, true}) {
      if (lit) {
        glDepthFunc(GL_EQUAL);
        glDepthMask(GL_FALSE);
      } else {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
      }
      for (auto &[shaderHandle, items] : m_cutOutItems) {
        if (items.empty())
          continue;
        Shader &shader = litShader(shaderHandle);
        shader.use();
        if (lit)
          configureShader(shader, aoActive, ssrActive);
        else
          configureDepth(shader);
        shader.setInt("useInstancing", 1);
        m_instanceItems.swap(items);
        drawInstanceRuns(sameRun, [&](const InstanceItem &first, int count) {
          if (lit)
            applyProbes(shader, first.probes);
          bindMaterial(shader, resourceSystem.getMaterial(first.materialHandle), 1.0f);
          if (lit) { // the depth there is already only of what is not cut out
            shader.setFloat("alphaCutoff", -1.0f);
            shader.setInt("alphaToCoverage", 0);
            if (coverageOn) {
              coverageOn = false;
              renderer.setAlphaToCoverage(false);
            }
          }
          renderer.drawIndexRangeInstanced(resourceSystem.getMesh(first.meshHandle), first.indexStart, first.indexCount,
                                           count);
        });
        m_instanceItems.swap(items);
      }
      glDepthFunc(GL_LESS);
      glDepthMask(GL_TRUE);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
  };

  // The opaque parts, grouped by shader: once into the depth prepass, once lit
  auto drawOpaque = [&] {
    for (auto &[shaderHandle, items] : m_cutOutItems)
      items.clear();
    const bool cutOutsLast = m_cutOutDepthFirst && !depthPass;
    for (auto &[shaderHandle, batch] : m_renderBatches) {
      Shader &shader = litShader(shaderHandle);
      shader.use();
      if (depthPass)
        configureDepth(shader);
      else
        configureShader(shader, aoActive, ssrActive);

      // Parts drawn by this batch: same shader, not blending. A single-part entity is only in its shader's batch,
      // so it needs no check unless some material blends.
      const uint32_t batchShader = shaderHandle;
      auto includeOpaque = [&](uint32_t material) {
        const Material &m = resourceSystem.getMaterial(material);
        return m.getShaderHandle() == batchShader && m.getAlphaMode() != AlphaMode::Blend;
      };

      if (!shader.supportsInstancing()) {
        for (Entity entity : batch) {
          const auto *model = componentManager.tryGet<Model>(entity);
          if (!model || leftOut(*model) || drawnAsImpostor(*model))
            continue;
          const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
          forEachDrawRange(mesh, *model, drawLevel(*model, mesh), !anyBlend, includeOpaque,
                           [&](uint32_t start, uint32_t count, uint32_t material) {
                             drawRange(shader, entity, start, count, material, 1.0f);
                           });
        }
        continue;
      }

      // A custom shader cuts out what it wants, so its parts are drawn as the others
      std::vector<InstanceItem> *cutOuts = nullptr;
      if (cutOutsLast && !(resourceSystem.hasCustomShaders() && resourceSystem.customShaderForHandle(shaderHandle))) {
        auto found = std::find_if(m_cutOutItems.begin(), m_cutOutItems.end(),
                                  [&](const auto &each) { return each.first == batchShader; });
        if (found == m_cutOutItems.end())
          found = m_cutOutItems.insert(found, {batchShader, {}});
        cutOuts = &found->second;
      }

      // Opaque draws of the same mesh range with the same material go out as one instanced call; skinned models
      // too, each instance with where its pose starts in the joint buffer
      const CustomShader *batchCustom =
          resourceSystem.hasCustomShaders() ? resourceSystem.customShaderForHandle(shaderHandle) : nullptr;
      const bool batchHasVertexMotion = batchCustom && batchCustom->code.hasVertex;
      const uint32_t batchMotionShader =
          taa && !depthPass && batchHasVertexMotion ? resourceSystem.customMotionHandle(shaderHandle) : 0;
      m_instanceItems.clear();
      for (Entity entity : batch) {
        auto *transform = componentManager.tryGet<Transform>(entity);
        auto *model = componentManager.tryGet<Model>(entity);
        if (!transform || !model || leftOut(*model) || drawnAsImpostor(*model))
          continue;

        const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
        glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
        if (!isMeshVisible(frustum, mesh, modelMatrix)) {
          if (!depthPass)
            ++m_culledCount;
          continue;
        }
        if (isOccluded(entity))
          continue;

        const InstanceData instance{modelMatrix, calculateNormalMatrix(modelMatrix), jointOffsetOf(entity),
                                    m_lightmaps.surfaceOf(entity)};
        InstanceData motion;
        const bool moved = taa && !depthPass &&
                           movedSinceLastFrame(entity, modelMatrix, instance.jointOffset, motion, batchHasVertexMotion);
        const uint32_t probes = selectProbes(mesh, modelMatrix);
        forEachDrawRange(mesh, *model, drawLevel(*model, mesh), !anyBlend, includeOpaque,
                         [&](uint32_t start, uint32_t count, uint32_t material) {
                           const bool cutOut =
                               cutOuts && resourceSystem.getMaterial(material).getAlphaMode() == AlphaMode::Mask;
                           auto &items = cutOut ? *cutOuts : m_instanceItems;
                           items.push_back({model->meshHandle, start, count, material, probes, instance});
                           if (moved)
                             m_movingItems.push_back({model->meshHandle, start, count,
                                                      batchMotionShader ? material : 0u, batchMotionShader, motion});
                         });
      }

      shader.setInt("useInstancing", 1);
      drawInstanceRuns(
          [](const InstanceItem &a, const InstanceItem &b) {
            return a.meshHandle == b.meshHandle && a.indexStart == b.indexStart && a.indexCount == b.indexCount &&
                   a.materialHandle == b.materialHandle && a.probes == b.probes;
          },
          [&](const InstanceItem &first, int count) {
            applyProbes(shader, first.probes);
            bindMaterial(shader, resourceSystem.getMaterial(first.materialHandle), 1.0f);
            renderer.drawIndexRangeInstanced(resourceSystem.getMesh(first.meshHandle), first.indexStart,
                                             first.indexCount, count);
          });
    }
    // Last: what is cut out costs most where it is drawn and then hidden
    drawTerrains();
    drawCutOuts();
    drawImpostors(false);
  };

  // Depth prepass (shared by SSAO, SSR, and transparent refraction), followed by AO and SSR before the lit passes.
  // With SSR off and no refracting transparent material, no surface attachment or extra pass is allocated.
  ssao = ssao.clamped();
  ssr = ssr.clamped();
  const bool aoWanted = m_ssaoEnabled && ssao.intensity > 0.0f && !capture;
  const bool ssrWanted = ssrEnabled && ssr.intensity > 0.0f && !capture;
  auto wantsRefraction = [&](uint32_t materialHandle) {
    const Material &mat = resourceSystem.getMaterial(materialHandle);
    if (mat.getRefraction() > 0.0f)
      return true;
    if (resourceSystem.hasCustomShaders())
      if (const CustomShader *custom = resourceSystem.customShaderForHandle(mat.getShaderHandle()))
        if (custom->code.usesRefraction)
          return true;
    return false;
  };
  bool refractionPrepassWanted = false;
  if (!capture && !ssrWanted) {
    componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
      if (refractionPrepassWanted)
        return;
      // What rules out nearly every model comes first: this runs over all of them each frame
      const int impostor = impostorFade(model);
      const bool fading = impostor >= kSolidFade && impostor < kFadeSteps;
      const bool transparentModel = fading || model.opacity < kSoftOpacityEnter;
      if (!transparentModel && !anyBlend)
        return;
      const bool refracts = std::any_of(model.materialHandles.begin(), model.materialHandles.end(), [&](uint32_t mat) {
        return (transparentModel || isBlend(mat)) && wantsRefraction(mat);
      });
      if (refracts && !isHidden(componentManager, entity) && !leftOut(model) && !isOccluded(entity))
        refractionPrepassWanted = true;
    });
  }
  if (!ssrWanted && !capture) {
    if (m_ssr.hasResources())
      m_ssr.shutdown();
    if (m_depthPrepass.surfaceTexture() != 0)
      m_depthPrepass.releaseSurface();
  }
  bool prepassRanThisFrame = false;
  if (aoWanted || ssrWanted || refractionPrepassWanted) {
    prepassRanThisFrame = true;
    if (aoWanted) {
      PROFILE_GPU("ssao");
      {
        PROFILE_GPU("depth prepass");
        // Only as large as the AO, unless reflections or refraction read it too
        const glm::ivec2 renderSize(renderer.getRenderWidth(), renderer.getRenderHeight());
        const glm::ivec2 size =
            ssrWanted || refractionPrepassWanted ? renderSize : Ssao::sizeFor(renderSize.x, renderSize.y, ssao);
        m_depthPrepass.begin(size.x, size.y, ssrWanted);
        depthPass = true;
        prepassWithSurface = ssrWanted;
        // The prepass's depth is single-sample: cut-out edges are cut hard there, not smoothed by alpha-to-coverage
        opaquePass = false;
        drawOpaque();
        opaquePass = true;
        prepassWithSurface = false;
        depthPass = false;
      }
      {
        PROFILE_GPU("ao");
        m_ssao.compute(m_depthPrepass.depthTexture(), m_depthPrepass.width(), renderer.getRenderWidth(),
                       renderer.getRenderHeight(), projection, ssao, taa ? m_taa.frame() : 0);
        aoActive = true;
      }
    } else {
      PROFILE_GPU("depth prepass");
      m_depthPrepass.begin(renderer.getRenderWidth(), renderer.getRenderHeight(), ssrWanted);
      depthPass = true;
      prepassWithSurface = ssrWanted;
      opaquePass = false;
      drawOpaque();
      opaquePass = true;
      prepassWithSurface = false;
      depthPass = false;
    }
    if (ssrWanted) {
      Ssr::Inputs inputs;
      inputs.depthTexture = m_depthPrepass.depthTexture();
      inputs.surfaceTexture = m_depthPrepass.surfaceTexture();
      inputs.prevColorTexture = renderer.sceneColorTexture();
      inputs.sceneGeneration = renderer.postProcess().sceneColorGeneration();
      inputs.width = renderer.getRenderWidth();
      inputs.height = renderer.getRenderHeight();
      inputs.camera = cameraEntity;
      inputs.frame = taa ? m_taa.frame() : 0;
      inputs.nearPlane = EngineConfig::CAMERA_NEAR;
      inputs.view = view;
      inputs.projection = projection;
      inputs.unjitteredProjection = unjitteredProjection;
      m_ssr.compute(inputs, ssr);
      ssrActive = m_ssr.texture() != 0;
    }
  }

  // The lit passes: opaque, the sky, then transparent surfaces blended over it. Into the HDR scene target, or for a
  // probe's capture one face of its cube.
  auto drawLit = [&] {
    {
      PROFILE_GPU("opaque");
      opaquePass = true;
      drawOpaque();
      opaquePass = false;
      if (coverageOn) {
        coverageOn = false;
        renderer.setAlphaToCoverage(false);
      }
    }

    // The sky fills what the opaque geometry left empty; transparent surfaces then blend over it
    {
      PROFILE_GPU("sky");
      drawSkybox(resourceSystem, view, projection, gammaCorrect);
    }
    {
      PROFILE_GPU("decals");
      drawDecals();
    }
    if (warmAtlas || std::any_of(m_impostorModels.begin(), m_impostorModels.end(),
                                 [](const ImpostorModel &each) { return each.fade < kSolidFade; })) {
      renderer.beginTransparentPass();
      drawImpostors(true);
      renderer.endTransparentPass();
    }

    PROFILE_GPU("transparent");

    std::vector<TransparentDraw> softDraws;
    std::vector<TransparentDraw> transparentDraws;

    componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
      const int impostor = impostorFade(model);
      const bool fading = impostor >= kSolidFade && impostor < kFadeSteps; // out, over its impostor
      const bool transparentModel = fading || model.opacity < kSoftOpacityEnter;
      if (isHidden(componentManager, entity) || leftOut(model) || (!transparentModel && !anyBlend) ||
          isOccluded(entity))
        return;

      const auto &transform = componentManager.get<Transform>(entity);
      const float distance = glm::length(camera.position - transform.position);
      const float opacity = fading ? 2.0f * (1.0f - model.impostorFade) : model.opacity;
      auto &draws = fading || (transparentModel && model.opacity >= kSoftOpacityExit) ? softDraws : transparentDraws;

      // Transparent models draw every part here; opaque models only their blending parts
      auto include = [&](uint32_t material) { return transparentModel || isBlend(material); };
      const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
      forEachDrawRange(mesh, model, drawLevel(model, mesh), transparentModel, include,
                       [&](uint32_t start, uint32_t count, uint32_t material) {
                         draws.push_back({entity, start, count, material, distance, opacity,
                                          resourceSystem.getMaterial(material).getShaderHandle()});
                       });
    });

    auto wantsTransparentSsr = [&](uint32_t materialHandle) {
      if (!ssrWanted)
        return false;
      const Material &mat = resourceSystem.getMaterial(materialHandle);
      if (!mat.screenReflections() || mat.isUnlit())
        return false;
      if (resourceSystem.hasCustomShaders())
        if (const CustomShader *custom = resourceSystem.customShaderForHandle(mat.getShaderHandle()))
          if (!custom->code.screenReflections)
            return false;
      return true;
    };

    auto renderSorted = [&](std::vector<TransparentDraw> &draws, void (Renderer::*begin)(), void (Renderer::*end)(),
                            GLuint opaqueCopy) {
      if (draws.empty())
        return;

      std::sort(draws.begin(), draws.end(), [](const TransparentDraw &a, const TransparentDraw &b) {
        return sortKey(a.distance) > sortKey(b.distance);
      });

      const glm::vec4 ssrProjInfo(1.0f / projection[0][0], 1.0f / projection[1][1], projection[2][2], projection[3][2]);
      (renderer.*begin)();
      for (const auto &draw : draws) {
        const bool useTssr = !capture && opaqueCopy != 0 && wantsTransparentSsr(draw.materialHandle);
        const bool useRefr = !capture && opaqueCopy != 0 && wantsRefraction(draw.materialHandle);
        const bool useTransparentVariant = useTssr || useRefr;
        const uint32_t handle =
            useTransparentVariant ? resourceSystem.transparentVariantOf(draw.shaderHandle, unbaked)
                                  : (unbaked ? resourceSystem.unbakedVariantOf(draw.shaderHandle) : draw.shaderHandle);
        Shader &shader = resourceSystem.getShader(handle);
        shader.use();
        configureShader(shader);
        if (useTransparentVariant) {
          shader.setTex("opaqueColorTexture", opaqueCopy, kSsrUnit, GL_TEXTURE_2D, false);
          shader.setTex("opaqueDepthTexture", m_depthPrepass.depthTexture(), kAmbientOcclusionUnit, GL_TEXTURE_2D,
                        false);
          shader.setInt("useTransparentSsr", useTssr ? 1 : 0);
          shader.setInt("useRefraction", useRefr ? 1 : 0);
          shader.setVec4("ssrProjInfo", ssrProjInfo);
          shader.setVec2("ssrTexel", glm::vec2(1.0f / renderWidth, 1.0f / renderHeight));
          shader.setFloat("ssrMaxDistance", ssr.maxDistance);
          shader.setFloat("ssrThickness", ssr.thickness);
          shader.setFloat("ssrMaxRoughness", ssr.maxRoughness);
          shader.setFloat("ssrIntensity", ssr.intensity);
          shader.setFloat("ssrNearPlane", EngineConfig::CAMERA_NEAR);
          shader.setMat4("ssrView", view);
          shader.setMat4("ssrProjection", projection);
          shader.setMat3("ssrViewNormal", glm::mat3(view));
        }
        drawRange(shader, draw.entity, draw.indexStart, draw.indexCount, draw.materialHandle, draw.opacity);
      }
      (renderer.*end)();
    };

    GLuint opaqueCopy = 0;
    if (!capture && prepassRanThisFrame && m_depthPrepass.depthTexture() != 0) {
      auto needsCopy = [&](const std::vector<TransparentDraw> &draws) {
        return std::any_of(draws.begin(), draws.end(), [&](const TransparentDraw &d) {
          return wantsTransparentSsr(d.materialHandle) || wantsRefraction(d.materialHandle);
        });
      };
      if (needsCopy(softDraws) || needsCopy(transparentDraws)) {
        opaqueCopy = m_ssr.copyOpaqueColor(renderer.postProcess().sceneFramebuffer(), renderer.getRenderWidth(),
                                           renderer.getRenderHeight());
        ++m_opaqueCopyCount;
      }
    }

    renderSorted(softDraws, &Renderer::beginSoftTransparentPass, &Renderer::endSoftTransparentPass, opaqueCopy);
    if (warmAtlas) { // the meshes that fade out over their impostors
      const NothingDrawn unseen;
      renderer.beginSoftTransparentPass();
      for (const TransparentDraw &draw : warmMeshes) {
        Shader &shader = resourceSystem.getShader(draw.shaderHandle);
        shader.use();
        configureShader(shader);
        drawRange(shader, draw.entity, draw.indexStart, draw.indexCount, draw.materialHandle, draw.opacity, true);
      }
      renderer.endSoftTransparentPass();
      renderer.setFaceCulling(true);
    }
    renderSorted(transparentDraws, &Renderer::beginTransparentPass, &Renderer::endTransparentPass, opaqueCopy);
    renderer.setFaceCulling(true); // a double-sided material may have turned it off
  };

  if (capture) {
    // The six faces of the cube around the probe, lit as the main view is (shadows, sky, transparency) but with no
    // ambient occlusion, no post-processing, no particles and no probes: first bounce only, in linear HDR
    const auto start = std::chrono::steady_clock::now();
    TextureUploader::pump(static_cast<size_t>(-1)); // streamed textures complete: the capture is of the sharp scene
    const int size = capture->resolution;
    GLint previousFramebuffer = 0, previousViewport[4] = {};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv(GL_VIEWPORT, previousViewport);
    GLboolean wasDepthTest = glIsEnabled(GL_DEPTH_TEST), wasBlend = glIsEnabled(GL_BLEND),
              wasScissor = glIsEnabled(GL_SCISSOR_TEST);
    GLint previousCube = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previousCube);

    GLuint cube = 0, depth = 0, framebuffer = 0;
    const int levels = static_cast<int>(std::log2(static_cast<float>(size))) + 1;
    glGenTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    for (int level = 0; level < levels; ++level)
      for (int face = 0; face < 6; ++face)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGBA16F, std::max(size >> level, 1),
                     std::max(size >> level, 1), 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size, size);
    glGenFramebuffers(1, &framebuffer);

    const glm::mat4 faceProjection =
        glm::perspective(glm::radians(90.0f), 1.0f, EngineConfig::CAMERA_NEAR, EngineConfig::CAMERA_FAR);
    bool complete = true;
    for (int face = 0; face < 6; ++face) {
      camera.front = kCubeFaceDirections[face];
      view = glm::lookAt(capture->position, capture->position + kCubeFaceDirections[face], kCubeFaceUps[face]);
      projection = faceProjection;
      viewPos = capture->position;
      frustum = Frustum(projection * view);
      sunShadow = DirectionalShadow();
      if (shadowsEnabled) {
        PROFILE_GPU("sun shadow");
        sunShadow =
            renderDirectionalShadow(componentManager, resourceSystem, transformSystem, lightSystem, camera, view, 1.0f);
      }

      glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, cube, 0);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
      if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        complete = false;
        break;
      }
      glViewport(0, 0, size, size);
      glEnable(GL_DEPTH_TEST);
      glDepthMask(GL_TRUE);
      glDepthFunc(GL_LESS);
      glDisable(GL_BLEND);
      glDisable(GL_SCISSOR_TEST);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glClearColor(skyColor.r, skyColor.g, skyColor.b, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      buildClusters(size, size);
      drawLit();
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);
    if (!wasDepthTest)
      glDisable(GL_DEPTH_TEST);
    if (wasBlend)
      glEnable(GL_BLEND);
    if (wasScissor)
      glEnable(GL_SCISSOR_TEST);
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteRenderbuffers(1, &depth);

    if (complete) {
      // The same two steps as the sky's: its diffuse light as spherical harmonics, its reflections pre-filtered
      glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
      glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
      capture->result.sh = m_ibl.irradianceSh(cube, size);
      const GLuint prefiltered = m_ibl.prefilterCube(cube, size);
      capture->result.texels = Cubemaps::readCube(prefiltered);
      glDeleteTextures(1, &prefiltered);
      capture->ok = capture->result.valid();
    } else {
      LOG_W("[Probes] The capture target is incomplete (%d x %d): no probe data", size, size);
    }
    glDeleteTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(previousCube));
    m_lastCaptureMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return;
  }
  {
    PROFILE_GPU("scene");
    renderer.beginScene(skyColor);
    drawLit();
    if (m_editorGridEnabled && m_editorGridShader) {
      PROFILE_GPU("grid");
      drawEditorGrid(resourceSystem, view, projection, camera.position, gammaCorrect);
    }
  }

  // Over the lit scene, reading how deep it is: the lit air, then this frame gathered with the ones before it
  if (m_environment.air.enabled || taa)
    renderer.postProcess().resolveSamples(true);
  if (m_environment.air.enabled) {
    PROFILE_GPU("volumetric fog");
    VolumetricFogRenderer::View fogView;
    fogView.view = view;
    fogView.projection = projection;
    fogView.position = viewPos;
    fogView.depth = renderer.sceneDepthTexture();
    fogView.width = renderer.getRenderWidth();
    fogView.height = renderer.getRenderHeight();
    fogView.sceneFramebuffer = renderer.postProcess().sceneColorFramebuffer();
    fogView.emptyVao = renderer.postProcess().emptyVao();
    fogView.ambient = m_environment.ambient;
    if (m_environment.environmentMode == 1) {
      fogView.ambient += m_environment.environmentColor;
    } else if (m_environment.environmentMode == 2) {
      glm::vec3 sky(0.0f);
      for (int face = 0; face < 6; ++face)
        sky += m_ibl.irradianceFaceAverage(face) / 6.0f;
      fogView.ambient += sky * m_environment.environmentColor;
    }
    fogView.frame = taa ? m_taa.frame() : 0;
    m_fog.draw(fogView, m_environment.air, m_fogQuality, setLights);
  }
  if (taa) {
    PROFILE_GPU("taa");
    m_taa.beginMotion(renderer.sceneDepthTexture());
    if (!m_movingItems.empty())
      drawMotion(resourceSystem, renderer.sceneDepthTexture());
    renderer.postProcess().replaceScene(
        m_taa.resolve(renderer.sceneColorTexture(), renderer.sceneDepthTexture(), renderer.postProcess().emptyVao()),
        m_taa.historyWidth(), m_taa.historyHeight());
    glEnable(GL_DEPTH_TEST);
    m_beforeJointTexels.swap(m_jointTexels);
    m_beforeJointOffsets.swap(m_jointOffsets);
    m_beforeShaderTime = m_shaderTime;
    // Those that are gone, or have not been seen for long
    if (m_drawnModels.size() > 1024 && m_taa.frame() % 256 == 0)
      for (auto each = m_drawnModels.begin(); each != m_drawnModels.end();)
        each = each->second.frame < m_taa.frame() - 1 ? m_drawnModels.erase(each) : std::next(each);
  }

  // Lit geometry is done: tone mapped into the display target, where particles draw in display space
  PostProcess::Settings post;
  post.bloom = state.isToggled(Toggle::Bloom);
  post.bloomStrength = EngineConfig::BLOOM_STRENGTH;
  post.bloomThreshold = EngineConfig::BLOOM_THRESHOLD;
  post.gammaCorrect = gammaCorrect;
  renderer.applyAntialiasing(post);
  if (taa)
    post.fsr = false; // TAAU replaces FSR upscaling when TAA is on; sharpening uses m_taaSharpness
  post.sharpening = taa ? m_taaSharpness : 0.0f;
  const bool showAo = aoActive && m_ssaoDebugView;
  const bool showSsr = !showAo && ssrActive && m_ssrDebugView;
  const bool showDebug = showAo || showSsr;
  const bool particles =
      systemManager.hasSystem<ParticleSystem>() && systemManager.getSystem<ParticleSystem>().anyVisible();
  const bool trails = systemManager.hasSystem<TrailSystem>() && systemManager.getSystem<TrailSystem>().anyVisible();
  post.drawnOver = showDebug || particles || trails;
  if (showDebug)
    post.bloom = false;
  {
    PROFILE_GPU("resolve");
    renderer.resolveScene(resourceSystem.getShader(m_tonemapShader), post);
    if (showAo) {
      renderer.bindDisplayTarget();
      m_ssao.drawDebug();
    } else if (showSsr) {
      renderer.bindDisplayTarget();
      m_ssr.drawDebug();
    }
  }

  if (!showDebug && post.drawnOver) {
    PROFILE_GPU("particles");
    if (particles)
      systemManager.getSystem<ParticleSystem>().render(systemManager);
    if (trails)
      systemManager.getSystem<TrailSystem>().render(systemManager);
  }

  // Bloom of the HDR scene added onto the screen
  PostProcess::Shaders shaders;
  shaders.bloomDownsample = &resourceSystem.getShader(m_bloomDownsampleShader);
  shaders.bloomUpsample = &resourceSystem.getShader(m_bloomUpsampleShader);
  shaders.tonemap = &resourceSystem.getShader(m_tonemapShader);
  shaders.composite = &resourceSystem.getShader(m_compositeShader);
  shaders.fxaa = &resourceSystem.getShader(m_fxaaShader);
  shaders.easu = &resourceSystem.getShader(m_easuShader);
  shaders.rcas = &resourceSystem.getShader(m_rcasShader);
  PROFILE_GPU("post");
  renderer.finishScene(shaders, post);
}

void RenderSystem::drawSkybox(ResourceSystem &resourceSystem, const glm::mat4 &view, const glm::mat4 &projection,
                              bool gammaCorrect) {
  if (!m_skyboxShader)
    return;
  const bool hasA = m_drawSky.modeA == 1 && m_drawSky.texA != 0;
  const bool hasB = m_drawSky.blend > 0.0f && m_drawSky.modeB == 1 && m_drawSky.texB != 0;
  if (!hasA && !hasB)
    return;

  // Wrapping around horizontally is right for a panorama, but not past the poles
  if (hasA) {
    glBindTexture(GL_TEXTURE_2D, m_drawSky.texA);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  if (hasB) {
    glBindTexture(GL_TEXTURE_2D, m_drawSky.texB);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }

  Shader &shader = resourceSystem.getShader(m_skyboxShader);
  shader.use();
  const glm::mat4 rotationOnly = glm::mat4(glm::mat3(view));
  shader.setMat4("inverseViewProjection", glm::inverse(projection * rotationOnly));
  const GLuint fallbackTex = hasA ? m_drawSky.texA : m_drawSky.texB;
  shader.setTex("skyTexture", hasA ? m_drawSky.texA : fallbackTex, 0);
  shader.setTex("skyTextureB", hasB ? m_drawSky.texB : fallbackTex, 1);
  shader.setInt("modeA", hasA ? 1 : 0);
  shader.setInt("modeB", hasB ? 1 : 0);
  shader.setFloat("intensity", m_drawSky.intensityA);
  shader.setFloat("rotation", m_drawSky.rotationA);
  shader.setFloat("intensityB", m_drawSky.intensityB);
  shader.setFloat("rotationB", m_drawSky.rotationB);
  shader.setVec3("clearColorA", m_drawSky.clearColor);
  shader.setVec3("clearColorB", m_drawSky.clearColor);
  shader.setFloat("skyBlend", m_drawSky.blend);
  shader.setInt("gammaCorrect", gammaCorrect ? 1 : 0);
  m_renderer.drawSkybox();
}

void RenderSystem::drawEditorGrid(ResourceSystem &resourceSystem, const glm::mat4 &view, const glm::mat4 &projection,
                                  const glm::vec3 &cameraPos, bool gammaCorrect) {
  if (!m_editorGridShader)
    return;
  Shader &shader = resourceSystem.getShader(m_editorGridShader);
  shader.use();
  const glm::mat4 viewProjection = projection * view;
  shader.setMat4("viewProjection", viewProjection);
  shader.setMat4("inverseViewProjection", glm::inverse(viewProjection));
  shader.setVec3("cameraPos", cameraPos);
  shader.setInt("gammaCorrect", gammaCorrect ? 1 : 0);
  m_renderer.drawEditorGrid();
}

void RenderSystem::setTaaSharpness(float amount) {
  m_taaSharpness = std::isfinite(amount) ? std::clamp(amount, 0.0f, 1.0f) : AntialiasingSettings().taaSharpness;
}

void RenderSystem::setSsrEnabled(bool enabled) {
  if (m_ssrEnabled && !enabled) {
    m_ssr.shutdown();
    m_depthPrepass.releaseSurface();
  }
  m_ssrEnabled = enabled;
}

void RenderSystem::setTaaEnabled(bool enabled) {
  if (m_taaEnabled && !enabled) {
    m_taa.shutdown();
    m_renderer.postProcess().replaceScene(0);
    m_ssr.invalidateHistory();
    m_drawnModels.clear();
    m_beforeJointTexels.clear();
    m_beforeJointOffsets.clear();
  }
  m_taaEnabled = enabled;
}

void RenderSystem::prepareSceneShaders(ComponentManager &componentManager, ResourceSystem &resourceSystem) {
  bool hasBaked = !m_cubemaps.empty() || m_lightProbes.volumeCount() > 0 || !m_lightmaps.empty() || m_lightHeatMap;
  if (!hasBaked) {
    componentManager.forEachComponent<Cubemap>([&](Entity, Cubemap &) { hasBaked = true; });
  }
  if (!hasBaked) {
    componentManager.forEachComponent<LightProbeVolume>([&](Entity, LightProbeVolume &v) {
      if (!v.bakedPath.empty())
        hasBaked = true;
    });
  }
  if (!hasBaked) {
    componentManager.forEachComponent<Lightmap>([&](Entity, Lightmap &lm) {
      if (!lm.bakedPath.empty())
        hasBaked = true;
    });
  }
  const bool unbaked = !hasBaked;

  const uint32_t baseHandle = resourceSystem.litVariant(LitVariant::Base, false);
  const uint32_t maskHandle = resourceSystem.litVariant(LitVariant::AlphaMask, false);
  bool needNoBakedBase = false;
  bool needNoBakedMask = false;
  bool needImpostor = false;
  std::vector<uint32_t> transparentShaders;

  componentManager.forEachComponent<Model>([&](Entity, Model &model) {
    // The same models updateImpostors may turn into pictures when far: forced ones, and Auto ones with LOD on a static
    // mesh of at least 128 triangles (kMinMeshTriangles there; the full mesh here, so this may compile one too many)
    if (model.impostor == ImpostorMode::Yes)
      needImpostor = true;
    else if (!needImpostor && model.impostor == ImpostorMode::Auto && model.lod) {
      const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
      needImpostor = !mesh.isSkinned() && mesh.lodTriangles(0) >= 128;
    }
    for (uint32_t matHandle : model.materialHandles) {
      const Material &mat = resourceSystem.getMaterial(matHandle);
      const uint32_t sh = mat.getShaderHandle();
      if (unbaked) {
        if (sh == baseHandle)
          needNoBakedBase = true;
        else if (sh == maskHandle)
          needNoBakedMask = true;
      }
      const bool transparent =
          mat.getAlphaMode() == AlphaMode::Blend || mat.getBaseColorFactor().a < 1.0f || model.opacity < 1.0f;
      if (transparent && (mat.screenReflections() || mat.getRefraction() > 0.0f)) {
        if (std::find(transparentShaders.begin(), transparentShaders.end(), sh) == transparentShaders.end())
          transparentShaders.push_back(sh);
      }
    }
  });
  componentManager.forEachComponent<FarModel>([&](Entity, FarModel &) { needImpostor = true; });

  if (needNoBakedBase)
    resourceSystem.litVariant(LitVariant::NoBakedBase, false);
  if (needNoBakedMask)
    resourceSystem.litVariant(LitVariant::NoBakedAlphaMask, false);

  bool hasTerrain = false;
  componentManager.forEachComponent<Terrain>([&](Entity, Terrain &) { hasTerrain = true; });
  if (hasTerrain)
    resourceSystem.litVariant(unbaked ? LitVariant::NoBakedTerrain : LitVariant::Terrain, false);

  bool hasDecal = !m_decals.batches().empty();
  if (!hasDecal)
    componentManager.forEachComponent<Decal>([&](Entity, Decal &) { hasDecal = true; });
  if (hasDecal)
    resourceSystem.litVariant(unbaked ? LitVariant::NoBakedDecal : LitVariant::Decal, false);

  m_impostorsExpected = needImpostor;
  if (needImpostor && m_impostorsEnabled) {
    resourceSystem.litVariant(LitVariant::ImpostorCapture, false);
    resourceSystem.litVariant(unbaked ? LitVariant::NoBakedImpostor : LitVariant::Impostor, false);
  }

  for (uint32_t sh : transparentShaders)
    resourceSystem.transparentVariantOf(sh, unbaked, false);

  if (m_fogQuality != VolumetricFogQuality::Off) {
    bool hasVolumetricFog = false;
    componentManager.forEachComponent<Skybox>([&](Entity, Skybox &sky) {
      if (sky.volumetricFog.density > 0.0f)
        hasVolumetricFog = true;
    });
    if (hasVolumetricFog)
      m_fog.ensureShaders(false);
  }
}

void RenderSystem::setVolumetricFogQuality(VolumetricFogQuality quality) {
  if (quality == VolumetricFogQuality::Off)
    m_fog.shutdown();
  m_fogQuality = quality;
}

bool RenderSystem::movedSinceLastFrame(Entity entity, const glm::mat4 &model, int jointOffset, InstanceData &motion,
                                       bool alwaysMoving) {
  DrawnModel &drawn = m_drawnModels[entity];
  if (drawn.frame != m_taa.frame()) { // else another of its parts asked already
    drawn.knownBefore = drawn.frame == m_taa.frame() - 1 && m_taa.hasHistory();
    drawn.before = drawn.now;
    drawn.now = model;
    drawn.frame = m_taa.frame();
    drawn.countedMoving = false;
  }
  if (!drawn.knownBefore)
    return false;
  int beforeJoints = -1;
  if (jointOffset >= 0)
    if (const auto found = m_beforeJointOffsets.find(entity); found != m_beforeJointOffsets.end())
      beforeJoints = found->second;
  if (!alwaysMoving && drawn.before == model && beforeJoints < 0)
    return false;
  motion.model = model;
  motion.normal = glm::mat3(drawn.before); // motion.vert's own use of these
  motion.lightmap = glm::vec4(glm::vec3(drawn.before[3]), static_cast<float>(beforeJoints));
  motion.jointOffset = jointOffset;
  if (!drawn.countedMoving) {
    drawn.countedMoving = true;
    ++m_movingModels;
  }
  return true;
}

// The models that moved since the last frame, into the picture of it that the temporal antialiasing reads
void RenderSystem::drawMotion(ResourceSystem &resourceSystem, GLuint sceneDepth) {
  if (!m_beforeJointTexels.empty())
    m_taa.beforeJoints().upload(m_beforeJointTexels);
  else
    m_taa.beforeJoints(); // a texture is on its unit all the same
  GLint polygonMode[2] = {GL_FILL, GL_FILL};
  glGetIntegerv(GL_POLYGON_MODE, polygonMode);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  m_renderer.setFaceCulling(false);
  const GLuint whiteTexture = resourceSystem.getMaterial(0).getEmission();
  uint32_t boundMotionShader = 0; // 0: Taa's plain motion program, already bound by beginMotion
  m_instanceItems.swap(m_movingItems);
  drawInstanceRuns(
      [](const InstanceItem &a, const InstanceItem &b) {
        return a.meshHandle == b.meshHandle && a.indexStart == b.indexStart && a.indexCount == b.indexCount &&
               a.materialHandle == b.materialHandle && a.probes == b.probes;
      },
      [&](const InstanceItem &first, int count) {
        if (first.probes != boundMotionShader) {
          if (first.probes == 0)
            m_taa.useMotionShader();
          else
            m_taa.configureMotionShader(resourceSystem.getShader(first.probes), sceneDepth, m_shaderTime,
                                        m_beforeShaderTime);
          boundMotionShader = first.probes;
        }
        if (first.probes != 0) {
          const Material &material = resourceSystem.getMaterial(first.materialHandle);
          if (const CustomShader *custom = resourceSystem.customShaderForHandle(material.getShaderHandle()))
            applyShaderParams(resourceSystem.getShader(first.probes), material, *custom, whiteTexture);
        }
        m_renderer.drawIndexRangeInstanced(resourceSystem.getMesh(first.meshHandle), first.indexStart, first.indexCount,
                                           count);
      });
  m_renderer.setFaceCulling(true);
  glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));
}

int RenderSystem::jointOffsetOf(Entity entity) const {
  if (m_jointOffsets.empty())
    return -1;
  const auto found = m_jointOffsets.find(entity);
  return found == m_jointOffsets.end() ? -1 : found->second;
}

// Every pose a skinned model is drawn with this frame, as rows of affine matrices in the renderer's joint buffer. Done
// once before the first pass, so the depth prepass, the lit pass, the shadow cascades and the point shadow faces all
// read the same data. Entities in the rest pose share the mesh's own matrices, which take one slot; so does anything
// else that is handed the same pose.
void RenderSystem::gatherJoints(ComponentManager &componentManager, ResourceSystem &resourceSystem) {
  m_jointOffsets.clear();
  m_jointSlots.clear();
  m_meshJointSlots.clear();
  m_jointTexels.clear();
  if (!m_animation)
    return;

  JointBuffer &buffer = m_renderer.jointBuffer();
  const int limit = buffer.maxJoints();
  int used = 0;
  // The slot of a pose, adding it when it is new and fits; -1 when it does not fit
  auto place = [&](const std::vector<glm::mat4> *pose, uint32_t meshHandle) {
    const auto [slot, isNew] = m_jointSlots.try_emplace(pose, -1);
    if (!isNew)
      return slot->second;
    const int count = static_cast<int>(pose->size());
    if (used + count > limit)
      return -1;
    slot->second = used;
    used += count;
    for (const glm::mat4 &matrix : *pose)
      JointBuffer::appendJoint(m_jointTexels, matrix);
    m_meshJointSlots.try_emplace(meshHandle, slot->second);
    return slot->second;
  };

  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (isHidden(componentManager, entity))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    if (!mesh.isSkinned())
      return;
    const std::vector<glm::mat4> *pose = m_animation->getJointMatrices(entity);
    if (!pose || pose->empty())
      return;
    int offset = place(pose, model.meshHandle);
    if (offset < 0) {
      // The buffer is full: this model is drawn in the mesh's rest pose, or in the pose of another one of its mesh
      if (!m_jointOverflowWarned) {
        m_jointOverflowWarned = true;
        LOG_W("[Render] More than %d joints in one frame do not fit the joint buffer: the models that do not fit are "
              "drawn in the rest pose (or another model's pose)",
              limit);
      }
      offset = place(&mesh.getAnimation()->restJointMatrices, model.meshHandle);
      if (offset < 0) {
        const auto first = m_meshJointSlots.find(model.meshHandle);
        offset = first == m_meshJointSlots.end() ? -1 : first->second;
      }
    }
    if (offset >= 0)
      m_jointOffsets[entity] = offset;
  });
  if (!m_jointTexels.empty())
    buffer.upload(m_jointTexels);
}

Renderer &RenderSystem::getRenderer() { return m_renderer; }
