#include "systems/render/renderSystem.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/skybox.h"
#include "components/terrain.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "rendering/lightBaker.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/textureUploader.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderFrame.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneSky.h"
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

void RenderSystem::setShadowShaderHandle(uint32_t handle) { m_shadowShaderHandle = handle; }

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
    sunDirection = lightWorldDirection(*sun, componentManager.tryGet<Transform>(sunEntity));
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
  Frame(*this, systemManager, componentManager, capture).draw();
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
