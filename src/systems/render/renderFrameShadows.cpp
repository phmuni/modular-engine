// The shadow maps of a frame: the sun's cascades and the lamps' cubes. See renderFrame.h.

#include "components/light.h"
#include "components/lightPlacement.h"
#include "foundation/profiler.h"
#include "rendering/resources/material.h"
#include "systems/render/renderFrame.h"
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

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
template <typename T> uint64_t hashValue(const T &value, uint64_t hash) {
  static_assert(std::is_trivially_copyable_v<T>);
  return hashBytes(&value, sizeof(value), hash);
}
} // namespace

// The shadow maps, and which lights reach the view
void RenderSystem::Frame::drawShadows() {
  system.m_terrains.update(componentManager);
  const int trianglesBefore = renderer.getStats().triangles;
  if (shadowsEnabled && !capture) { // a capture fits the cascades to each of its faces
    PROFILE_GPU("sun shadow");
    drawSunShadow(cameraSystem.viewAspect() > 0.0f ? cameraSystem.viewAspect() : camera.aspectRatio);
  }
  // The lights this view uses and the shadowed ones among them; a capture sees from everywhere (no frustum)
  {
    PROFILE_SCOPE("lights");
    lightSystem.setGammaCorrect(gammaCorrect);
    lightSystem.collectLights(componentManager, shadowsEnabled, EngineConfig::MAX_POINT_SHADOWS, eye,
                              capture ? nullptr : frustum.planes, system.m_entityManager);
  }
  {
    PROFILE_GPU("point shadows");
    drawPointShadows(lightSystem.pointShadows());
  }
  if (!capture)
    system.m_shadowTriangles = renderer.getStats().triangles - trianglesBefore;
}

void RenderSystem::Frame::gatherShadowCasters() {
  if (castersGathered)
    return;
  castersGathered = true;
  casters.clear();
  DrawList &list = system.m_casters;
  list.clear();
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (isHidden(componentManager, entity) || system.leftOut(model))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    shaders::Instance instance;
    instance.model = transformSystem.calculateModelMatrix(componentManager.get<Transform>(entity));
    instance.normal = calculateNormalMatrix(instance.model);
    instance.firstJoint = system.m_joints.of(entity);
    // An impostor's shadow is its mesh's, as detailed as the mesh would be: one that changed as it becomes one shows
    const int level = system.drawLevel(model, mesh);
    DrawPart part;
    part.mesh = model.meshHandle;
    part.instance = list.addInstance(instance);
    casters.push_back({glm::vec3(instance.model * glm::vec4(mesh.getBoundsCenter(), 1.0f)),
                       mesh.getBoundsRadius() * maxScaleOf(instance.model)});

    // Parts with a shader of their own are drawn with it, so what it moves and cuts away shows in the shadow. One that
    // says `#pragma noshadow` casts none.
    const auto customOf = [&](uint32_t material) {
      return resourceSystem.customShader(resourceSystem.getMaterial(material).getSurface());
    };
    const bool custom =
        resourceSystem.hasCustomShaders() && std::any_of(model.materialHandles.begin(), model.materialHandles.end(),
                                                         [&](uint32_t material) { return customOf(material); });
    if (!custom && !model.hasHiddenParts()) {
      const IndexRange range = mesh.lodRange(level);
      part.firstIndex = range.start;
      part.indexCount = range.count;
      if (range.count > 0)
        list.addPart(part);
      return;
    }
    forEachDrawRange(
        mesh, model, level, false,
        [&](uint32_t material) {
          const CustomShader *shader = customOf(material);
          return !shader || shader->code.castsShadow;
        },
        [&](uint32_t start, uint32_t count, uint32_t material) {
          const uint32_t surface = resourceSystem.getMaterial(material).getSurface();
          part.surface = surface;
          part.material = surface ? material : 0; // the depth of the others is the same whatever theirs is
          part.firstIndex = start;
          part.indexCount = count;
          list.addPart(part);
        });
  });
}

// Everything the shadow of each depends on, but where it is seen from
void RenderSystem::Frame::hashShadowCasters() {
  if (castersHashed)
    return;
  castersHashed = true;
  DrawList &list = system.m_casters;
  for (size_t i = 0; i < casters.size(); ++i) {
    const shaders::Instance &instance = list.instance(static_cast<uint32_t>(i));
    casters[i].hash = hashValue(instance.model, 1469598103934665603ull);
  }
  for (const DrawPart &part : list.parts()) {
    const shaders::Instance &instance = list.instance(part.instance);
    const uint32_t key[] = {part.surface, part.material, part.mesh, part.firstIndex, part.indexCount};
    uint64_t hash = hashBytes(key, sizeof(key));
    if (instance.firstJoint >= 0) { // an animated pose changes the shadow without moving the model
      const MeshAnimation *animation = resourceSystem.getMesh(part.mesh).getAnimation();
      const size_t count = animation ? animation->restJointMatrices.size() : 0;
      if (static_cast<size_t>(instance.firstJoint) + count <= system.m_joints.matrices.size())
        hash = hashBytes(system.m_joints.matrices.data() + instance.firstJoint, count * sizeof(glm::mat3x4), hash);
    }
    // A shader's clock, what it knows of the camera and its material's values change it too, which with a clock running
    // is every frame
    if (part.surface) {
      hash = hashValue(system.m_shaderTime, hash);
      hash = hashValue(eye, hash);
      for (const auto &[name, param] : resourceSystem.getMaterial(part.material).getShaderParams()) {
        hash = hashBytes(name.data(), name.size(), hash);
        hash = hashValue(shaderValueAsVec4(param.value), hash);
        hash = hashValue(param.texture, hash);
      }
    }
    casters[part.instance].hash += hash; // in whatever order
  }
}

// What a lamp's cube shows: where it is, and everything within its range. Added up, so the order does not matter.
uint64_t RenderSystem::Frame::shadowSignature(const PointShadowCaster &lamp) const {
  uint64_t sum = 0, count = 0;
  for (const ShadowCaster &caster : casters)
    if (glm::length(caster.center - lamp.position) <= caster.radius + lamp.range) {
      sum += caster.hash;
      ++count;
    }
  uint64_t signature = hashValue(lamp.position, 1469598103934665603ull);
  signature = hashValue(lamp.range, signature);
  signature = hashValue(sum, signature);
  signature = hashValue(count, signature) ^ system.m_terrains.shadowHash(componentManager, lamp.position, lamp.range);
  return signature == 0 ? 1 : signature; // 0 means "nothing rendered yet"
}

// Those inside `viewProjection`, and the ground (as detailed as it is for `from`), in the open pass of a shadow map
void RenderSystem::Frame::drawCasters(const glm::mat4 &viewProjection, const glm::vec3 &from) {
  const Frustum seen(viewProjection);
  shaders::FrameData data;
  data.projection = data.viewProjection = viewProjection;
  data.eye = eye; // the camera, for what a surface shader does by it
  data.time = system.m_shaderTime;
  data.gammaCorrect = gammaCorrect;
  data.joints = joints;
  const uint64_t pass = gpu::allocateValue(data);

  std::vector<DrawRun> &runs = system.m_casterRuns;
  system.m_casters.place(runs, [&](uint32_t instance) {
    return seen.intersectsSphere(casters[instance].center, casters[instance].radius);
  });
  RunStyle style;
  style.surface = style.cutting = style.cutOut = SurfacePass::Depth;
  style.frontOnly = true;
  drawRuns(runs, 0, runs.size(), pass, style);
  if (!system.m_terrains.empty())
    drawTerrains(pass, system.m_sceneShaders.get(SceneShader::TerrainDepth), from, seen, false);
}

glm::vec3 RenderSystem::areaSunDirection(const glm::vec3 &sceneDirection) const {
  const auto unit = [](const glm::vec3 &v, const glm::vec3 &fallback) {
    return glm::length(v) > 1e-4f ? glm::normalize(v) : fallback;
  };
  const glm::vec3 target = unit(m_areaEnv.sunDirection, glm::vec3(0.0f, -1.0f, 0.0f));
  return unit(glm::mix(unit(sceneDirection, target), target, m_areaEnv.sunWeight), target);
}

// The first directional light's, in cascades fitted to the camera's view out to its shadowDistance
void RenderSystem::Frame::drawSunShadow(float aspect) {
  sunShadow = SunShadow();
  const Light *sun = nullptr;
  glm::vec3 sunDirection(0.0f, -1.0f, 0.0f); // in the world: the light's direction turned by its entity
  if (const Entity sunEntity = lightSystem.shadowSun(componentManager, system.m_entityManager); sunEntity != -1) {
    sun = &componentManager.get<Light>(sunEntity);
    sunDirection = lightWorldDirection(*sun, componentManager.tryGet<Transform>(sunEntity));
  }
  // An area's sun casts the shadow only where the place has no sun at all: with suns none of which casts it, the area
  // turns the first one and there is no sun shadow, as the place asked
  const bool areaSun = !sun && !capture && areas.sunWeight > 0.0f && areas.sunShadows &&
                       !lightSystem.anySun(componentManager, system.m_entityManager);
  if (!sun && !areaSun) {
    if (!capture)
      system.m_farCascade.valid = false;
    return;
  }
  if (areaSun)
    sunDirection = system.areaSunDirection(areas.sunDirection);
  else if (!capture && areas.sunWeight > 0.0f)
    sunDirection = system.areaSunDirection(sunDirection); // the shadow falls where the lighting says it does
  sunShadow.active = true;

  gatherShadowCasters();
  constexpr int cascades = EngineConfig::SHADOW_CASCADES;
  constexpr float mapSize = static_cast<float>(EngineConfig::SHADOW_CASCADE_SIZE);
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

    shaders::CascadeData &shadow = sunShadow.cascades[cascade];
    shadow.end = sliceFar;
    shadow.texel = 2.0f * radius / mapSize;

    // The last one, where little moves that can be told, is drawn every other frame while the view hardly moves
    const bool last = cascade == cascades - 1;
    FarCascade &far = system.m_farCascade;
    if (last && !capture) {
      const bool same = far.valid && far.radius == radius && far.split == sliceFar && far.lightDir == lightDir &&
                        glm::length(center - far.center) < radius * 0.02f;
      if (system.m_farCascadeEveryOther && same) {
        far.valid = false; // drawn again the next time
        shadow.matrix = far.matrix;
        continue;
      }
    }
    if (last)
      far.valid = false; // of a capture, the map is not this view's

    // Looking along the light from just outside the sphere, pulled back further so casters up to
    // SHADOW_CASTER_REACH beyond it still land in the map
    const float reach = EngineConfig::SHADOW_CASTER_REACH * std::max(farPlane / EngineConfig::SHADOW_DISTANCE, 1.0f);
    const glm::mat4 lightView = glm::lookAt(center - lightDir * (radius + reach), center, up);
    glm::mat4 lightProjection = glm::ortho(-radius, radius, -radius, radius, 0.0f, 2.0f * radius + reach);

    // Snap to whole texels: as the camera moves the map slides in texel steps instead of re-sampling the scene
    // a fraction of a texel off each frame, which makes edges shimmer
    const glm::vec4 origin = lightProjection * lightView * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec2 texelOrigin = glm::vec2(origin) * (mapSize * 0.5f);
    const glm::vec2 snap = (glm::round(texelOrigin) - texelOrigin) * (2.0f / mapSize);
    lightProjection[3][0] += snap.x;
    lightProjection[3][1] += snap.y;
    shadow.matrix = lightProjection * lightView;

    renderer.beginSunShadow(cascade);
    drawCasters(shadow.matrix, eye);
    gpu::endPass();
    if (last && !capture)
      far = {true, shadow.matrix, center, lightDir, radius, sliceFar};
    mapNear = glm::mix(sliceFar, sliceNear, EngineConfig::SHADOW_CASCADE_BLEND);
    sliceNear = sliceFar;
  }
}

// A cube for each lamp: six 90-degree views, one per face
void RenderSystem::Frame::drawPointShadows(const std::vector<PointShadowCaster> &lamps) {
  system.m_pointShadowCount = static_cast<int>(lamps.size());
  system.m_pointShadowUpdates = 0;
  if (lamps.empty())
    return;
  gatherShadowCasters();
  hashShadowCasters();
  for (const PointShadowCaster &lamp : lamps) {
    // Unchanged since this slot's cube map was rendered: keep it
    const uint64_t signature = shadowSignature(lamp);
    if (signature == system.m_pointShadowSignatures[lamp.slot])
      continue;
    system.m_pointShadowSignatures[lamp.slot] = signature;
    ++system.m_pointShadowUpdates;

    // The far plane is the light's range; the shader rebuilds the same depth from the distance to compare
    const glm::mat4 lens = glm::perspective(glm::radians(90.0f), 1.0f, shaders::kPointShadowNear, lamp.range);
    for (int face = 0; face < 6; ++face) {
      const glm::mat4 from = glm::lookAt(lamp.position, lamp.position + kCubeFaceDirections[face], kCubeFaceUps[face]);
      renderer.beginPointShadow(lamp.slot, face);
      drawCasters(lens * from, lamp.position);
      gpu::endPass();
    }
  }
}
