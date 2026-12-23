#pragma once
// Render system for managing renderable entities and issuing draw calls.

#include "components/model.h"
#include "components/skybox.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/clusteredLights.h"
#include "rendering/cubemaps.h"
#include "rendering/depthPrepass.h"
#include "rendering/ibl.h"
#include "rendering/lightProbes.h"
#include "rendering/occlusionBuffer.h"
#include "rendering/renderer.h"
#include "rendering/ssao.h"
#include "rendering/ssr.h"
#include "rendering/taa.h"
#include "rendering/terrainRenderer.h"
#include "rendering/volumetricFog.h"
#include "systems/render/decals.h"
#include "systems/render/impostors.h"
#include "systems/render/lightmaps.h"
#include <algorithm>
#include <chrono>
#include <future>
#include <glm/glm.hpp>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>

class Mesh;
struct Model;
class ResourceSystem;
class TransformSystem;
class LightSystem;
class Shader;
struct PointShadowCaster;
struct Camera;

// What the scene's Skybox says about fog and ambient light, as the shaders take it: colors already in the space the
// scene target is in (linear with gamma-correct lighting)
struct SceneEnvironment {
  int fogMode = 0; // 0 off, 1 linear, 2 exponential
  glm::vec3 fogColor{0.0f};
  float fogStart = 0.0f;
  float fogFinish = 1.0f;
  float fogDensity = 0.0f;
  glm::vec3 ambient{0.0f}; // added to every lit surface, times its color
  // Image-based lighting (see ibl.h): 0 none, 1 one color from every direction, 2 the cube maps of the sky's image
  int environmentMode = 0;
  glm::vec3 environmentColor{0.0f}; // mode 1: the color; mode 2: the factor the maps are multiplied by
  float environmentRotation = 0.0f; // radians around +Y, the panorama's rotation
  int environmentModeB = 0;         // second sky slot when blending across areas (layers 2/3 of probeCubes)
  glm::vec3 environmentColorB{0.0f};
  float environmentRotationB = 0.0f;
  float skyBlend = 0.0f; // 0 = only slot A, 1 = only slot B
  VolumetricFog air;     // enabled: it is drawn this frame
};

enum class AreaSkyState { None, Decoding, Ready, Failed };

// One area's sky candidate for slot selection (key = index in world.areas, -1 = scene sky).
struct SkyCandidate {
  int key = -1;
  int priority = 0;
  float weight = 0.0f;
  std::string path;
  float intensity = 1.0f;
  float rotation = 0.0f;
};

// The at-most-two sky sources blended this frame: slot A, slot B (-2 = none), and blend in 0..1 (0 = A, 1 = B).
struct SkySlots {
  int a = -1;
  int b = -2;
  float blend = 0.0f;
};

// Chooses up to two sky sources from active areas and the scene sky, keeping slots stable across frames.
SkySlots resolveSkySlots(const std::vector<SkyCandidate> &areas, const SkySlots &previous);

// Resolved per-area environment overrides at a world point (blended smoothly across area bounds).
struct ResolvedAreaEnvironment {
  float skyColorWeight = 0.0f;
  glm::vec3 skyColor{0.0f};

  std::vector<SkyCandidate> skies;

  float ambientWeight = 0.0f;
  glm::vec3 ambientColor{1.0f};
  float ambientIntensity = 0.0f;
  float environmentIntensity = 1.0f;

  float fogWeight = 0.0f;
  bool fogEnabled = false;
  int fogMode = 0; // 0 = Linear, 1 = Exponential
  glm::vec3 fogColor{0.5f, 0.6f, 0.7f};
  float fogStart = 10.0f;
  float fogFinish = 100.0f;
  float fogDensity = 0.02f;

  float sunWeight = 0.0f;
  glm::vec3 sunColor{1.0f};
  float sunIntensity = 1.0f;
  glm::vec3 sunDirection{-0.3f, -1.0f, -0.3f};
  bool sunShadows = true;

  std::string music;
  int musicPriority = 0;
  float musicVolume = 1.0f;
  float musicFade = 1.5f;
};
ResolvedAreaEnvironment evaluateAreaEnvironment(const SceneWorld &world, const glm::vec3 &point);

class RenderSystem : public BaseSystem {
public:
  ~RenderSystem() override;
  void renderPipeline(SystemManager &systemManager, ComponentManager &componentManager);
  Renderer &getRenderer();
  void setShadowShaderHandle(uint32_t handle);
  void setPostProcessShaders(uint32_t tonemap, uint32_t bloomDownsample, uint32_t bloomUpsample, uint32_t composite) {
    m_tonemapShader = tonemap;
    m_bloomDownsampleShader = bloomDownsample;
    m_bloomUpsampleShader = bloomUpsample;
    m_compositeShader = composite;
  }
  // The antialiasing and upscaling filters (assets/shaders/fxaa.frag, fsrEasu.frag, fsrRcas.frag)
  void setAntialiasingShaders(uint32_t fxaa, uint32_t easu, uint32_t rcas) {
    m_fxaaShader = fxaa;
    m_easuShader = easu;
    m_rcasShader = rcas;
  }
  void setSkyboxShader(uint32_t handle) { m_skyboxShader = handle; }
  void setEditorGridShader(uint32_t handle) { m_editorGridShader = handle; }
  void setEditorGridEnabled(bool enabled) { m_editorGridEnabled = enabled; }
  void setAreaEnvironment(const ResolvedAreaEnvironment &env) { m_areaEnv = env; }
  const ResolvedAreaEnvironment &areaEnvironment() const { return m_areaEnv; }
  void setEntityManager(const EntityManager *entityManager) { m_entityManager = entityManager; }
  void markBatchesDirty();
  // The seconds custom surface shaders see as `time`: the game clock (the engine sets it every frame)
  void setShaderTime(float seconds) { m_shaderTime = seconds; }
  // Forgets what was drawn before (batches, point shadows), after the entities were replaced wholesale
  void resetCaches() {
    m_batchesDirty = true;
    for (uint64_t &signature : m_pointShadowSignatures)
      signature = 0;
  }
  // The fog and ambient light of the frame being drawn (the particle pass reads it after the lit pass)
  const SceneEnvironment &getEnvironment() const { return m_environment; }
  // Ambient occlusion (see ssao.h). On by default. The scene's Skybox, when it has one, decides radius and intensity
  // (the level's look); the settings given here are what a scene without a Skybox gets, and setSsaoSettings also
  // writes radius and intensity into the scene's Skybox when it has one.
  void setSsaoEnabled(bool enabled) { m_ssaoEnabled = enabled; }
  bool ssaoEnabled() const { return m_ssaoEnabled; }
  void setSsaoSettings(const SsaoSettings &settings) { m_ssaoSettings = settings.clamped(); }
  const SsaoSettings &ssaoSettings() const { return m_ssaoSettings; }
  // Shows the AO alone instead of the image (an editor tuning aid)
  void setSsaoDebugView(bool enabled) { m_ssaoDebugView = enabled; }
  bool ssaoDebugView() const { return m_ssaoDebugView; }
  void shutdownSsao() {
    m_ssao.shutdown();
    m_depthPrepass.shutdown();
  }
  // Screen-space reflections (see ssr.h). Player-permission flag is on by default; a scene's Skybox decides whether
  // the scene wants SSR (off by default).
  void setSsrEnabled(bool enabled);
  bool ssrEnabled() const { return m_ssrEnabled; }
  void setSsrSettings(const SsrSettings &settings) { m_ssrSettings = settings.clamped(); }
  const SsrSettings &ssrSettings() const { return m_ssrSettings; }
  void setSsrDebugView(bool enabled) { m_ssrDebugView = enabled; }
  bool ssrDebugView() const { return m_ssrDebugView; }
  GLuint ssrTexture() const { return m_ssr.texture(); }
  bool ssrHasHistory() const { return m_ssr.hasHistory(); }
  void invalidateTemporalHistory() {
    m_ssr.invalidateHistory();
    m_taa.invalidateHistory();
  }
  GLuint depthPrepassSurfaceTexture() const { return m_depthPrepass.surfaceTexture(); }
  int depthPrepassWidth() const { return m_depthPrepass.width(); }
  // Number of opaque color copies (blits) performed for transparent SSR or refraction (readable in tests)
  uint64_t opaqueCopyCount() const { return m_opaqueCopyCount; }
  void shutdownSsr() {
    m_ssr.shutdown();
    m_depthPrepass.releaseSurface();
  }
  // The sun's farthest shadows are drawn every other frame. Off in deterministic runs.
  void setFarShadowsEveryOther(bool enabled) { m_farCascadeEveryOther = enabled; }
  // Cut-out materials (leaves) are drawn depth first, then lit where they are seen: they overlap a lot, and what is
  // hidden costs as much as what shows. Looks the same; off only to compare.
  void setCutOutDepthFirst(bool enabled) { m_cutOutDepthFirst = enabled; }
  // Temporal antialiasing (see taa.h), over whatever MSAA and FXAA do. Off by default.
  void setTaaEnabled(bool enabled);
  bool taaEnabled() const { return m_taaEnabled; }
  // How much the picture is sharpened while it is on, 0 to 1
  void setTaaSharpness(float amount);
  float taaSharpness() const { return m_taaSharpness; }
  // How many models moved by themselves in the last frame drawn with it
  int taaMovingModels() const { return m_movingModels; }
  // Whether TAAU (temporal upscaling to display resolution) was active in the last frame
  bool taaUpscaling() const { return m_taaUpscaling; }
  // Size of the TAA history buffer (display size while TAAU is active, render size otherwise)
  glm::ivec2 taaHistorySize() const { return m_taa.historySize(); }
  // How many times TAA dropped its accumulated history (display resize, camera change, or invalidation)
  int taaHistoryResets() const { return m_taa.historyResets(); }
  // How finely the scene's volumetric fog is drawn, or not at all (see volumetricFog.h)
  void setVolumetricFogQuality(VolumetricFogQuality quality);
  VolumetricFogQuality volumetricFogQuality() const { return m_fogQuality; }
  void shutdownTaaAndFog() {
    m_taa.shutdown();
    m_fog.shutdown();
  }
  // Clustered lighting (see clusteredLights.h): the light buffers and what the last view put in them. The heat map
  // colors the scene by how many lights each pixel's cluster has (an editor aid).
  void setLightHeatMap(bool enabled) { m_lightHeatMap = enabled; }
  bool lightHeatMap() const { return m_lightHeatMap; }
  const ClusteredLights::Stats &lightStats() const { return m_clusters.stats(); }
  void shutdownLights() { m_clusters.shutdown(); }
  void shutdownIbl();
  const Ibl &ibl() const { return m_ibl; }
  // Area sky cache state (for tests and editor status)
  int areaSkyCount(AreaSkyState state) const;
  bool areaSkyReady(const std::string &path) const;
  AreaSkyState areaSkyState(const std::string &path) const;
  int areaSkyBuildCount() const { return m_areaSkyBuildCount; }
  int areaSkyDecodesInFlight() const;
  // The most area sky decodes that ran at once
  int areaSkyPeakDecodes() const { return m_areaSkyPeakDecodes; }
  double lastAreaSkyDecodeMs() const { return m_lastAreaSkyDecodeMs; }
  double lastAreaSkyGpuMs() const { return m_lastAreaSkyGpuMs; }
  // Cubemaps (see cubemaps.h): their data, array and per-draw choice
  Cubemaps &cubemaps() { return m_cubemaps; }
  const Cubemaps &cubemaps() const { return m_cubemaps; }
  void shutdownProbes() {
    m_cubemaps.shutdown();
    m_lightProbes.shutdown();
    m_lightmaps.shutdown();
  }
  // Draws the scene from the probe entity's position into a cube (a face at a time, with the sun's and the lights'
  // shadows, the sky, transparent surfaces; no ambient occlusion, post-processing, particles or other probes) and turns
  // it into the probe's reflections and diffuse light. Does not store the result (Cubemaps::setData does).
  // Needs the GL context and may be called between frames; it restores the framebuffer and viewport it found. Empty
  // when the entity is not a probe with a Transform.
  std::optional<ProbeData> captureProbe(SystemManager &systemManager, ComponentManager &componentManager,
                                        Entity entity);
  // For a lighting bake (Engine::bakeLighting): the scene's sky as it lights things
  void bakeSky(ComponentManager &componentManager, bool gammaCorrect, struct LightBakeScene &scene);
  Lightmaps &lightmaps() { return m_lightmaps; }
  LightProbes &lightProbes() { return m_lightProbes; }
  // How long the last capture took, in milliseconds (the faces, the pre-filtering and reading it back)
  double lastCaptureMs() const { return m_lastCaptureMs; }
  // Levels of detail (see Mesh::lodCount): each model is drawn at the coarsest level whose simplification error, seen
  // from the camera, is under kLodPixelThreshold pixels times the bias, and every pass of the frame (the depth prepass,
  // the lit pass, the sun's cascades, the point light faces) uses that level, so shadows match what is drawn. A bias
  // above 1 takes coarser levels sooner, below 1 later; 0 turns levels of detail off (clamped to 0..kMaxLodBias).
  // A probe's capture always draws full detail.
  static constexpr float kLodPixelThreshold = 1.0f;
  static constexpr float kMaxLodBias = 8.0f;
  void setLodBias(float bias) { m_lodBias = std::clamp(bias > 0.0f ? bias : 0.0f, 0.0f, kMaxLodBias); }
  float lodBias() const { return m_lodBias; }
  // Impostors (see impostors.h): models under kImpostorPixels across on the screen, times the LOD bias, are drawn as a
  // picture of themselves on one quad (Model::impostor). Not animated or see-through ones, nor those with a shader or a
  // part of their own hidden. Their shadows stay the mesh's. On by default; a cubemap's capture draws the models.
  static constexpr float kImpostorPixels = 96.0f;
  void setImpostors(bool enabled) { m_impostorsEnabled = enabled; }
  bool impostorsEnabled() const { return m_impostorsEnabled; }
  // Models that were drawn as one in the last frame, and the kinds of model that have pictures
  int impostorCount() const { return static_cast<int>(m_impostorModels.size()); }
  int impostorAtlases() const { return m_impostors.atlasCount(); }
  // Whether what appears during play (a streamed area's cubemaps and light probes, a model's impostor pictures) is
  // made ready over several frames instead of in the one that finds it; `waitFrame`: this frame has enough to do, the
  // baked light starts in the next
  void setSpreadWork(bool bakedLight, bool impostors, bool waitFrame) {
    m_bakedLightWaits = waitFrame;
    m_cubemaps.setSpread(bakedLight);
    m_lightProbes.setSpread(bakedLight);
    m_impostors.setSpread(impostors);
  }
  uint64_t impostorWarmUps() const { return m_impostorWarmUps; } // for tests
  // Calls visit(texture) with every texture of ResourceSystem held outside the materials: the skies' and the decals'
  template <typename Visit> void forEachHeldTexture(Visit visit) const {
    if (m_skyboxTexture != 0)
      visit(m_skyboxTexture);
    for (const auto &[path, sky] : m_areaSkyCache)
      if (sky.panoramaTexture != 0)
        visit(sky.panoramaTexture);
    m_decals.forEachTexture(visit);
  }
  void forgetReleasedImpostors(const ResourceSystem &resources) { m_impostors.forgetReleased(resources); }
  void shutdownImpostors() { m_impostors.shutdown(); }
  Decals &decals() { return m_decals; }
  // The game's time, and what the Decal components paint
  void setDecalContext(float time, Decals::Test isStatic, bool running) {
    m_decalTime = time;
    m_decalRunning = running;
    m_decalSurfaces = std::move(isStatic);
  }
  void setTerrainShadowShader(uint32_t shadow) { m_terrainShadowShader = shadow; }
  // Pre-compiles the lazy lit variants (and volumetric fog shaders) the loaded scene needs before the first frame
  void prepareSceneShaders(ComponentManager &componentManager, ResourceSystem &resourceSystem);
  void reloadVolumetricFogShaders() { m_fog.reloadShaders(); }
  const TerrainRenderer &terrains() const { return m_terrains; }
  void shutdownTerrain() { m_terrains.shutdown(); }
  // Triangles the shadow passes (sun and points) sent in the last frame; Renderer's stats have the frame's whole count
  int getShadowTriangles() const { return m_shadowTriangles; }
  // Models skipped by frustum culling in the last rendered frame
  int getCulledCount() const { return m_culledCount; }

  // Occlusion culling: models hidden behind large opaque ones are not drawn by the camera's passes (the depth prepass,
  // the lit pass, the transparent pass). Each frame the CPU draws the occluders' triangles into a small depth image
  // (OcclusionBuffer) and tests every other model's bounding box against it, so what is hidden is decided from the
  // frame's own transforms: nothing is carried over from earlier frames, and a camera that jumps sees the right thing.
  // Shadow passes and probe captures never use it (a hidden model can cast a visible shadow). On by default.
  // Which models occlude: Model::occluder (Auto: opaque, not skinned, not custom-shaded, with no body or a static one,
  // at most kMaxAutoOccluderTriangles triangles, and big on screen); which can be hidden: Model::occludable.
  void setOcclusionCulling(bool enabled) { m_occlusionEnabled = enabled; }
  bool occlusionCulling() const { return m_occlusionEnabled; }
  static constexpr int kMaxAutoOccluderTriangles = 2000; // a mesh with more is not an occluder unless it says so
  static constexpr int kMaxOccluderTriangles = 20000;    // drawn into the buffer per frame, nearest first
  static constexpr float kMinOccluderScreenSize = 0.15f; // the radius, as a share of the screen's half height
  struct OcclusionStats {
    bool active = false;       // the buffer was made this frame (on, and a perspective camera)
    int occluders = 0;         // models drawn into it
    int occluderTriangles = 0; // triangles that reached it
    int tested = 0;            // models tested against it
    int culled = 0;            // models found hidden: they were not drawn
    float coverage = 0.0f;     // the share of the buffer an occluder covers
    double milliseconds = 0.0; // gathering, drawing the occluders and testing, on the CPU
  };
  const OcclusionStats &occlusionStats() const { return m_occlusionStats; }
  // Whether the model was found hidden in the last frame drawn
  bool isOccluded(Entity entity) const {
    return entity >= 0 && static_cast<size_t>(entity) < m_occluded.size() && m_occluded[static_cast<size_t>(entity)];
  }
  // The buffer as a picture in a corner of the editor's Game view (an aid for finding why something is or is not
  // culled): when on, each frame's buffer is also made into a texture
  void setOcclusionDebugView(bool enabled) { m_occlusionDebugView = enabled; }
  bool occlusionDebugView() const { return m_occlusionDebugView; }
  GLuint occlusionDebugTexture() const { return m_occlusionDebugTexture; }
  glm::ivec2 occlusionDebugSize() const { return {m_occlusionBuffer.width(), m_occlusionBuffer.height()}; }
  void shutdownOcclusion();
  // Point lights with a cube shadow map, and how many of them had to render it again in the last frame
  int getPointShadowCount() const { return m_pointShadowCount; }
  int getPointShadowUpdates() const { return m_pointShadowUpdates; }

private:
  // Entities with at least one part whose material uses the batch's shader
  using RenderBatch = std::vector<Entity>;

  // Draws sharing mesh, submesh and material, gathered every frame for instancing.
  // Grouped per frame, not per rebuild, because material handles can change without dirtying the batches.
  struct InstanceItem {
    uint32_t meshHandle;
    uint32_t indexStart; // a range of parts merged by material, see forEachDrawRange
    uint32_t indexCount;
    uint32_t materialHandle;
    uint32_t probes;       // the cubemaps that light it (Cubemaps::select): draws with others cannot share a call
    InstanceData instance; // with the instance's joints, if it is skinned
  };

  // Shared depth prepass target, ambient occlusion, and screen-space reflections
  DepthPrepass m_depthPrepass;
  Ssao m_ssao;
  SsaoSettings m_ssaoSettings;
  bool m_ssaoEnabled = true;
  bool m_ssaoDebugView = false;
  Ssr m_ssr;
  SsrSettings m_ssrSettings;
  bool m_ssrEnabled = true;
  bool m_ssrDebugView = false;
  uint64_t m_opaqueCopyCount = 0;
  uint64_t m_lastActiveCameraGen = 0;

  Taa m_taa;
  bool m_taaEnabled = false;
  bool m_taaUpscaling = false;
  float m_taaSharpness = AntialiasingSettings().taaSharpness;
  // Where each model was drawn in the last frame, kept while that antialiasing is on
  struct DrawnModel {
    glm::mat4 before{1.0f}, now{1.0f};
    int frame = -1; // of Taa::frame
    bool knownBefore = false;
    bool countedMoving = false;
  };
  std::unordered_map<Entity, DrawnModel> m_drawnModels;
  std::vector<InstanceItem> m_movingItems; // this frame's models that moved, with the instance data motion.vert takes
  std::unordered_map<Entity, int> m_beforeJointOffsets;
  std::vector<glm::vec4> m_beforeJointTexels;
  float m_beforeShaderTime = 0.0f;
  int m_movingModels = 0;
  // Whether the model moved since the last frame; `motion` becomes what motion.vert takes of it
  bool movedSinceLastFrame(Entity entity, const glm::mat4 &model, int jointOffset, InstanceData &motion,
                           bool alwaysMoving = false);
  void drawMotion(ResourceSystem &resourceSystem, GLuint sceneDepth);
  VolumetricFogRenderer m_fog;
  VolumetricFogQuality m_fogQuality = VolumetricFogQuality::Medium;

  ClusteredLights m_clusters;
  bool m_lightHeatMap = false;

  OcclusionBuffer m_occlusionBuffer;
  bool m_occlusionEnabled = true;
  bool m_occlusionDebugView = false;
  OcclusionStats m_occlusionStats;
  std::vector<uint8_t> m_occluded; // by entity: found hidden this frame
  GLuint m_occlusionDebugTexture = 0;
  std::vector<uint8_t> m_occlusionImage;
  // Fills m_occluded for the camera's view; see setOcclusionCulling
  void updateOcclusion(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                       TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                       const glm::vec4 *frustumPlanes);

  std::unordered_map<uint32_t, RenderBatch> m_renderBatches;
  std::vector<InstanceItem> m_instanceItems;
  std::vector<std::pair<uint32_t, std::vector<InstanceItem>>> m_cutOutItems; // by shader
  bool m_cutOutDepthFirst = true;
  std::vector<InstanceData> m_instanceData;
  bool m_batchesDirty = true;
  uint32_t m_seenShaderRevision = 0; // ResourceSystem::shaderRevision() when the batches were last built
  float m_shaderTime = 0.0f;
  int m_culledCount = 0;
  float m_lodBias = 1.0f;
  int m_shadowTriangles = 0;
  TerrainRenderer m_terrains;
  uint32_t m_terrainShadowShader = 0;
  // In a shadow pass, whose own shader is put back
  void drawTerrainShadows(Shader &depthShader, const glm::mat4 &viewProjection, const glm::vec3 &eye,
                          ComponentManager &componentManager, ResourceSystem &resourceSystem);
  float terrainDetail() const { return m_lodBias > 0.0f ? 1.0f / std::clamp(m_lodBias, 0.25f, 4.0f) : 1e6f; }
  // Not drawn now, because of a far model (see FarModel). A capture (of a cubemap) sees from wherever it is, so it has
  // what those stand for.
  bool leftOut(const Model &model) const {
    return model.farState == FarState::StandInAway ||
           model.farState == (m_capturing ? FarState::StandIn : FarState::StoodInFor);
  }
  Impostors m_impostors;
  Decals m_decals;
  float m_decalTime = 0.0f;
  bool m_decalRunning = false;
  Decals::Test m_decalSurfaces;
  bool m_impostorsEnabled = true;
  // Drivers finish compiling a shader when it is first drawn with the frame's targets and blending, which takes tens of
  // milliseconds the first time a game runs. The impostors' first draw comes in the middle of play, when something gets
  // far, so what they need is drawn once with the scene's first frame instead, where nothing of it shows.
  bool m_impostorsExpected = false;   // the scene has models that may become one (prepareSceneShaders)
  std::set<int> m_impostorsWarmedFor; // the settings it was done with: they decide what is compiled
  uint64_t m_impostorWarmUps = 0;
  struct ImpostorModel {
    Entity entity;
    const Impostors::Atlas *atlas;
    float distance; // from the camera
    int fade;       // see impostorFade
  };
  static constexpr int kFadeSteps = 32;        // what is at the same step is drawn together
  std::vector<ImpostorModel> m_impostorModels; // this frame's
  std::vector<InstanceData> m_impostorInstances;
  // Which models the frame draws as impostors (Model::drawnAsImpostor), and the pictures of those that ask for them
  void updateImpostors(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                       TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                       float deltaTime);
  // How far a model is into being its impostor, of kFadeSteps. Neither is moved or left out at once, so nothing jumps:
  // to kSolidFade the impostor fades in behind what is nearer of the mesh; from there it is solid, and the mesh fades
  // out over it.
  int impostorFade(const struct Model &model) const;
  static constexpr int kSolidFade = kFadeSteps / 2;
  bool drawnAsImpostor(const struct Model &model) const { return impostorFade(model) >= kSolidFade; }
  uint32_t m_shadowShaderHandle = 0;
  uint32_t m_tonemapShader = 0;
  uint32_t m_bloomDownsampleShader = 0;
  uint32_t m_bloomUpsampleShader = 0;
  uint32_t m_compositeShader = 0;
  uint32_t m_fxaaShader = 0;
  uint32_t m_easuShader = 0;
  uint32_t m_rcasShader = 0;
  Renderer m_renderer;
  const EntityManager *m_entityManager = nullptr;
  // The first Skybox component's panorama, behind the opaque geometry
  SceneEnvironment m_environment;
  Ibl m_ibl;
  Cubemaps m_cubemaps;
  bool m_bakedLightWaits = false; // see setSpreadWork
  LightProbes m_lightProbes;
  Lightmaps m_lightmaps;
  bool m_capturing = false; // a probe's capture is being drawn
  double m_lastCaptureMs = 0.0;
  uint32_t m_skyboxShader = 0;
  std::string m_skyboxPath; // what m_skyboxTexture shows
  GLuint m_skyboxTexture = 0;
  struct DrawSkyState {
    int modeA = 0; // 0 = clearColor, 1 = panorama texture
    int modeB = 0;
    GLuint texA = 0;
    GLuint texB = 0;
    float intensityA = 1.0f;
    float intensityB = 1.0f;
    float rotationA = 0.0f; // radians
    float rotationB = 0.0f;
    glm::vec3 clearColor{0.0f}; // already in scene space (linear when gammaCorrect)
    float blend = 0.0f;
  };
  DrawSkyState m_drawSky;
  void drawSkybox(ResourceSystem &resourceSystem, const glm::mat4 &view, const glm::mat4 &projection,
                  bool gammaCorrect);
  uint32_t m_editorGridShader = 0;
  bool m_editorGridEnabled = false;
  ResolvedAreaEnvironment m_areaEnv;
  void drawEditorGrid(ResourceSystem &resourceSystem, const glm::mat4 &view, const glm::mat4 &projection,
                      const glm::vec3 &cameraPos, bool gammaCorrect);

  void rebuildRenderBatches(ComponentManager &componentManager, ResourceSystem &resourceSystem);
  // Chooses every model's level of detail for the frame from the camera and stores it in Model::lodLevel
  void updateLods(ComponentManager &componentManager, ResourceSystem &resourceSystem, TransformSystem &transformSystem,
                  const glm::mat4 &view, const glm::mat4 &projection);
  // The level a model is drawn at in this pass: its chosen one, or full detail for a probe's capture and a model that
  // opted out
  int drawLevel(const Model &model, const Mesh &mesh) const;

  // A probe's capture in progress (see captureProbe): where from, how big, and what it made
  struct ProbeCapture {
    glm::vec3 position{0.0f};
    int resolution = 128;
    std::string areaSkyPath; // non-empty when the probe is inside (weight 1) an area with a sky
    float areaSkyIntensity = 1.0f;
    float areaSkyRotation = 0.0f; // degrees
    ProbeData result;
    bool ok = false;
  };
  // The whole frame, or with `capture` the six faces of a probe's cube instead of the camera's view
  class Frame; // one drawing of the scene, see renderFrame.h
  void drawPipeline(SystemManager &systemManager, ComponentManager &componentManager, ProbeCapture *capture);

  // What the main pass needs from the sun's shadow cascades
  struct DirectionalShadow {
    bool active = false;
    glm::mat4 matrices[EngineConfig::SHADOW_CASCADES]; // world to each cascade's light space
    float splits[EngineConfig::SHADOW_CASCADES] = {};  // where each cascade ends, in distance along the view
    float texels[EngineConfig::SHADOW_CASCADES] = {};  // the world size of one shadow texel in each cascade
  };
  // The farthest cascade as last drawn, for the frame after to use again
  struct FarCascade {
    bool valid = false;
    glm::mat4 matrix{1.0f};
    glm::vec3 center{0.0f}, lightDir{0.0f};
    float radius = 0.0f, split = 0.0f;
  };
  FarCascade m_farCascade;
  bool m_farCascadeEveryOther = true;
  // The first directional light's shadow, in cascades fitted to the camera's view out to its shadowDistance
  // The sun's direction turned toward the area's, by how much of the area's sun applies
  glm::vec3 areaSunDirection(const glm::vec3 &sceneDirection) const;
  DirectionalShadow renderDirectionalShadow(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                                            TransformSystem &transformSystem, LightSystem &lightSystem,
                                            const Camera &camera, const glm::mat4 &view, float aspect);
  // A depth cube map per caster: six 90-degree views, one per face
  void renderPointShadows(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                          TransformSystem &transformSystem, const std::vector<PointShadowCaster> &casters);
  // Every model that can cast a shadow this frame, with its matrix and world bounding sphere, sorted by mesh.
  // Gathered once and reused by each shadow pass (3 sun cascades, 6 faces per point light).
  struct ShadowCaster {
    uint32_t meshHandle;
    glm::mat4 model;
    glm::vec3 center;
    float radius;
    const std::vector<glm::mat4> *joints = nullptr; // skinned: its pose this frame (for the point light signature)
    int jointOffset = -1;                           // and where it is in the joint buffer
    int level = 0;                                  // the level of detail it is drawn at
  };
  // Skinned models: every pose of the frame goes into the joint buffer once (gatherJoints), and each draw says where
  // its joints start. jointOffsetOf is -1 for an entity that is not skinned or has no pose.
  class AnimationSystem *m_animation = nullptr;
  std::unordered_map<Entity, int> m_jointOffsets;
  std::vector<glm::vec4> m_jointTexels;
  std::unordered_map<const std::vector<glm::mat4> *, int> m_jointSlots; // a pose already in the buffer, by address
  std::unordered_map<uint32_t, int> m_meshJointSlots;                   // the first pose placed for each mesh
  bool m_jointOverflowWarned = false;
  void gatherJoints(ComponentManager &componentManager, ResourceSystem &resourceSystem);
  int jointOffsetOf(Entity entity) const;
  std::vector<ShadowCaster> m_shadowCasters;
  // Models with parts whose custom shader reshapes or cuts them (see CustomShader::shadowHandle). Those are drawn by
  // index range: `plain` with the depth shader like any caster, `custom` with the shadow variant of the part's
  // shader and the part's values. Models without such parts stay in m_shadowCasters, drawn as they always were.
  struct ShadowRange {
    uint32_t indexStart;
    uint32_t indexCount;
    uint32_t material;
    const struct CustomShader *shader; // null in `plain`
  };
  struct CustomShadowCaster {
    uint32_t meshHandle;
    glm::mat4 model;
    glm::vec3 center;
    float radius;
    const std::vector<glm::mat4> *joints = nullptr;
    int jointOffset = -1;
    int level = 0;
    std::vector<ShadowRange> plain;
    std::vector<ShadowRange> custom;
  };
  std::vector<CustomShadowCaster> m_customShadowCasters;
  ResourceSystem *m_resourceSystemForSignature = nullptr; // for the materials' values in pointShadowSignature
  glm::vec3 m_shadowViewPos{0.0f}; // the camera, for `viewDir` in a custom shader's surface() during the shadow passes
  bool m_shadowCastersGathered = false; // reset every frame; gathered by the first shadow pass that needs them

  // What each point shadow slot's cube map shows (see pointShadowSignature); 0 when it shows nothing yet.
  // A light renders its cube map again only when this changes, so still lights in a still scene cost nothing.
  uint64_t m_pointShadowSignatures[EngineConfig::MAX_POINT_SHADOWS] = {};
  int m_pointShadowCount = 0;
  int m_pointShadowUpdates = 0;
  uint64_t pointShadowSignature(const PointShadowCaster &light) const;
  void gatherShadowCasters(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                           TransformSystem &transformSystem);
  // Draws the gathered casters inside `viewProjection` into the bound depth target with the shadow shader
  void drawShadowCasters(Shader &depthShader, const glm::mat4 &viewProjection, ResourceSystem &resourceSystem);
  void drawCustomShadowCasters(Shader &depthShader, const glm::mat4 &viewProjection, ResourceSystem &resourceSystem);

  // Sorts m_instanceItems into runs of identical keys and calls drawRun(firstItem, instanceCount) for each,
  // with the run's instances already uploaded.
  template <typename SameRun, typename DrawRun> void drawInstanceRuns(SameRun sameRun, DrawRun drawRun);

  // Per-area sky IBL cache: decoded off the main thread, one GPU build per frame, LRU evicted past kMaxAreaSkyEntries.
  // A Decoding entry without a future waits for a free decode (at most kMaxAreaSkyDecodes run at once, each image
  // ~100 MB at 4K); a Ready entry with a future is being rebuilt (gamma changed) and keeps its maps until then.
  struct AreaSkyEntry {
    AreaSkyState state = AreaSkyState::Decoding;
    std::future<Ibl::DecodedImage> decodeFuture;
    bool gamma = false; // the gamma setting its maps were built with
    std::vector<uint16_t> irradianceTexels;
    GLuint prefiltered = 0;
    uint32_t panoramaTexture = 0;
    uint64_t lastUsedFrame = 0;
    int revision = 0;
    float appear = 0.0f; // fades 0->1 over 0.5 s when ready while focus is in its blend zone
  };
  static constexpr size_t kMaxAreaSkyEntries = 8;
  static constexpr int kMaxAreaSkyDecodes = 2;
  int m_areaSkyPeakDecodes = 0;
  // Maps replaced by a rebuild, deleted the next frame, once the cube map array no longer names them
  std::vector<GLuint> m_retiredAreaSkyTextures;
  std::unordered_map<std::string, AreaSkyEntry> m_areaSkyCache;
  int m_areaSkySceneId = -1;
  // Time shown since the active scene changed, on the appear fade's clock (game time, at most 0.1 s a frame, so the
  // stalls of a load count little): a sky ready within kAreaSkyLoadWindow of it is part of the load and shows at once,
  // without the appear fade, so a scene opened inside an area starts with that area's sky
  float m_areaSkySceneShownTime = 0.0f;
  static constexpr float kAreaSkyLoadWindow = 0.5f;
  std::vector<std::string> m_areaSkyScenePaths;
  uint64_t m_areaSkyFrame = 0;
  int m_areaSkyNextRevision = 100000; // distinct from scene Ibl::generations()
  int m_areaSkyBuildCount = 0;
  double m_lastAreaSkyDecodeMs = 0.0;
  double m_lastAreaSkyGpuMs = 0.0;
  SkySlots m_lastSkySlots;
  std::string m_activeSlotAPath;
  std::string m_activeSlotBPath;
  float m_lastSkyFadeTime = -1.0f;
  std::chrono::steady_clock::time_point m_lastSkyFadeWall{};

  void updateAreaSkyCache(ResourceSystem &resourceSystem, bool gammaCorrect);
  void evictAreaSkyCache();
  void shutdownAreaSkyCache();
};
