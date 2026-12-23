// The lit passes of a frame: what the shaders are given, then the opaque parts, terrain, decals, impostors and the
// transparent surfaces. The depth prepass draws its opaque parts with these too. See renderFrame.h.

#include "components/decal.h"
#include "components/terrain.h"
#include "foundation/profiler.h"
#include "foundation/sortKey.h"
#include "systems/render/renderFrame.h"
#include <cmath>
#include <glm/ext/matrix_transform.hpp>

void RenderSystem::Frame::preparePasses() {
  unbaked = system.m_cubemaps.empty() && system.m_lightProbes.volumeCount() == 0 && system.m_lightmaps.empty() &&
            !system.m_lightHeatMap;
  anyBlend = resourceSystem.hasBlendMaterials();
  probesWanted = !capture && !system.m_cubemaps.empty();
  taaTextureBias =
      taa ? (kTaaTextureBias + (system.m_taa.upscaling() ? std::log2(static_cast<float>(renderer.getRenderWidth()) /
                                                                     static_cast<float>(renderer.getViewWidth()))
                                                         : 0.0f))
          : 0.0f;
}

Shader &RenderSystem::Frame::litShader(uint32_t handle) {
  return resourceSystem.getShader(unbaked ? resourceSystem.unbakedVariantOf(handle) : handle);
}

// The sun's shadow, the lamps' and where each cluster's lights are
void RenderSystem::Frame::setLights(const Shader &shader) {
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
  system.m_clusters.setUniforms(shader);
}

void RenderSystem::Frame::setFogAndSky(const Shader &shader) {
  shader.setInt("fogMode", environment.fogMode);
  if (environment.fogMode != 0) {
    shader.setVec3("fogColor", environment.fogColor);
    shader.setFloat("fogStart", environment.fogStart);
    shader.setFloat("fogFinish", environment.fogFinish);
    shader.setFloat("fogDensity", environment.fogDensity);
  }
  shader.setVec3("sceneAmbient", environment.ambient);
  shader.setInt("iblMode", environment.environmentMode);
  shader.setVec3("iblColor", environment.environmentColor);
  shader.setFloat("iblRotation", environment.environmentRotation);
  shader.setInt("iblModeB", environment.environmentModeB);
  shader.setVec3("iblColorB", environment.environmentColorB);
  shader.setFloat("iblRotationB", environment.environmentRotationB);
  shader.setFloat("skyBlend", environment.skyBlend);
}

void RenderSystem::Frame::configureShader(Shader &shader, bool receiveAo, bool receiveSsr) {
  shader.setInt("depthOnly", 0);
  shader.setInt("prepassWriteSurface", 0);
  shader.setFloat("textureBias", taaTextureBias);
  shader.setInt("aoTexture", kAmbientOcclusionUnit);
  shader.setInt("useAmbientOcclusion", receiveAo ? 1 : 0);
  if (receiveAo) {
    shader.setTex("aoTexture", system.m_ssao.texture(), kAmbientOcclusionUnit);
    shader.setVec2("aoTexel", glm::vec2(1.0f / renderWidth, 1.0f / renderHeight));
  }
  shader.setInt("ssrTexture", kSsrUnit);
  shader.setInt("useScreenReflections", receiveSsr ? 1 : 0);
  if (receiveSsr) {
    shader.setTex("ssrTexture", system.m_ssr.texture(), kSsrUnit, GL_TEXTURE_2D, false);
    shader.setVec2("ssrTexel", glm::vec2(1.0f / renderWidth, 1.0f / renderHeight));
  }
  shader.setMat4("view", view);
  shader.setMat4("projection", projection);
  shader.setVec3("viewPos", viewPos);
  setLights(shader);
  shader.setInt("jointOffset", -1);
  shader.setFloat("pointShadowTexel", 2.0f / static_cast<float>(EngineConfig::POINT_SHADOW_SIZE));
  setFogAndSky(shader);
  shader.setFloat("iblMaxLod", static_cast<float>(Ibl::kPrefilterLevels - 1));
  // The samplers always hold the right kinds of texture (black stand-ins when there is no environment or probe)
  shader.setTex("lightVolumes", system.m_lightProbes.texture(), kLightVolumeUnit, GL_TEXTURE_3D, false);
  system.m_lightProbes.apply(shader, viewPos);
  shader.setTex("lightmaps", system.m_lightmaps.texture(), kLightmapUnit, GL_TEXTURE_2D_ARRAY, false);
  system.m_lightmaps.apply(shader);
  shader.setTex("probeCubes", system.m_cubemaps.texture(), kProbeUnit, GL_TEXTURE_CUBE_MAP_ARRAY);
  shader.setTex("iblBrdf", system.m_ibl.brdfLut(), kBrdfUnit, GL_TEXTURE_2D, false);
  // No probe until a draw says which light it (applyProbes)
  shader.setInt("probeCount", 0);
  appliedProbes = Cubemaps::kNone;
  shader.setFloat("time", system.m_shaderTime); // only custom surface shaders have it

  shader.setInt("numLights", effectiveLightCount);
  shader.setFloat("noLightBlend", noLightBlend);
  shader.setInt("lightHeatMap", system.m_lightHeatMap && !capture ? 1 : 0);
}

// The lit pass's whole setup, then depthOnly: the programs' samplers (2D, the shadow array, the point-light cubes)
// must be on their own units even when nothing is sampled, or a draw before the first lit pass of a program finds
// them all on unit 0 with different types, which the driver refuses (GL_INVALID_OPERATION)
void RenderSystem::Frame::configureDepth(Shader &shader) {
  configureShader(shader);
  shader.setInt("depthOnly", 1);
  shader.setInt("prepassWriteSurface", prepassWithSurface ? 1 : 0);
  if (prepassWithSurface)
    shader.setMat3("prepassViewNormal", glm::mat3(view));
  // Depth alone skips most materials (bindMaterial): no height map left over from the last lit draw may step through
  // every one of them for nothing
  if (!prepassWithSurface)
    shader.setFloat("heightScale", 0.0f);
  shader.setFloat("time", system.m_shaderTime);
}

void RenderSystem::Frame::configurePass(Shader &shader) {
  if (depthPass)
    configureDepth(shader);
  else
    configureShader(shader, aoActive, ssrActive);
}

void RenderSystem::Frame::setCoverage(bool coverage) {
  if (coverage == coverageOn)
    return;
  coverageOn = coverage;
  renderer.setAlphaToCoverage(coverage);
}

void RenderSystem::Frame::applyMaterial(Shader &shader, const Material &material, float opacity) {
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
  setCoverage(coverage);
  renderer.setFaceCulling(!material.isDoubleSided());
}

// Without SSR, only parts that can discard need their material in the prepass; with SSR, every opaque part binds its
// material so normal maps, roughness maps and unlit flags match the lit pass.
void RenderSystem::Frame::bindMaterial(Shader &shader, const Material &material, float opacity) {
  if (depthPass && !prepassWithSurface && material.getAlphaMode() != AlphaMode::Mask &&
      !(resourceSystem.hasCustomShaders() && resourceSystem.customShaderForHandle(material.getShaderHandle()))) {
    renderer.setFaceCulling(!material.isDoubleSided());
    return;
  }
  applyMaterial(shader, material, opacity);
}

// Blending parts are left to the transparent pass, even on opaque models
bool RenderSystem::Frame::isBlend(uint32_t material) {
  return resourceSystem.getMaterial(material).getAlphaMode() == AlphaMode::Blend;
}

bool RenderSystem::Frame::wantsRefraction(uint32_t materialHandle) {
  const Material &mat = resourceSystem.getMaterial(materialHandle);
  if (mat.getRefraction() > 0.0f)
    return true;
  if (resourceSystem.hasCustomShaders())
    if (const CustomShader *custom = resourceSystem.customShaderForHandle(mat.getShaderHandle()))
      if (custom->code.usesRefraction)
        return true;
  return false;
}

bool RenderSystem::Frame::wantsReflections(uint32_t materialHandle) {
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
}

// The probes that light a thing, by its world bounds: none in the depth prepass and in a probe's own capture (first
// bounce only), and the walk is skipped when the scene has no probes
uint32_t RenderSystem::Frame::selectProbes(const Mesh &mesh, const glm::mat4 &modelMatrix) {
  if (!probesWanted || depthPass)
    return Cubemaps::kNone;
  const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(mesh.getBoundsCenter(), 1.0f));
  return system.m_cubemaps.select(center, mesh.getBoundsRadius() * maxScaleOf(modelMatrix));
}

void RenderSystem::Frame::applyProbes(const Shader &shader, uint32_t selection) {
  if (selection == appliedProbes)
    return;
  appliedProbes = selection;
  system.m_cubemaps.apply(shader, selection);
}

// Per-draw path: shaders without instancing support and transparent models
void RenderSystem::Frame::drawRange(Shader &shader, Entity entity, uint32_t indexStart, uint32_t indexCount,
                                    uint32_t materialHandle, float opacity, bool unseenToo) {
  const auto *transform = componentManager.tryGet<Transform>(entity);
  const auto *model = componentManager.tryGet<Model>(entity);
  if (!transform || !model)
    return;

  const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
  glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
  if (!unseenToo && !isMeshVisible(frustum, mesh, modelMatrix)) {
    if (!depthPass)
      ++system.m_culledCount;
    return;
  }
  if (!unseenToo && system.isOccluded(entity))
    return;

  applyProbes(shader, selectProbes(mesh, modelMatrix));
  shader.setInt("useInstancing", 0);
  shader.setMat4("MVP", projection * view * modelMatrix);
  shader.setMat4("model", modelMatrix);
  shader.setMat3("normalMatrix", calculateNormalMatrix(modelMatrix));
  shader.setVec4("lightmapPlace", system.m_lightmaps.surfaceOf(entity));
  bindMaterial(shader, resourceSystem.getMaterial(materialHandle), opacity);
  const int jointOffset = system.jointOffsetOf(entity);
  if (jointOffset >= 0)
    shader.setInt("jointOffset", jointOffset);

  renderer.drawIndexRange(mesh, indexStart, indexCount);
  if (jointOffset >= 0)
    shader.setInt("jointOffset", -1);
}

// The lit passes: opaque, the sky, then transparent surfaces blended over it. Into the HDR scene target, or for a
// probe's capture one face of its cube.
void RenderSystem::Frame::drawLit() {
  {
    PROFILE_GPU("opaque");
    opaquePass = true;
    drawOpaque();
    opaquePass = false;
    setCoverage(false);
  }

  // The sky fills what the opaque geometry left empty; transparent surfaces then blend over it
  {
    PROFILE_GPU("sky");
    system.drawSkybox(resourceSystem, view, projection, gammaCorrect);
  }
  {
    PROFILE_GPU("decals");
    drawDecals();
  }
  if (warmAtlas || std::any_of(system.m_impostorModels.begin(), system.m_impostorModels.end(),
                               [](const ImpostorModel &each) { return each.fade < kSolidFade; })) {
    renderer.beginTransparentPass();
    drawImpostors(true);
    renderer.endTransparentPass();
  }

  drawTransparent();
}

// The opaque parts, grouped by shader: once into the depth prepass, once lit
void RenderSystem::Frame::drawOpaque() {
  for (auto &[shaderHandle, items] : system.m_cutOutItems)
    items.clear();
  for (auto &[shaderHandle, batch] : system.m_renderBatches) {
    Shader &shader = litShader(shaderHandle);
    shader.use();
    configurePass(shader);
    if (shader.supportsInstancing())
      drawInstanced(shader, shaderHandle, batch);
    else
      drawOneByOne(shader, shaderHandle, batch);
  }
  // Last: what is cut out costs most where it is drawn and then hidden
  drawTerrains();
  drawCutOuts();
  drawImpostors(false);
}

// Whether a batch draws the parts with this material: of its shader, and not blending. A single-part entity is only in
// its shader's batch, so it needs no check unless some material blends.
bool RenderSystem::Frame::inBatch(uint32_t shaderHandle, uint32_t material) {
  const Material &m = resourceSystem.getMaterial(material);
  return m.getShaderHandle() == shaderHandle && m.getAlphaMode() != AlphaMode::Blend;
}

void RenderSystem::Frame::drawOneByOne(Shader &shader, uint32_t shaderHandle, const RenderBatch &batch) {
  auto includeOpaque = [&](uint32_t material) { return inBatch(shaderHandle, material); };
  for (Entity entity : batch) {
    const auto *model = componentManager.tryGet<Model>(entity);
    if (!model || system.leftOut(*model) || system.drawnAsImpostor(*model))
      continue;
    const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
    forEachDrawRange(mesh, *model, system.drawLevel(*model, mesh), !anyBlend, includeOpaque,
                     [&](uint32_t start, uint32_t count, uint32_t material) {
                       drawRange(shader, entity, start, count, material, 1.0f);
                     });
  }
}

void RenderSystem::Frame::drawInstanced(Shader &shader, uint32_t shaderHandle, const RenderBatch &batch) {
  auto includeOpaque = [&](uint32_t material) { return inBatch(shaderHandle, material); };
  std::vector<InstanceItem> *cutOuts = cutOutsOf(shaderHandle);

  // Opaque draws of the same mesh range with the same material go out as one instanced call; skinned models
  // too, each instance with where its pose starts in the joint buffer
  const CustomShader *batchCustom =
      resourceSystem.hasCustomShaders() ? resourceSystem.customShaderForHandle(shaderHandle) : nullptr;
  const bool batchHasVertexMotion = batchCustom && batchCustom->code.hasVertex;
  const uint32_t batchMotionShader =
      taa && !depthPass && batchHasVertexMotion ? resourceSystem.customMotionHandle(shaderHandle) : 0;
  system.m_instanceItems.clear();
  for (Entity entity : batch) {
    auto *transform = componentManager.tryGet<Transform>(entity);
    auto *model = componentManager.tryGet<Model>(entity);
    if (!transform || !model || system.leftOut(*model) || system.drawnAsImpostor(*model))
      continue;

    const Mesh &mesh = resourceSystem.getMesh(model->meshHandle);
    glm::mat4 modelMatrix = transformSystem.calculateModelMatrix(*transform);
    if (!isMeshVisible(frustum, mesh, modelMatrix)) {
      if (!depthPass)
        ++system.m_culledCount;
      continue;
    }
    if (system.isOccluded(entity))
      continue;

    const InstanceData instance{modelMatrix, calculateNormalMatrix(modelMatrix), system.jointOffsetOf(entity),
                                system.m_lightmaps.surfaceOf(entity)};
    InstanceData motion;
    const bool moved =
        taa && !depthPass &&
        system.movedSinceLastFrame(entity, modelMatrix, instance.jointOffset, motion, batchHasVertexMotion);
    const uint32_t probes = selectProbes(mesh, modelMatrix);
    forEachDrawRange(mesh, *model, system.drawLevel(*model, mesh), !anyBlend, includeOpaque,
                     [&](uint32_t start, uint32_t count, uint32_t material) {
                       const bool cutOut =
                           cutOuts && resourceSystem.getMaterial(material).getAlphaMode() == AlphaMode::Mask;
                       auto &items = cutOut ? *cutOuts : system.m_instanceItems;
                       items.push_back({model->meshHandle, start, count, material, probes, instance});
                       if (moved)
                         system.m_movingItems.push_back({model->meshHandle, start, count,
                                                         batchMotionShader ? material : 0u, batchMotionShader, motion});
                     });
  }

  shader.setInt("useInstancing", 1);
  system.drawInstanceRuns(sameDraw, [&](const InstanceItem &first, int count) {
    applyProbes(shader, first.probes);
    bindMaterial(shader, resourceSystem.getMaterial(first.materialHandle), 1.0f);
    renderer.drawIndexRangeInstanced(resourceSystem.getMesh(first.meshHandle), first.indexStart, first.indexCount,
                                     count);
  });
}

// Where a batch leaves its cut-out parts for last (drawCutOuts), or null when they are drawn as the others: a custom
// shader cuts out what it wants
std::vector<RenderSystem::InstanceItem> *RenderSystem::Frame::cutOutsOf(uint32_t shaderHandle) {
  if (system.m_cutOutDepthFirst && !depthPass &&
      !(resourceSystem.hasCustomShaders() && resourceSystem.customShaderForHandle(shaderHandle))) {
    auto found = std::find_if(system.m_cutOutItems.begin(), system.m_cutOutItems.end(),
                              [&](const auto &each) { return each.first == shaderHandle; });
    if (found == system.m_cutOutItems.end())
      found = system.m_cutOutItems.insert(found, {shaderHandle, {}});
    return &found->second;
  }
  return nullptr;
}

// The cut-out parts drawOpaque left for last: their depth alone, then lit only where that is the nearest
void RenderSystem::Frame::drawCutOuts() {
  for (const bool lit : {false, true}) {
    if (lit) {
      glDepthFunc(GL_EQUAL);
      glDepthMask(GL_FALSE);
    } else {
      glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    for (auto &[shaderHandle, items] : system.m_cutOutItems) {
      if (items.empty())
        continue;
      Shader &shader = litShader(shaderHandle);
      shader.use();
      if (lit)
        configureShader(shader, aoActive, ssrActive);
      else
        configureDepth(shader);
      shader.setInt("useInstancing", 1);
      system.m_instanceItems.swap(items);
      system.drawInstanceRuns(sameDraw, [&](const InstanceItem &first, int count) {
        if (lit)
          applyProbes(shader, first.probes);
        bindMaterial(shader, resourceSystem.getMaterial(first.materialHandle), 1.0f);
        if (lit) { // the depth there is already only of what is not cut out
          shader.setFloat("alphaCutoff", -1.0f);
          shader.setInt("alphaToCoverage", 0);
          setCoverage(false);
        }
        renderer.drawIndexRangeInstanced(resourceSystem.getMesh(first.meshHandle), first.indexStart, first.indexCount,
                                         count);
      });
      system.m_instanceItems.swap(items);
    }
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  }
}

void RenderSystem::Frame::drawTerrains() {
  if (system.m_terrains.empty())
    return;
  const uint32_t terrainHandle = resourceSystem.litVariant(unbaked ? LitVariant::NoBakedTerrain : LitVariant::Terrain);
  if (!terrainHandle)
    return;
  Shader &shader = resourceSystem.getShader(terrainHandle);
  shader.use();
  configurePass(shader);
  shader.setFloat("opacity", 1.0f);
  shader.setInt("alphaMode", 0);
  shader.setInt("alphaToCoverage", 0);
  shader.setInt("doubleSided", 0);
  shader.setInt("unlit", 0);
  setCoverage(false);
  renderer.setFaceCulling(true);
  system.m_terrains.draw(shader, renderer, componentManager, {viewPos, frustum.planes, system.terrainDetail()}, false);
}

void RenderSystem::Frame::drawDecals() {
  if (system.m_capturing || system.m_decals.batches().empty())
    return;
  const GLuint vao = system.m_decals.vertexArray();
  const uint32_t decalHandle = resourceSystem.litVariant(unbaked ? LitVariant::NoBakedDecal : LitVariant::Decal);
  if (!decalHandle)
    return;
  Shader &shader = resourceSystem.getShader(decalHandle);
  shader.use();
  configureShader(shader, aoActive);
  shader.setInt("useInstancing", 0);
  shader.setFloat("decalTime", system.m_decals.now());
  const Material &plain = resourceSystem.getMaterial(0);
  applyMaterial(shader, plain, 1.0f);
  shader.setVec3("solidDiffuseColor", glm::vec3(1.0f));
  shader.setVec4("baseColorFactor", glm::vec4(1.0f));
  shader.setInt("alphaMode", static_cast<int>(AlphaMode::Blend));
  shader.setInt("unlit", 0);
  renderer.beginTransparentPass();
  for (const Decals::Batch &batch : system.m_decals.batches()) {
    const auto *transform = componentManager.tryGet<Transform>(batch.entity);
    const auto *model = componentManager.tryGet<Model>(batch.entity);
    const bool ground = componentManager.has<Terrain>(batch.entity);
    if (!transform || (!model && !ground) || isHidden(componentManager, batch.entity) ||
        system.isOccluded(batch.entity) ||
        (model && !ground &&
         (system.leftOut(*model) || system.drawnAsImpostor(*model) || model->opacity < kSoftOpacityEnter)))
      continue;
    const glm::mat4 modelMatrix = ground ? glm::translate(glm::mat4(1.0f), transform->position)
                                         : transformSystem.calculateModelMatrix(*transform);
    const glm::vec3 center = glm::vec3(modelMatrix * glm::vec4(batch.center, 1.0f));
    const float radius = batch.radius * maxScaleOf(modelMatrix);
    // On an animated model: wherever the bones took it, it is drawn when the model is
    const int jointOffset = batch.skinned ? system.jointOffsetOf(batch.entity) : -1;
    if ((batch.skinned && jointOffset < 0) || (!batch.skinned && !frustum.intersectsSphere(center, radius)))
      continue;
    shader.setInt("jointOffset", jointOffset);
    applyProbes(shader, ground || !probesWanted ? Cubemaps::kNone
                                                : selectProbes(resourceSystem.getMesh(model->meshHandle), modelMatrix));
    shader.setMat4("MVP", projection * view * modelMatrix);
    shader.setMat4("model", modelMatrix);
    shader.setMat3("normalMatrix", calculateNormalMatrix(modelMatrix));
    shader.setVec4("lightmapPlace", system.m_lightmaps.surfaceOf(batch.entity));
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
}

// The models that may become impostors have their shaders compiled before the first one does, by drawing with them
// where nothing is seen
void RenderSystem::Frame::warmUpImpostors() {
  const int warmFor =
      renderer.getMsaa() * 8 + (unbaked ? 4 : 0) + (system.m_ssaoEnabled ? 2 : 0) + (ssrEnabled ? 1 : 0);
  if (system.m_impostorsExpected && system.m_impostorsEnabled && system.m_lodBias > 0.0f && projection[3][3] != 1.0f &&
      !capture && !system.m_impostorsWarmedFor.count(warmFor)) {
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
      system.m_impostorsWarmedFor.insert(warmFor);
      ++system.m_impostorWarmUps;
    } else {
      system.m_impostorsExpected = false; // none can have pictures after all: not looked for again until more is loaded
    }
  }
}

// Far models, as pictures of themselves; or, with `fading`, those that still let their mesh through (impostorFade)
void RenderSystem::Frame::drawImpostors(bool fading) {
  if (system.m_capturing || (system.m_impostorModels.empty() && !warmAtlas))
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
  setCoverage(coverage);
  renderer.setFaceCulling(false);

  const Impostors::Atlas *atlas = nullptr;
  uint32_t probes = Cubemaps::kNone;
  int fade = kFadeSteps;
  system.m_impostorInstances.clear();
  auto flush = [&] {
    if (system.m_impostorInstances.empty())
      return;
    applyProbes(shader, probes);
    shader.setFloat("opacity", std::min(static_cast<float>(fade) / kSolidFade, 1.0f));
    system.m_impostors.draw(*atlas, shader, renderer, system.m_impostorInstances);
    system.m_impostorInstances.clear();
  };
  for (const ImpostorModel &each : system.m_impostorModels) {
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
        ++system.m_culledCount;
      continue;
    }
    if (system.isOccluded(each.entity))
      continue;
    const uint32_t selection = selectProbes(mesh, modelMatrix);
    if (each.atlas != atlas || selection != probes || (fading && each.fade != fade))
      flush();
    fade = each.fade;
    atlas = each.atlas;
    probes = selection;
    system.m_impostorInstances.push_back({modelMatrix, calculateNormalMatrix(modelMatrix)});
  }
  flush();
  if (warmAtlas) {
    const NothingDrawn unseen;
    applyProbes(shader, Cubemaps::kNone);
    system.m_impostorInstances.assign(1, {glm::mat4(1.0f), glm::mat3(1.0f)});
    system.m_impostors.draw(*warmAtlas, shader, renderer, system.m_impostorInstances);
    system.m_impostorInstances.clear();
  }
  renderer.setFaceCulling(true);
}

void RenderSystem::Frame::drawTransparent() {
  PROFILE_GPU("transparent");

  std::vector<TransparentDraw> softDraws;
  std::vector<TransparentDraw> transparentDraws;

  gatherTransparent(softDraws, transparentDraws);
  const GLuint opaqueCopy = copyOpaque(softDraws, transparentDraws);

  drawSorted(softDraws, &Renderer::beginSoftTransparentPass, &Renderer::endSoftTransparentPass, opaqueCopy);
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
  drawSorted(transparentDraws, &Renderer::beginTransparentPass, &Renderer::endTransparentPass, opaqueCopy);
  renderer.setFaceCulling(true); // a double-sided material may have turned it off
}

// Models that are nearly solid, or fading over their impostors, write depth; the rest only blend
void RenderSystem::Frame::gatherTransparent(std::vector<TransparentDraw> &soft,
                                            std::vector<TransparentDraw> &transparent) {
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const int impostor = system.impostorFade(model);
    const bool fading = impostor >= kSolidFade && impostor < kFadeSteps; // out, over its impostor
    const bool transparentModel = fading || model.opacity < kSoftOpacityEnter;
    if (isHidden(componentManager, entity) || system.leftOut(model) || (!transparentModel && !anyBlend) ||
        system.isOccluded(entity))
      return;

    const auto &transform = componentManager.get<Transform>(entity);
    const float distance = glm::length(camera.position - transform.position);
    const float opacity = fading ? 2.0f * (1.0f - model.impostorFade) : model.opacity;
    auto &draws = fading || (transparentModel && model.opacity >= kSoftOpacityExit) ? soft : transparent;

    // Transparent models draw every part here; opaque models only their blending parts
    auto include = [&](uint32_t material) { return transparentModel || isBlend(material); };
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    forEachDrawRange(mesh, model, system.drawLevel(model, mesh), transparentModel, include,
                     [&](uint32_t start, uint32_t count, uint32_t material) {
                       draws.push_back({entity, start, count, material, distance, opacity,
                                        resourceSystem.getMaterial(material).getShaderHandle()});
                     });
  });
}

// The opaque scene copied, for the transparent surfaces that reflect or refract it (0 when none does)
GLuint RenderSystem::Frame::copyOpaque(const std::vector<TransparentDraw> &soft,
                                       const std::vector<TransparentDraw> &transparent) {
  GLuint opaqueCopy = 0;
  if (!capture && prepassRan && system.m_depthPrepass.depthTexture() != 0) {
    auto needsCopy = [&](const std::vector<TransparentDraw> &draws) {
      return std::any_of(draws.begin(), draws.end(), [&](const TransparentDraw &d) {
        return wantsReflections(d.materialHandle) || wantsRefraction(d.materialHandle);
      });
    };
    if (needsCopy(soft) || needsCopy(transparent)) {
      opaqueCopy = system.m_ssr.copyOpaqueColor(renderer.postProcess().sceneFramebuffer(), renderer.getRenderWidth(),
                                                renderer.getRenderHeight());
      ++system.m_opaqueCopyCount;
    }
  }

  return opaqueCopy;
}

void RenderSystem::Frame::drawSorted(std::vector<TransparentDraw> &draws, void (Renderer::*begin)(),
                                     void (Renderer::*end)(), GLuint opaqueCopy) {
  if (draws.empty())
    return;

  std::sort(draws.begin(), draws.end(), [](const TransparentDraw &a, const TransparentDraw &b) {
    return sortKey(a.distance) > sortKey(b.distance);
  });

  (renderer.*begin)();
  for (const auto &draw : draws) {
    const bool useTssr = !capture && opaqueCopy != 0 && wantsReflections(draw.materialHandle);
    const bool useRefr = !capture && opaqueCopy != 0 && wantsRefraction(draw.materialHandle);
    const bool useTransparentVariant = useTssr || useRefr;
    const uint32_t handle = useTransparentVariant
                                ? resourceSystem.transparentVariantOf(draw.shaderHandle, unbaked)
                                : (unbaked ? resourceSystem.unbakedVariantOf(draw.shaderHandle) : draw.shaderHandle);
    Shader &shader = resourceSystem.getShader(handle);
    shader.use();
    configureShader(shader);
    if (useTransparentVariant)
      setOpaqueCopy(shader, opaqueCopy, useTssr, useRefr);
    drawRange(shader, draw.entity, draw.indexStart, draw.indexCount, draw.materialHandle, draw.opacity);
  }
  (renderer.*end)();
}

void RenderSystem::Frame::setOpaqueCopy(Shader &shader, GLuint opaqueCopy, bool reflections, bool refraction) {
  const glm::vec4 ssrProjInfo(1.0f / projection[0][0], 1.0f / projection[1][1], projection[2][2], projection[3][2]);
  shader.setTex("opaqueColorTexture", opaqueCopy, kSsrUnit, GL_TEXTURE_2D, false);
  shader.setTex("opaqueDepthTexture", system.m_depthPrepass.depthTexture(), kAmbientOcclusionUnit, GL_TEXTURE_2D,
                false);
  shader.setInt("useTransparentSsr", reflections ? 1 : 0);
  shader.setInt("useRefraction", refraction ? 1 : 0);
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
