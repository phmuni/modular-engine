#pragma once
// One drawing of the scene: a frame of the active camera, or a probe's capture of the six faces around it.
// RenderSystem keeps what lasts between frames; this holds what one drawing decides (the view, the lights, the sky, the
// state of the pass being drawn) and is gone after it. Its steps are in draw(), in order:
//   renderFrame.cpp       the view, the shadows, the depth prepass, the capture's faces and what comes after the scene
//   renderFrameSky.cpp    the sky, the fog and the light they give, with what the areas change
//   renderFrameDraws.cpp  the lit passes: the shaders' uniforms, opaque parts, terrain, decals, impostors, transparency

#include "components/camera.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderHelpers.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <tuple>
#include <unordered_map>

class RenderSystem::Frame {
public:
  Frame(RenderSystem &system, SystemManager &systemManager, ComponentManager &componentManager, ProbeCapture *capture);
  void draw();

private:
  RenderSystem &system;
  SystemManager &systemManager;
  ComponentManager &componentManager;
  ProbeCapture *const capture; // null for the camera's view
  Renderer &renderer;
  TransformSystem &transformSystem;
  LightSystem &lightSystem;
  CameraSystem &cameraSystem;
  ResourceSystem &resourceSystem;
  StateSystem &state;
  SceneEnvironment &environment;
  const ResolvedAreaEnvironment &areas; // what the areas around the camera change

  // The view. A capture sets it for each face of its cube
  Entity cameraEntity = -1;
  Camera camera;
  glm::mat4 view{1.0f}, projection{1.0f};
  glm::mat4 unjitteredProjection{1.0f};
  glm::vec3 viewPos{0.0f};
  Frustum frustum{glm::mat4(1.0f)};
  bool taa = false;
  float renderWidth = 0.0f, renderHeight = 0.0f;
  bool shadowsEnabled = false;
  bool gammaCorrect = false;

  bool begin(); // false when there is no camera to draw from
  void findVisible();
  void drawShadows();
  void collectLights();
  void buildClusters(int width, int height);
  void rebuildBatches();
  void prepareDepth();
  void drawPrepass(glm::ivec2 size);
  void traceReflections();
  bool refractsAnywhere();
  void drawCapture();
  bool drawCubeFaces(GLuint cube, int size);
  void drawView();
  void drawFog();
  void resolveTaa();
  void finish();

  // The lights
  DirectionalShadow sunShadow;
  std::vector<GpuLight> dirLights;
  int effectiveLightCount = 0;
  float noLightBlend = 0.0f; // see collectLights

  // The sky, and what it gives the scene's lighting
  glm::vec3 skyColor{0.0f};
  bool skyFound = false;
  std::string iblImage; // the sky's panorama, when it lights the scene
  glm::vec3 iblColor{0.0f};
  float iblStrength = 0.0f, iblSkyIntensity = 1.0f, iblRotation = 0.0f;
  std::string sceneSkyPath;
  float sceneSkyIntensity = 1.0f, sceneSkyRotation = 0.0f;
  int sceneMode = 0; // SceneEnvironment::environmentMode of the scene's own sky
  glm::vec3 sceneIblColor{0.0f};
  float sceneIblRotation = 0.0f;

  glm::vec3 toScene(const glm::vec3 &color) const { return gammaCorrect ? glm::pow(color, glm::vec3(2.2f)) : color; }
  void readSky();
  void blendAreas();
  void blendAreaFog();
  void lightFromSky();
  void setCaptureSky();
  void setViewSky();
  // One of the two skies blended at the border of an area: what it lights the scene with, and how it is drawn
  struct SkySlot {
    int mode = 0;
    glm::vec3 color{0.0f};
    float rotation = 0.0f;
    const std::vector<uint16_t> *irradiance = nullptr;
    GLuint prefiltered = 0;
    int revision = -1;
    std::string activePath;
    int drawMode = 0;
    GLuint drawTexture = 0;
    float drawIntensity = 1.0f, drawRotation = 0.0f;
  };
  SkySlot sceneSlot() const;
  static SkySlot areaSlot(const SkyCandidate &sky, const AreaSkyEntry &entry, float strength);

  // Ambient occlusion, reflections and refraction: wanted by this frame, and ready for its lit passes
  SsaoSettings ssao;       // the scene's Skybox, if it has one, sets radius and intensity
  bool ssrEnabled = false; // only a scene whose Skybox asks for SSR gets it (and the player must allow it)
  SsrSettings ssr;
  bool ssrWanted = false;
  bool prepassRan = false;
  bool aoActive = false;
  bool ssrActive = false;

  // The pass being drawn
  bool unbaked = false;  // nothing baked in the scene: the variants of the shaders without it
  bool anyBlend = false; // some material blends
  bool probesWanted = false;
  float taaTextureBias = 0.0f;
  bool depthPass = false;
  bool prepassWithSurface = false;
  // Alpha-to-coverage smooths the edges of cut-out surfaces (alpha-mask materials, custom shaders using cutBelow) in
  // the opaque pass when MSAA is on. Blending draws and see-through models never use it.
  bool opaquePass = true;
  bool coverageOn = false;
  // The probes the program in use has set (kNone: none), so a run of draws with the same ones sets them once
  uint32_t appliedProbes = Cubemaps::kNone;

  void preparePasses();
  Shader &litShader(uint32_t handle);
  void setLights(const Shader &shader);
  void setFogAndSky(const Shader &shader);
  void configureShader(Shader &shader, bool receiveAo = false, bool receiveSsr = false);
  void configureDepth(Shader &shader);
  void configurePass(Shader &shader); // as the pass being drawn asks: depth alone, or lit
  void setCoverage(bool coverage);
  void applyMaterial(Shader &shader, const Material &material, float opacity);
  void bindMaterial(Shader &shader, const Material &material, float opacity);
  bool isBlend(uint32_t material);
  bool wantsRefraction(uint32_t material);
  bool wantsReflections(uint32_t material); // a transparent one, in screen space
  uint32_t selectProbes(const Mesh &mesh, const glm::mat4 &modelMatrix);
  void applyProbes(const Shader &shader, uint32_t selection);
  void drawRange(Shader &shader, Entity entity, uint32_t indexStart, uint32_t indexCount, uint32_t materialHandle,
                 float opacity, bool unseenToo = false);

  void drawLit();
  void drawOpaque();
  bool inBatch(uint32_t shaderHandle, uint32_t material);
  void drawOneByOne(Shader &shader, uint32_t shaderHandle, const RenderBatch &batch);
  void drawInstanced(Shader &shader, uint32_t shaderHandle, const RenderBatch &batch);
  std::vector<InstanceItem> *cutOutsOf(uint32_t shaderHandle);
  static bool sameDraw(const InstanceItem &a, const InstanceItem &b) {
    return a.meshHandle == b.meshHandle && a.indexStart == b.indexStart && a.indexCount == b.indexCount &&
           a.materialHandle == b.materialHandle && a.probes == b.probes;
  }
  void drawCutOuts();
  void drawTerrains();
  void drawDecals();
  void drawImpostors(bool fading);

  void drawTransparent();
  void gatherTransparent(std::vector<TransparentDraw> &soft, std::vector<TransparentDraw> &transparent);
  GLuint copyOpaque(const std::vector<TransparentDraw> &soft, const std::vector<TransparentDraw> &transparent);
  void drawSorted(std::vector<TransparentDraw> &draws, void (Renderer::*begin)(), void (Renderer::*end)(),
                  GLuint opaqueCopy);
  void setOpaqueCopy(Shader &shader, GLuint opaqueCopy, bool reflections, bool refraction);

  // See m_impostorsExpected: the pictures of one of the scene's models, and a part of one for each shader they use
  struct Pictures : Impostors { // for this frame only
    ~Pictures() { shutdown(); }
  } warmImpostors;
  const Impostors::Atlas *warmAtlas = nullptr;
  std::vector<TransparentDraw> warmMeshes;
  void warmUpImpostors();
};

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
