// A frame's steps, what its passes are given, the depth prepass, a probe's capture and what comes after the scene.
// See renderFrame.h.

#include "systems/render/renderFrame.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "rendering/fullscreen.h"
#include "rendering/resources/textureUploader.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/trailSystem.h"
#include <chrono>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

RenderSystem::Frame::Frame(RenderSystem &system, SystemManager &systemManager, ComponentManager &componentManager,
                           ProbeCapture *capture)
    : system(system), systemManager(systemManager), componentManager(componentManager), capture(capture),
      renderer(system.m_renderer), transformSystem(systemManager.getSystem<TransformSystem>()),
      lightSystem(systemManager.getSystem<LightSystem>()), cameraSystem(systemManager.getSystem<CameraSystem>()),
      resourceSystem(systemManager.getSystem<ResourceSystem>()), state(systemManager.getSystem<StateSystem>()),
      areas(system.m_areaEnv), ssao(system.m_ssaoSettings), ssr(system.m_ssrSettings) {}

void RenderSystem::Frame::draw() {
  if (!begin())
    return;
  findVisible();
  drawShadows();
  prepareLights();

  readSky();
  blendAreas();
  lightFromSky();

  if (capture)
    drawCapture();
  else
    drawView();
}

// What earlier frames left is cleared, and the view is set
bool RenderSystem::Frame::begin() {
  // What an earlier frame found hidden says nothing about this one (a probe's capture draws everything)
  system.m_occluded.clear();
  system.m_occlusionStats = {};

  // A probe's capture sees from its own camera: 90 degrees, one face of the cube at a time (set below)
  cameraEntity = capture ? Entity(-1) : cameraSystem.getActiveCamera();
  if (!capture && !componentManager.has<Camera>(cameraEntity)) // none, or its component was removed
    return false;
  shadowsEnabled = state.isToggled(Toggle::Shadows);
  gammaCorrect = state.isToggled(Toggle::GammaCorrect);
  wireframe = !capture && state.isToggled(Toggle::Wireframe);
  anyBlend = resourceSystem.hasBlendMaterials();
  system.m_materials.begin(resourceSystem, gammaCorrect);
  {
    PROFILE_SCOPE("models");
    system.m_models.update(componentManager, resourceSystem);
    placeJoints();
  }

  if (capture) {
    camera.position = capture->position;
    camera.fov = 90.0f;
    camera.aspectRatio = 1.0f;
    size = glm::ivec2(capture->resolution);
  } else {
    camera = componentManager.get<Camera>(cameraEntity);
    view = cameraSystem.getViewMatrix(camera);
    projection = cameraSystem.getProjectionMatrix(camera);
    size = renderer.renderSize();
  }
  // Drawn shifted by a part of a pixel, for the temporal antialiasing to gather
  unjitteredProjection = projection;
  taa = system.m_taaEnabled && !capture;
  if (taa)
    projection = system.m_taa.begin(view, projection, size, renderer.viewSize(), cameraEntity);
  if (!capture)
    system.m_taaUpscaling = taa && system.m_taa.upscaling();
  system.m_movingModels = 0;
  // From the view matrix rather than Camera::position, which a relative camera offsets by its Transform
  eye = capture ? capture->position : glm::vec3(glm::inverse(view)[3]);
  frustum = Frustum(projection * view);
  system.m_culledCount = 0;
  return true;
}

// Every pose a skinned model is drawn with this frame. Those that share one (the mesh's own, in the rest pose) take one
// place.
void RenderSystem::Frame::placeJoints() {
  Joints &all = system.m_joints;
  all.matrices.clear();
  all.poses.clear();
  if (!systemManager.hasSystem<AnimationSystem>())
    return;
  const AnimationSystem &animation = systemManager.getSystem<AnimationSystem>();
  std::unordered_map<const std::vector<glm::mat4> *, int> poses;
  for (const SceneModel &placed : system.m_models) {
    if (!placed.mesh->isSkinned())
      continue;
    const std::vector<glm::mat4> *pose = animation.getJointMatrices(placed.entity);
    if (!pose || pose->empty())
      continue;
    const auto [place, isNew] = poses.try_emplace(pose, static_cast<int>(all.matrices.size()));
    if (isNew)
      for (const glm::mat4 &matrix : *pose)
        all.matrices.push_back(glm::mat3x4(glm::transpose(matrix)));
    all.poses[placed.entity] = {place->second, pose->size()};
  }
  if (!all.matrices.empty())
    joints = gpu::allocate(all.matrices.data(), all.matrices.size()).address;
}

void RenderSystem::Frame::findVisible() {
  if (capture) // which draws everything, in full detail
    return;
  // Every model's level of detail, once for all the passes of the frame
  {
    PROFILE_SCOPE("lod");
    system.updateLods(view, projection);
    system.updateImpostors(resourceSystem, view, projection,
                           systemManager.getSystem<TimeSystem>().getUnscaledDeltaTime());
  }
  // Which models the opaque geometry hides from the camera (the shadow passes draw them all)
  {
    PROFILE_SCOPE("occlusion");
    system.updateOcclusion(componentManager, resourceSystem, transformSystem, view, projection, frustum);
  }
  renderer.setOcclusionCulled(system.m_occlusionStats.culled);
}

void RenderSystem::Frame::prepareLights() {
  // A scene with no lights is lit by a plain ambient; a sun an area adds to it fades that ambient out by its weight
  plainAmbient = lightSystem.getLights().empty() ? 1.0f : 0.0f;
  sunLights = lightSystem.directionalLights();
  if (capture || areas.sunWeight <= 0.0f)
    return;
  const float weight = areas.sunWeight;
  if (sunLights.empty()) {
    shaders::LightData sun;
    sun.radiance = lightSystem.radianceOf(areas.sunColor, areas.sunIntensity * weight);
    sun.toLight = -system.areaSunDirection(areas.sunDirection);
    sunLights.push_back(sun);
    plainAmbient *= 1.0f - weight;
  } else {
    shaders::LightData &sun = sunLights.front();
    sun.radiance = glm::mix(sun.radiance, lightSystem.radianceOf(areas.sunColor, areas.sunIntensity), weight);
    sun.toLight = -system.areaSunDirection(-sun.toLight);
  }
}

shaders::FrameData RenderSystem::Frame::viewData() {
  // With the temporal antialiasing, which smooths what is too fine for the pixels, the textures are read this much
  // sharper (in mip levels)
  constexpr float kTaaTextureBias = -0.5f;

  shaders::FrameData data;
  data.view = view;
  data.projection = projection;
  data.viewProjection = projection * view;
  data.eye = eye;
  data.time = system.m_shaderTime;
  data.forward = glm::normalize(camera.front);
  data.gammaCorrect = gammaCorrect;
  data.pixel = 1.0f / glm::vec2(size);
  data.near = EngineConfig::CAMERA_NEAR;
  data.joints = joints;

  {
    PROFILE_SCOPE("clusters");
    system.m_clusters.build(view, projection, size, sunLights, lightSystem.clusterLights(), data);
  }
  data.plainAmbient = plainAmbient;
  data.showLightCounts = system.m_lightHeatMap && !capture;
  std::copy(std::begin(sunShadow.cascades), std::end(sunShadow.cascades), data.cascades);
  data.sunHasShadow = sunShadow.active;
  data.sunShadows = renderer.sunShadows();
  data.pointShadows = renderer.pointShadows();
  data.pointShadowTexel = 2.0f / static_cast<float>(EngineConfig::POINT_SHADOW_SIZE);

  data.ambient = ambient;
  data.skyBlend = skyBlend;
  data.skies[0] = skies[0].light;
  data.skies[1] = skies[1].light;
  data.brdf = system.m_ibl.brdfLut();
  data.lastReflectionLevel = static_cast<float>(Ibl::kPrefilterLevels - 1);
  data.probes = probes;
  system.m_lightProbes.fill(data);
  system.m_lightmaps.fill(data);

  data.fog = fog;
  if (air.enabled)
    data.air = VolumetricFogRenderer::airOf(air);
  if (taa)
    data.textureBias =
        kTaaTextureBias + (system.m_taaUpscaling
                               ? std::log2(static_cast<float>(size.x) / static_cast<float>(renderer.viewSize().x))
                               : 0.0f);
  return data;
}

// Depth prepass (shared by SSAO, SSR, and transparent refraction), followed by AO and SSR, which `data` gets.
// With SSR off and no refracting transparent material, no surface attachment or extra pass is allocated.
void RenderSystem::Frame::prepareDepth(shaders::FrameData &data) {
  ssao = ssao.clamped();
  const bool aoWanted = system.m_ssaoEnabled && ssao.intensity > 0.0f;
  if (!ssrWanted)
    system.m_ssr.releaseReflections();
  if (!aoWanted && !ssrWanted && !refractionWanted) {
    system.m_depthPrepass.shutdown();
    return;
  }
  prepassRan = true;
  const uint64_t pass = gpu::allocateValue(data);
  if (aoWanted) {
    PROFILE_GPU("ssao");
    // Only as large as the AO, unless reflections or refraction read it too
    drawPrepass(ssrWanted || refractionWanted ? size : Ssao::sizeFor(size, ssao), pass);
    PROFILE_GPU("ao");
    system.m_ssao.compute(system.m_depthPrepass.depth(), size, projection, ssao, taa ? system.m_taa.frame() : 0);
    data.ambientOcclusion = system.m_ssao.texture();
    aoActive = static_cast<bool>(data.ambientOcclusion);
  } else {
    drawPrepass(size, pass);
  }
  if (ssrWanted) {
    traceReflections();
    data.reflections = system.m_ssr.texture();
    ssrActive = static_cast<bool>(data.reflections);
  }
}

// Its depth is single-sample: cut-out edges are cut hard there, not smoothed by alpha-to-coverage
void RenderSystem::Frame::drawPrepass(glm::ivec2 target, uint64_t pass) {
  PROFILE_GPU("depth prepass");
  system.m_depthPrepass.begin(target, ssrWanted);
  RunStyle style;
  style.surface = ssrWanted ? SurfacePass::Prepass : SurfacePass::Depth;
  style.cutting = SurfacePass::Prepass;
  style.cutOut = SurfacePass::PrepassCutOut;
  drawRuns(system.m_opaqueRuns, 0, system.m_opaqueRuns.size(), pass, style);
  if (!system.m_terrains.empty())
    drawTerrains(pass, system.m_sceneShaders.get(ssrWanted ? SceneShader::TerrainPrepass : SceneShader::TerrainDepth),
                 eye, frustum, false);
  if (anyImpostor(false))
    drawImpostors(pass, system.m_sceneShaders.get(SceneShader::ImpostorPrepass), false, false);
  system.m_depthPrepass.end();
}

void RenderSystem::Frame::traceReflections() {
  const PostProcess &post = renderer.postProcess();
  Ssr::Inputs inputs;
  inputs.depth = system.m_depthPrepass.depth();
  inputs.surface = system.m_depthPrepass.surface();
  inputs.previousColor = post.sceneColor();
  inputs.sceneGeneration = post.sceneColorGeneration();
  inputs.camera = cameraEntity;
  inputs.frame = taa ? system.m_taa.frame() : 0;
  inputs.nearPlane = EngineConfig::CAMERA_NEAR;
  inputs.view = view;
  inputs.projection = projection;
  inputs.unjitteredProjection = unjitteredProjection;
  system.m_ssr.compute(inputs, ssr);
}

// The six faces of the cube around the probe, lit as the main view is (shadows, sky, transparency) but with no
// ambient occlusion, no post-processing, no particles and no probes: first bounce only, in linear HDR
void RenderSystem::Frame::drawCapture() {
  const auto start = std::chrono::steady_clock::now();
  TextureUploader::pump(static_cast<size_t>(-1)); // streamed textures complete: the capture is of the sharp scene
  const int levels = static_cast<int>(std::log2(static_cast<float>(size.x))) + 1;
  const gpu::OwnedTexture cube = Ibl::makeCube("probe capture", size.x, levels);
  if (!cube) {
    LOG_W("[Probes] No room on the GPU for a capture (%d x %d): no probe data", size.x, size.y);
    return;
  }
  drawCubeFaces(cube);

  // The same two steps as the sky's: its diffuse light as spherical harmonics, its reflections pre-filtered
  gpu::generateMipmaps(cube);
  capture->result.sh = Ibl::irradianceSh(cube, size.x);
  const gpu::OwnedTexture reflections = system.m_ibl.prefilterCube(cube, size.x);
  capture->result.texels = Cubemaps::readCube(reflections);
  capture->ok = capture->result.valid();
  system.m_lastCaptureMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void RenderSystem::Frame::drawCubeFaces(gpu::Texture cube) {
  const gpu::OwnedTexture depth = makeTarget("probe capture depth", gpu::Format::Depth, size);
  projection = glm::perspective(glm::radians(90.0f), 1.0f, EngineConfig::CAMERA_NEAR, EngineConfig::CAMERA_FAR);
  for (int face = 0; face < 6; ++face) {
    camera.front = kCubeFaceDirections[face];
    view = glm::lookAt(eye, eye + kCubeFaceDirections[face], kCubeFaceUps[face]);
    frustum = Frustum(projection * view);
    if (shadowsEnabled) {
      PROFILE_GPU("sun shadow");
      drawSunShadow(1.0f);
    }
    gatherOpaque();
    gatherTransparent();
    const shaders::FrameData data = viewData();
    const uint64_t pass = gpu::allocateValue(data);

    gpu::Target color{cube, face}, nearest{depth};
    color.clear = glm::vec4(skyColor, 1.0f);
    nearest.clear.x = 1.0f;
    nearest.store = false;
    gpu::beginPass({{color}, nearest, "probe capture"});
    drawScene(data, pass);
    gpu::endPass();
  }
}

void RenderSystem::Frame::drawView() {
  probes = system.m_cubemaps.list();
  ssr = ssr.clamped();
  ssrWanted = ssrEnabled && ssr.intensity > 0.0f;
  gatherOpaque();
  gatherTransparent();
  shaders::FrameData data = viewData();
  prepareDepth(data);
  const uint64_t pass = gpu::allocateValue(data);

  // What will be drawn over it, and needs to know how deep it is
  showsAo = aoActive && system.m_ssaoDebugView;
  showsSsr = !showsAo && ssrActive && system.m_ssrDebugView;
  if (!showsAo && !showsSsr) {
    particlesSeen = systemManager.hasSystem<ParticleSystem>() && systemManager.getSystem<ParticleSystem>().anyVisible();
    trailsSeen = systemManager.hasSystem<TrailSystem>() && systemManager.getSystem<TrailSystem>().anyVisible();
  }
  if (wireframe)
    prepareEdges();
  PostProcess &post = renderer.postProcess();
  PostProcess::SceneUse use;
  use.readsDepth = air.enabled || taa || showsAo || showsSsr || particlesSeen || trailsSeen;
  use.interrupted = opaqueCopyWanted && prepassRan;
  use.keepsPreviousDepth = taa;
  {
    PROFILE_GPU("scene");
    post.beginScene(skyColor, use);
    drawScene(data, pass);
    if (system.m_editorGridEnabled)
      drawGrid();
    post.endScene();
  }

  // Over the lit scene, reading how deep it is: the lit air, then this frame gathered with the ones before it
  if (air.enabled)
    drawFog(pass);
  if (taa)
    resolveTaa(data);
  finish(data);
}

void RenderSystem::Frame::drawFog(uint64_t pass) {
  PROFILE_GPU("volumetric fog");
  VolumetricFogRenderer::View seen;
  seen.pass = pass;
  seen.projection = projection;
  seen.color = renderer.postProcess().sceneColor();
  seen.depth = renderer.postProcess().sceneDepth();
  seen.ambient = ambient + skyAverage();
  seen.lamps = system.m_clusters.tiles(lightSystem.clusterLights());
  seen.frame = taa ? system.m_taa.frame() : 0;
  system.m_fog.draw(seen, air, system.m_fogQuality);
}

void RenderSystem::Frame::resolveTaa(const shaders::FrameData &data) {
  PROFILE_GPU("taa");
  PostProcess &post = renderer.postProcess();
  drawMotion(data);
  post.replaceScene(system.m_taa.resolve(post.sceneColor(), post.sceneDepth(), post.previousSceneDepth()));
  std::swap(system.m_beforeJoints, system.m_joints);
  system.m_beforeShaderTime = system.m_shaderTime;
  // Those that are gone, or have not been seen for long
  if (system.m_drawnModels.size() > 1024 && system.m_taa.frame() % 256 == 0)
    for (auto each = system.m_drawnModels.begin(); each != system.m_drawnModels.end();)
      each = each->second.frame < system.m_taa.frame() - 1 ? system.m_drawnModels.erase(each) : std::next(each);
}

// Tone mapped into the display target, where particles draw in display space, and then onto the screen
void RenderSystem::Frame::finish(const shaders::FrameData &data) {
  PostProcess &post = renderer.postProcess();
  const bool shown = showsAo || showsSsr;
  PostProcess::Settings settings;
  settings.bloom = state.isToggled(Toggle::Bloom) && !shown;
  settings.bloomStrength = EngineConfig::BLOOM_STRENGTH;
  settings.bloomThreshold = EngineConfig::BLOOM_THRESHOLD;
  settings.gammaCorrect = gammaCorrect;
  renderer.applyAntialiasing(settings);
  if (taa)
    settings.fsr = false; // TAAU replaces FSR upscaling when TAA is on; sharpening uses m_taaSharpness
  settings.sharpening = taa ? system.m_taaSharpness : 0.0f;
  settings.drawnOver = shown || particlesSeen || trailsSeen;

  uint64_t pass = 0;
  if (particlesSeen || trailsSeen) { // drawn after the temporal antialiasing: without its shift
    shaders::FrameData still = data;
    still.projection = unjitteredProjection;
    still.viewProjection = unjitteredProjection * view;
    still.pixel = 1.0f / glm::vec2(post.displayTargetSize());
    pass = gpu::allocateValue(still);
  }
  {
    PROFILE_GPU("display");
    if (post.beginDisplay(settings)) {
      if (shown)
        gpu::setDepth(gpu::Compare::Always, false);
      if (showsAo)
        system.m_ssao.drawDebug();
      if (showsSsr)
        system.m_ssr.drawDebug();
      // Their sizes are in pixels of the view, which is the target's own size with TAAU
      if (particlesSeen)
        systemManager.getSystem<ParticleSystem>().draw(renderer, pass,
                                                       system.m_taaUpscaling ? 1.0f : renderer.getDrawScale());
      if (trailsSeen)
        systemManager.getSystem<TrailSystem>().draw(renderer, pass);
      post.endDisplay();
    }
  }
  PROFILE_GPU("post");
  // The GPU's time is marked between passes, so measured passes are not joined
  const bool joined = !Profiler::global().active();
  post.finish(settings, renderer.screenTarget(), joined);
  if (joined)
    renderer.keepScreenPass();
}
