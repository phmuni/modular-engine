// A frame's steps, the shadows, the depth prepass, a probe's capture and what comes after the lit scene.
// See renderFrame.h.

#include "systems/render/renderFrame.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "rendering/resources/textureUploader.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/trailSystem.h"
#include <chrono>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <iterator>

RenderSystem::Frame::Frame(RenderSystem &system, SystemManager &systemManager, ComponentManager &componentManager,
                           ProbeCapture *capture)
    : system(system), systemManager(systemManager), componentManager(componentManager), capture(capture),
      renderer(system.m_renderer), transformSystem(systemManager.getSystem<TransformSystem>()),
      lightSystem(systemManager.getSystem<LightSystem>()), cameraSystem(systemManager.getSystem<CameraSystem>()),
      resourceSystem(systemManager.getSystem<ResourceSystem>()), state(systemManager.getSystem<StateSystem>()),
      environment(system.m_environment), areas(system.m_areaEnv), ssao(system.m_ssaoSettings),
      ssr(system.m_ssrSettings) {}

void RenderSystem::Frame::draw() {
  if (!begin())
    return;
  findVisible();
  drawShadows();
  prepareLights();

  readSky();
  blendAreas();
  lightFromSky();

  rebuildBatches();
  preparePasses();
  warmUpImpostors();
  prepareDepth();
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
  if (cameraEntity == -1 && !capture)
    return false;
  system.m_animation =
      systemManager.hasSystem<AnimationSystem>() ? &systemManager.getSystem<AnimationSystem>() : nullptr;
  {
    PROFILE_GPU("joints");
    system.gatherJoints(componentManager, resourceSystem);
  }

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
  unjitteredProjection = projection;
  taa = system.m_taaEnabled && !capture;
  if (taa) {
    projection = system.m_taa.begin(view, projection, renderer.getRenderWidth(), renderer.getRenderHeight(),
                                    renderer.getViewWidth(), renderer.getViewHeight(), cameraEntity);
    system.m_taaUpscaling = system.m_taa.upscaling();
  } else if (!capture) {
    system.m_taaUpscaling = false;
  }
  system.m_movingItems.clear();
  system.m_movingModels = 0;
  // From the view matrix rather than Camera::position, which a relative camera offsets by its Transform
  viewPos = glm::vec3(glm::inverse(view)[3]);
  frustum = Frustum(projection * view);
  system.m_culledCount = 0;

  shadowsEnabled = state.isToggled(Toggle::Shadows);
  gammaCorrect = state.isToggled(Toggle::GammaCorrect);
  renderWidth = static_cast<float>(renderer.getRenderWidth());
  renderHeight = static_cast<float>(renderer.getRenderHeight());
  return true;
}

void RenderSystem::Frame::findVisible() {
  // Every model's level of detail, once for all the passes of the frame (a capture draws full detail)
  if (!capture) {
    PROFILE_SCOPE("lod");
    system.updateLods(componentManager, resourceSystem, transformSystem, view, projection);
    system.updateImpostors(componentManager, resourceSystem, transformSystem, view, projection,
                           systemManager.getSystem<TimeSystem>().getUnscaledDeltaTime());
  }
  // Which models the opaque geometry hides from the camera (the shadow passes below draw them all)
  if (!capture) {
    PROFILE_SCOPE("occlusion");
    system.updateOcclusion(componentManager, resourceSystem, transformSystem, view, projection, frustum.planes);
  }
  renderer.setOcclusionCulled(system.m_occlusionStats.culled);
}

// The shadow maps, and which lights reach the view
void RenderSystem::Frame::drawShadows() {
  system.m_terrains.update(componentManager);
  const int trianglesBeforeShadows = renderer.getStats().triangles;
  system.m_shadowCastersGathered = false;
  system.m_shadowViewPos = viewPos;
  if (shadowsEnabled && !capture) { // a capture fits the cascades to each of its faces, below
    PROFILE_GPU("sun shadow");
    sunShadow = system.renderDirectionalShadow(
        componentManager, resourceSystem, transformSystem, lightSystem, camera, view,
        cameraSystem.viewAspect() > 0.0f ? cameraSystem.viewAspect() : camera.aspectRatio);
  }
  // The lights this view uses and the shadowed ones among them; a capture sees from everywhere (no frustum)
  {
    PROFILE_SCOPE("lights");
    lightSystem.collectLights(componentManager, shadowsEnabled, EngineConfig::MAX_POINT_SHADOWS, viewPos,
                              capture ? nullptr : frustum.planes, system.m_entityManager);
  }
  {
    PROFILE_GPU("point shadows");
    system.renderPointShadows(componentManager, resourceSystem, transformSystem, lightSystem.pointShadows());
  }
  if (!capture)
    system.m_shadowTriangles = renderer.getStats().triangles - trianglesBeforeShadows;
}

void RenderSystem::Frame::prepareLights() {
  effectiveLightCount = static_cast<int>(lightSystem.getLights().size());
  // A scene with no lights is lit by a plain ambient; a sun an area adds to it fades that ambient out by its weight
  noLightBlend = 0.0f;
  dirLights = lightSystem.directionalLights();
  if (!capture && areas.sunWeight > 0.0f) {
    const float w = areas.sunWeight;
    if (!dirLights.empty()) {
      const glm::vec3 baseCol(dirLights[0].data[1]);
      const float baseInt = dirLights[0].data[1].w;
      dirLights[0].data[1] = glm::vec4(glm::mix(baseCol, areas.sunColor, w), glm::mix(baseInt, areas.sunIntensity, w));
      dirLights[0].data[2] = glm::vec4(system.areaSunDirection(glm::vec3(dirLights[0].data[2])), 0.0f);
    } else {
      GpuLight sun;
      sun.data[0] = glm::vec4(0.0f);
      sun.data[1] = glm::vec4(areas.sunColor, areas.sunIntensity * w);
      sun.data[2] = glm::vec4(system.areaSunDirection(areas.sunDirection), 0.0f);
      sun.data[3] = glm::vec4(-1.0f, 0.0f, 0.0f, static_cast<float>(LightType::Directional));
      sun.data[4] = glm::vec4(0.0f, 0.0f, 0.0f, -1.0f);
      dirLights.push_back(sun);
      if (effectiveLightCount == 0)
        noLightBlend = 1.0f - w;
      ++effectiveLightCount;
    }
  }
  if (!capture)
    buildClusters(renderer.getRenderWidth(), renderer.getRenderHeight()); // a capture builds them for each face
}

void RenderSystem::Frame::buildClusters(int width, int height) {
  PROFILE_GPU("clusters"); // built on the CPU; the GPU time is the upload of its buffers
  system.m_clusters.build(view, projection, width, height, dirLights, lightSystem.clusterLights());
}

// The models are drawn grouped by shader
void RenderSystem::Frame::rebuildBatches() {
  // A part given another shader (or a shader that was fixed) belongs to another batch
  if (resourceSystem.shaderRevision() != system.m_seenShaderRevision) {
    system.m_seenShaderRevision = resourceSystem.shaderRevision();
    system.m_batchesDirty = true;
  }
  if (system.m_batchesDirty) {
    system.rebuildRenderBatches(componentManager, resourceSystem);
  }
}

// Depth prepass (shared by SSAO, SSR, and transparent refraction), followed by AO and SSR before the lit passes.
// With SSR off and no refracting transparent material, no surface attachment or extra pass is allocated.
void RenderSystem::Frame::prepareDepth() {
  ssao = ssao.clamped();
  ssr = ssr.clamped();
  const bool aoWanted = system.m_ssaoEnabled && ssao.intensity > 0.0f && !capture;
  ssrWanted = ssrEnabled && ssr.intensity > 0.0f && !capture;
  const bool refractionWanted = !capture && !ssrWanted && refractsAnywhere();
  if (!ssrWanted && !capture) {
    if (system.m_ssr.hasResources())
      system.m_ssr.shutdown();
    if (system.m_depthPrepass.surfaceTexture() != 0)
      system.m_depthPrepass.releaseSurface();
  }
  if (!aoWanted && !ssrWanted && !refractionWanted)
    return;
  prepassRan = true;
  const glm::ivec2 renderSize(renderer.getRenderWidth(), renderer.getRenderHeight());
  if (aoWanted) {
    PROFILE_GPU("ssao");
    // Only as large as the AO, unless reflections or refraction read it too
    drawPrepass(ssrWanted || refractionWanted ? renderSize : Ssao::sizeFor(renderSize.x, renderSize.y, ssao));
    PROFILE_GPU("ao");
    system.m_ssao.compute(system.m_depthPrepass.depthTexture(), system.m_depthPrepass.width(),
                          renderer.getRenderWidth(), renderer.getRenderHeight(), projection, ssao,
                          taa ? system.m_taa.frame() : 0);
    aoActive = true;
  } else {
    drawPrepass(renderSize);
  }
  if (ssrWanted)
    traceReflections();
}

void RenderSystem::Frame::drawPrepass(glm::ivec2 size) {
  PROFILE_GPU("depth prepass");
  system.m_depthPrepass.begin(size.x, size.y, ssrWanted);
  depthPass = true;
  prepassWithSurface = ssrWanted;
  // The prepass's depth is single-sample: cut-out edges are cut hard there, not smoothed by alpha-to-coverage
  opaquePass = false;
  drawOpaque();
  opaquePass = true;
  prepassWithSurface = false;
  depthPass = false;
}

void RenderSystem::Frame::traceReflections() {
  Ssr::Inputs inputs;
  inputs.depthTexture = system.m_depthPrepass.depthTexture();
  inputs.surfaceTexture = system.m_depthPrepass.surfaceTexture();
  inputs.prevColorTexture = renderer.sceneColorTexture();
  inputs.sceneGeneration = renderer.postProcess().sceneColorGeneration();
  inputs.width = renderer.getRenderWidth();
  inputs.height = renderer.getRenderHeight();
  inputs.camera = cameraEntity;
  inputs.frame = taa ? system.m_taa.frame() : 0;
  inputs.nearPlane = EngineConfig::CAMERA_NEAR;
  inputs.view = view;
  inputs.projection = projection;
  inputs.unjitteredProjection = unjitteredProjection;
  system.m_ssr.compute(inputs, ssr);
  ssrActive = system.m_ssr.texture() != 0;
}

// Whether something drawn has a transparent surface that refracts
bool RenderSystem::Frame::refractsAnywhere() {
  bool found = false;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (found)
      return;
    // What rules out nearly every model comes first: this runs over all of them each frame
    const int impostor = system.impostorFade(model);
    const bool fading = impostor >= kSolidFade && impostor < kFadeSteps;
    const bool transparentModel = fading || model.opacity < kSoftOpacityEnter;
    if (!transparentModel && !anyBlend)
      return;
    const bool refracts = std::any_of(model.materialHandles.begin(), model.materialHandles.end(), [&](uint32_t mat) {
      return (transparentModel || isBlend(mat)) && wantsRefraction(mat);
    });
    if (refracts && !isHidden(componentManager, entity) && !system.leftOut(model) && !system.isOccluded(entity))
      found = true;
  });
  return found;
}

// The six faces of the cube around the probe, lit as the main view is (shadows, sky, transparency) but with no
// ambient occlusion, no post-processing, no particles and no probes: first bounce only, in linear HDR
void RenderSystem::Frame::drawCapture() {
  const auto start = std::chrono::steady_clock::now();
  TextureUploader::pump(static_cast<size_t>(-1)); // streamed textures complete: the capture is of the sharp scene
  const int size = capture->resolution;
  GLint previousCube = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previousCube);

  GLuint cube = 0;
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

  if (drawCubeFaces(cube, size)) {
    // The same two steps as the sky's: its diffuse light as spherical harmonics, its reflections pre-filtered
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    capture->result.sh = system.m_ibl.irradianceSh(cube, size);
    const GLuint prefiltered = system.m_ibl.prefilterCube(cube, size);
    capture->result.texels = Cubemaps::readCube(prefiltered);
    glDeleteTextures(1, &prefiltered);
    capture->ok = capture->result.valid();
  } else {
    LOG_W("[Probes] The capture target is incomplete (%d x %d): no probe data", size, size);
  }
  glDeleteTextures(1, &cube);
  glBindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(previousCube));
  system.m_lastCaptureMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// Whether the target took all six; what was bound before is again
bool RenderSystem::Frame::drawCubeFaces(GLuint cube, int size) {
  GLint previousFramebuffer = 0, previousViewport[4] = {};
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
  glGetIntegerv(GL_VIEWPORT, previousViewport);
  GLboolean wasDepthTest = glIsEnabled(GL_DEPTH_TEST), wasBlend = glIsEnabled(GL_BLEND),
            wasScissor = glIsEnabled(GL_SCISSOR_TEST);

  GLuint depth = 0, framebuffer = 0;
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
      sunShadow = system.renderDirectionalShadow(componentManager, resourceSystem, transformSystem, lightSystem, camera,
                                                 view, 1.0f);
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
  return complete;
}

void RenderSystem::Frame::drawView() {
  {
    PROFILE_GPU("scene");
    renderer.beginScene(skyColor);
    drawLit();
    if (system.m_editorGridEnabled && system.m_editorGridShader) {
      PROFILE_GPU("grid");
      system.drawEditorGrid(resourceSystem, view, projection, camera.position, gammaCorrect);
    }
  }

  // Over the lit scene, reading how deep it is: the lit air, then this frame gathered with the ones before it
  if (environment.air.enabled || taa)
    renderer.postProcess().resolveSamples(true);
  if (environment.air.enabled)
    drawFog();
  if (taa)
    resolveTaa();
  finish();
}

void RenderSystem::Frame::drawFog() {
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
  fogView.ambient = environment.ambient;
  if (environment.environmentMode == 1) {
    fogView.ambient += environment.environmentColor;
  } else if (environment.environmentMode == 2) {
    glm::vec3 sky(0.0f);
    for (int face = 0; face < 6; ++face)
      sky += system.m_ibl.irradianceFaceAverage(face) / 6.0f;
    fogView.ambient += sky * environment.environmentColor;
  }
  fogView.frame = taa ? system.m_taa.frame() : 0;
  system.m_fog.draw(fogView, environment.air, system.m_fogQuality, [this](const Shader &shader) { setLights(shader); });
}

void RenderSystem::Frame::resolveTaa() {
  PROFILE_GPU("taa");
  system.m_taa.beginMotion(renderer.sceneDepthTexture());
  if (!system.m_movingItems.empty())
    system.drawMotion(resourceSystem, renderer.sceneDepthTexture());
  renderer.postProcess().replaceScene(system.m_taa.resolve(renderer.sceneColorTexture(), renderer.sceneDepthTexture(),
                                                           renderer.postProcess().emptyVao()),
                                      system.m_taa.historyWidth(), system.m_taa.historyHeight());
  glEnable(GL_DEPTH_TEST);
  system.m_beforeJointTexels.swap(system.m_jointTexels);
  system.m_beforeJointOffsets.swap(system.m_jointOffsets);
  system.m_beforeShaderTime = system.m_shaderTime;
  // Those that are gone, or have not been seen for long
  if (system.m_drawnModels.size() > 1024 && system.m_taa.frame() % 256 == 0)
    for (auto each = system.m_drawnModels.begin(); each != system.m_drawnModels.end();)
      each = each->second.frame < system.m_taa.frame() - 1 ? system.m_drawnModels.erase(each) : std::next(each);
}

// Lit geometry is done: tone mapped into the display target, where particles draw in display space
void RenderSystem::Frame::finish() {
  PostProcess::Settings post;
  post.bloom = state.isToggled(Toggle::Bloom);
  post.bloomStrength = EngineConfig::BLOOM_STRENGTH;
  post.bloomThreshold = EngineConfig::BLOOM_THRESHOLD;
  post.gammaCorrect = gammaCorrect;
  renderer.applyAntialiasing(post);
  if (taa)
    post.fsr = false; // TAAU replaces FSR upscaling when TAA is on; sharpening uses m_taaSharpness
  post.sharpening = taa ? system.m_taaSharpness : 0.0f;
  const bool showAo = aoActive && system.m_ssaoDebugView;
  const bool showSsr = !showAo && ssrActive && system.m_ssrDebugView;
  const bool showDebug = showAo || showSsr;
  const bool particles =
      systemManager.hasSystem<ParticleSystem>() && systemManager.getSystem<ParticleSystem>().anyVisible();
  const bool trails = systemManager.hasSystem<TrailSystem>() && systemManager.getSystem<TrailSystem>().anyVisible();
  post.drawnOver = showDebug || particles || trails;
  if (showDebug)
    post.bloom = false;
  {
    PROFILE_GPU("resolve");
    renderer.resolveScene(resourceSystem.getShader(system.m_tonemapShader), post);
    if (showAo) {
      renderer.bindDisplayTarget();
      system.m_ssao.drawDebug();
    } else if (showSsr) {
      renderer.bindDisplayTarget();
      system.m_ssr.drawDebug();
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
  shaders.bloomDownsample = &resourceSystem.getShader(system.m_bloomDownsampleShader);
  shaders.bloomUpsample = &resourceSystem.getShader(system.m_bloomUpsampleShader);
  shaders.tonemap = &resourceSystem.getShader(system.m_tonemapShader);
  shaders.composite = &resourceSystem.getShader(system.m_compositeShader);
  shaders.fxaa = &resourceSystem.getShader(system.m_fxaaShader);
  shaders.easu = &resourceSystem.getShader(system.m_easuShader);
  shaders.rcas = &resourceSystem.getShader(system.m_rcasShader);
  PROFILE_GPU("post");
  renderer.finishScene(shaders, post);
}
