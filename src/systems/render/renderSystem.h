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
#include "systems/render/drawList.h"
#include "systems/render/impostors.h"
#include "systems/render/lightmaps.h"
#include "systems/render/materialData.h"
#include "systems/render/sceneModels.h"
#include "systems/render/sceneShaders.h"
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
struct Camera;
struct Frustum;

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
  Renderer &getRenderer() { return m_renderer; }
  const Renderer &getRenderer() const { return m_renderer; }
  // Lets go of everything on the GPU
  void shutdown();
  void setEditorGridEnabled(bool enabled) { m_editorGridEnabled = enabled; }
  void setAreaEnvironment(const ResolvedAreaEnvironment &env) { m_areaEnv = env; }
  const ResolvedAreaEnvironment &areaEnvironment() const { return m_areaEnv; }
  void setEntityManager(const EntityManager *entityManager) { m_entityManager = entityManager; }
  // The seconds the shaders see as `time`, by which decals fade too: the game clock (the engine sets it every frame)
  void setShaderTime(float seconds) { m_shaderTime = seconds; }
  float shaderTime() const { return m_shaderTime; }
  // Forgets what the shadow maps show, after the entities were replaced wholesale
  void resetCaches() {
    std::fill(std::begin(m_pointShadowSignatures), std::end(m_pointShadowSignatures), 0);
    std::fill(std::begin(m_sunShadowMaps), std::end(m_sunShadowMaps), SunShadowMap());
  }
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
  // Screen-space reflections (see ssr.h). Player-permission flag is on by default; a scene's Skybox decides whether
  // the scene wants SSR (off by default).
  void setSsrEnabled(bool enabled);
  bool ssrEnabled() const { return m_ssrEnabled; }
  void setSsrSettings(const SsrSettings &settings) { m_ssrSettings = settings.clamped(); }
  const SsrSettings &ssrSettings() const { return m_ssrSettings; }
  void setSsrDebugView(bool enabled) { m_ssrDebugView = enabled; }
  bool ssrDebugView() const { return m_ssrDebugView; }
  gpu::Texture ssrTexture() const { return m_ssr.texture(); }
  bool ssrHasHistory() const { return m_ssr.hasHistory(); }
  void invalidateTemporalHistory() {
    m_ssr.invalidateHistory();
    m_taa.invalidateHistory();
  }
  const DepthPrepass &depthPrepass() const { return m_depthPrepass; }
  const SceneShaders &sceneShaders() const { return m_sceneShaders; }
  // Number of opaque color copies performed for transparent SSR or refraction (readable in tests)
  uint64_t opaqueCopyCount() const { return m_opaqueCopyCount; }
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
  // Clustered lighting (see clusteredLights.h): the light buffers and what the last view put in them. The heat map
  // colors the scene by how many lights each pixel's cluster has (an editor aid).
  void setLightHeatMap(bool enabled) { m_lightHeatMap = enabled; }
  bool lightHeatMap() const { return m_lightHeatMap; }
  const ClusteredLights::Stats &lightStats() const { return m_clusters.stats(); }
  const Ibl &ibl() const { return m_ibl; }
  // Area sky cache state (for tests and editor status)
  int areaSkyCount(AreaSkyState state) const;
  bool areaSkyReady(const std::string &path) const;
  AreaSkyState areaSkyState(const std::string &path) const;
  int areaSkyBuildCount() const { return m_areaSkyBuildCount; }
  int areaSkyDecodesInFlight() const;
  // The most area sky decodes that ran at once
  int areaSkyPeakDecodes() const { return m_areaSkyPeakDecodes; }
  // Cubemaps (see cubemaps.h): their data, array and per-draw choice
  Cubemaps &cubemaps() { return m_cubemaps; }
  const Cubemaps &cubemaps() const { return m_cubemaps; }
  // Draws the scene from the probe entity's position into a cube (a face at a time, with the sun's and the lights'
  // shadows, the sky, transparent surfaces; no ambient occlusion, post-processing, particles or other probes) and turns
  // it into the probe's reflections and diffuse light. Does not store the result (Cubemaps::setData does).
  // Not inside a pass. Empty when the entity is not a probe with a Transform.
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
  static constexpr uint32_t kMinImpostorTriangles = 128; // a mesh this cheap is drawn as it is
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
  // Calls visit(texture) with every texture of ResourceSystem held outside the materials: the skies' and the decals'
  template <typename Visit> void forEachHeldTexture(Visit visit) const {
    if (m_skyboxTexture)
      visit(m_skyboxTexture);
    for (const auto &[path, sky] : m_areaSkyCache)
      if (sky.panorama)
        visit(sky.panorama);
    m_decals.forEachTexture(visit);
  }
  void forgetReleasedImpostors(const ResourceSystem &resources) { m_impostors.forgetReleased(resources); }
  Decals &decals() { return m_decals; }
  // What the Decal components paint
  void setDecalContext(Decals::Test isStatic, bool running) {
    m_decalRunning = running;
    m_decalSurfaces = std::move(isStatic);
  }
  // Compiles what the loaded scene needs, and has its pipelines made on other threads, ahead of its first frame
  void prepareSceneShaders(ComponentManager &componentManager, ResourceSystem &resourceSystem);
  // Whether every pixel of a transparent material has what is behind it mixed in already. `ownShader`: it is drawn with
  // its custom shader, if it has one, not with the standard one in its place
  static bool alwaysRefracts(ResourceSystem &resourceSystem, const Material &material, bool ownShader);
  const TerrainRenderer &terrains() const { return m_terrains; }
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
  gpu::Texture occlusionDebugTexture() const { return m_occlusionDebugTexture; }
  glm::ivec2 occlusionDebugSize() const { return {m_occlusionBuffer.width(), m_occlusionBuffer.height()}; }
  // Point lights with a cube shadow map, and how many of them had to render it again in the last frame
  int getPointShadowCount() const { return m_pointShadowCount; }
  int getPointShadowUpdates() const { return m_pointShadowUpdates; }
  // How many of the sun's cascades were drawn this frame: none while neither the view nor what is in it moves
  int getSunShadowUpdates() const { return m_sunShadowUpdates; }

private:
  class Frame; // one drawing of the scene, see renderFrame.h
  struct ProbeCapture;

  Renderer m_renderer;
  SceneShaders m_sceneShaders;
  MaterialTable m_materials;
  int m_preparedSamples = -1; // what prepareSceneShaders last made pipelines for; -1: it was never called
  // What a frame gathers, kept so that the next one finds the memory there
  SceneModels m_models;
  DrawList m_opaque, m_casters;
  std::vector<DrawRun> m_opaqueRuns, m_casterRuns;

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
  };
  std::unordered_map<Entity, DrawnModel> m_drawnModels;
  DrawList m_moving; // this frame's models that moved
  std::vector<DrawRun> m_movingRuns;
  std::vector<shaders::Before> m_movingBefore; // by instance of m_moving
  int m_movingModels = 0;
  float m_beforeShaderTime = 0.0f;
  VolumetricFogRenderer m_fog;
  VolumetricFogQuality m_fogQuality = VolumetricFogQuality::Medium;

  ClusteredLights m_clusters;
  bool m_lightHeatMap = false;

  OcclusionBuffer m_occlusionBuffer;
  bool m_occlusionEnabled = true;
  bool m_occlusionDebugView = false;
  OcclusionStats m_occlusionStats;
  std::vector<uint8_t> m_occluded; // by entity: found hidden this frame
  gpu::OwnedTexture m_occlusionDebugTexture;
  std::vector<uint8_t> m_occlusionImage;
  // Fills m_occluded for the camera's view; see setOcclusionCulling
  void updateOcclusion(ComponentManager &componentManager, ResourceSystem &resourceSystem,
                       TransformSystem &transformSystem, const glm::mat4 &view, const glm::mat4 &projection,
                       const Frustum &frustum);

  bool m_cutOutDepthFirst = true;
  float m_shaderTime = 0.0f;
  int m_culledCount = 0;
  float m_lodBias = 1.0f;
  int m_shadowTriangles = 0;
  TerrainRenderer m_terrains;
  float terrainDetail() const { return m_lodBias > 0.0f ? 1.0f / std::clamp(m_lodBias, 0.25f, 4.0f) : 1e6f; }
  // Not drawn now, because of a far model (see FarModel). A capture (of a cubemap) sees from wherever it is, so it has
  // what those stand for.
  bool leftOut(const Model &model) const {
    return model.farState == FarState::StandInAway ||
           model.farState == (m_capturing ? FarState::StandIn : FarState::StoodInFor);
  }
  Impostors m_impostors;
  Decals m_decals;
  bool m_decalRunning = false;
  Decals::Test m_decalSurfaces;
  bool m_impostorsEnabled = true;
  struct ImpostorModel {
    const SceneModel *source;
    const Impostors::Atlas *atlas;
    float distance; // from the camera
    int fade;       // see impostorFade
  };
  static constexpr int kFadeSteps = 32;        // what is at the same step is drawn together
  std::vector<ImpostorModel> m_impostorModels; // this frame's
  // Which models the frame draws as impostors (Model::drawnAsImpostor), and the pictures of those that ask for them
  void updateImpostors(ResourceSystem &resourceSystem, const glm::mat4 &view, const glm::mat4 &projection,
                       float deltaTime);
  // How far a model is into being its impostor, of kFadeSteps. Neither is moved or left out at once, so nothing jumps:
  // to kSolidFade the impostor fades in behind what is nearer of the mesh; from there it is solid, and the mesh fades
  // out over it.
  int impostorFade(const struct Model &model) const;
  static constexpr int kSolidFade = kFadeSteps / 2;
  bool drawnAsImpostor(const struct Model &model) const { return impostorFade(model) >= kSolidFade; }
  const EntityManager *m_entityManager = nullptr;
  Ibl m_ibl;
  Cubemaps m_cubemaps;
  bool m_bakedLightWaits = false; // see setSpreadWork
  LightProbes m_lightProbes;
  Lightmaps m_lightmaps;
  bool m_capturing = false; // a probe's capture is being drawn
  double m_lastCaptureMs = 0.0;
  std::string m_skyboxPath; // what m_skyboxTexture shows
  gpu::Texture m_skyboxTexture;
  bool m_editorGridEnabled = false;
  ResolvedAreaEnvironment m_areaEnv;
  // Chooses every model's level of detail for the frame from the camera and stores it in Model::lodLevel
  void updateLods(const glm::mat4 &view, const glm::mat4 &projection);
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
  // The farthest cascade as last drawn, for the frame after to use again
  struct FarCascade {
    bool valid = false;
    glm::mat4 matrix{1.0f};
    glm::vec3 center{0.0f}, lightDir{0.0f};
    glm::vec3 corners[8] = {}; // of what the camera saw of it
    float radius = 0.0f, split = 0.0f;
  };
  FarCascade m_farCascade;
  bool m_farCascadeEveryOther = true;
  // The sun's direction turned toward the area's, by how much of the area's sun applies
  glm::vec3 areaSunDirection(const glm::vec3 &sceneDirection) const;

  // Skinned models: every pose of the frame goes to the GPU once, and each draw says where its joints start. With the
  // temporal antialiasing, the last frame's too.
  struct Joints {
    std::vector<glm::mat3x4> matrices; // rows of affine matrices
    struct Pose {
      int first = -1; // -1: it is not skinned, or has no pose
      size_t count = 0;
    };
    std::unordered_map<Entity, Pose> poses;
    Pose poseOf(Entity entity) const {
      const auto found = poses.find(entity);
      return found == poses.end() ? Pose() : found->second;
    }
    int of(Entity entity) const { return poseOf(entity).first; }
  };
  Joints m_joints, m_beforeJoints;
  // Where the entity's joints start in the last frame's, if any of them has moved since; else -1
  int poseBefore(Entity entity) const;

  // What each point shadow slot's cube map shows (see pointShadowSignature); 0 when it shows nothing yet.
  // A light renders its cube map again only when this changes, so still lights in a still scene cost nothing.
  uint64_t m_pointShadowSignatures[EngineConfig::MAX_POINT_SHADOWS] = {};
  int m_pointShadowCount = 0;
  int m_pointShadowUpdates = 0;
  // What each of the sun's cascades shows: from where, and of which casters (0: not known). The same way, one whose
  // view and casters are the same is not drawn again.
  struct SunShadowMap {
    uint64_t view = 0;
    uint64_t signature = 0;
    int unwatched = 0; // the frames left to draw it in without looking at the casters
  };
  SunShadowMap m_sunShadowMaps[EngineConfig::SHADOW_CASCADES];
  int m_sunShadowUpdates = 0;
  // Per-area sky IBL cache: decoded off the main thread, one GPU build per frame, LRU evicted past kMaxAreaSkyEntries.
  // A Decoding entry without a future waits for a free decode (at most kMaxAreaSkyDecodes run at once, each image
  // ~100 MB at 4K); a Ready entry with a future is being rebuilt (gamma changed) and keeps its maps until then.
  struct AreaSkyEntry {
    AreaSkyState state = AreaSkyState::Decoding;
    std::future<Ibl::DecodedImage> decodeFuture;
    bool gamma = false; // the gamma setting its maps were built with
    Ibl::Maps maps;
    gpu::Texture panorama;
    uint64_t lastUsedFrame = 0;
    float appear = 0.0f; // fades 0->1 over 0.5 s when ready while focus is in its blend zone
  };
  static constexpr size_t kMaxAreaSkyEntries = 8;
  static constexpr int kMaxAreaSkyDecodes = 2;
  int m_areaSkyPeakDecodes = 0;
  std::unordered_map<std::string, AreaSkyEntry> m_areaSkyCache;
  int m_areaSkySceneId = -1;
  // Time shown since the active scene changed, on the appear fade's clock (game time, at most 0.1 s a frame, so the
  // stalls of a load count little): a sky ready within kAreaSkyLoadWindow of it is part of the load and shows at once,
  // without the appear fade, so a scene opened inside an area starts with that area's sky
  float m_areaSkySceneShownTime = 0.0f;
  static constexpr float kAreaSkyLoadWindow = 0.5f;
  std::vector<std::string> m_areaSkyScenePaths;
  uint64_t m_areaSkyFrame = 0;
  int m_areaSkyBuildCount = 0;
  SkySlots m_lastSkySlots;
  std::string m_activeSlotAPath;
  std::string m_activeSlotBPath;
  float m_lastSkyFadeTime = -1.0f;
  std::chrono::steady_clock::time_point m_lastSkyFadeWall{};

  void updateAreaSkyCache(ResourceSystem &resourceSystem, bool gammaCorrect);
  void evictAreaSkyCache();
};
