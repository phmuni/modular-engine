#pragma once
// One drawing of the scene: a frame of the active camera, or a probe's capture of the six faces around it.
// RenderSystem keeps what lasts between frames; this holds what one drawing decides (the view, the lights, the sky,
// what each pass draws) and is gone after it. Its steps are in draw(), in order:
//   renderFrame.cpp         the view, what every pass is given, the depth prepass, the capture's faces and what comes
//                           after the scene
//   renderFrameShadows.cpp  the sun's shadow and the lamps'
//   renderFrameSky.cpp      the sky, the fog and the light they give, with what the areas change
//   renderFrameDraws.cpp    the scene's pass: opaque parts, terrain, decals, impostors, transparency; what moved

#include "components/camera.h"
#include "rendering/shaderTypes.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/render/lightSystem.h"
#include "systems/render/renderHelpers.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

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
  const ResolvedAreaEnvironment &areas; // what the areas around the camera change

  // The view. A capture sets it for each face of its cube
  Entity cameraEntity = -1; // CameraSystem::viewId: another is another view
  Camera camera;
  glm::mat4 view{1.0f}, projection{1.0f};
  glm::mat4 unjitteredProjection{1.0f};
  glm::vec3 eye{0.0f};
  Frustum frustum{glm::mat4(1.0f)};
  glm::ivec2 size{1}; // of the picture
  bool taa = false;
  bool shadowsEnabled = false;
  bool gammaCorrect = false;
  bool wireframe = false;
  bool particlesSeen = false, trailsSeen = false;

  bool begin(); // false when there is no camera to draw from
  void placeJoints();
  void findVisible();
  void drawCapture();
  void drawCubeFaces(gpu::Texture cube);
  void drawView();
  void prepareDepth(shaders::FrameData &data);
  void drawPrepass(glm::ivec2 target, uint64_t pass);
  void traceReflections();
  void drawFog(uint64_t pass);
  void resolveTaa(const shaders::FrameData &data);
  void finish(const shaders::FrameData &data);

  // What everything drawn from the view is given: the camera, the lights, the shadows and the sky
  shaders::FrameData viewData();
  uint64_t joints = 0; // the address of the frame's
  uint64_t probes = 0; // and of its cubemaps

  // --- The shadows ---

  struct SunShadow {
    bool active = false;
    shaders::CascadeData cascades[EngineConfig::SHADOW_CASCADES];
  } sunShadow;
  // What can cast one this frame, and its world bounding sphere, by instance of m_casters. Gathered once for all the
  // passes (3 of the sun's, 6 for each lamp).
  struct ShadowCaster {
    glm::vec3 center;
    float radius;
    bool restless = false; // drawn with a shader of its own: what that makes of it can change with nothing told here
    bool loose = false;    // its shader or its pose can take it out of its sphere
    uint64_t hash = 0;     // see hashShadowCasters
  };
  std::vector<ShadowCaster> casters;
  bool castersGathered = false;
  void drawShadows();
  void gatherShadowCasters();
  void hashShadowCasters();
  bool castersHashed = false;
  void drawSunShadow(float aspect);
  static bool castsInto(const Frustum &seen, const ShadowCaster &caster);
  bool sunShadowUnchanged(int cascade, const glm::mat4 &viewProjection, const Frustum &seen);
  void drawPointShadows(const std::vector<PointShadowCaster> &lamps);
  uint64_t shadowSignature(const PointShadowCaster &lamp) const;
  void drawCasters(const glm::mat4 &viewProjection, const Frustum &seen, const glm::vec3 &from);

  // --- The lights ---

  std::vector<shaders::LightData> sunLights; // the directional ones
  float plainAmbient = 0.0f;                 // see shaders::FrameData
  void prepareLights();

  // --- The sky, and what it gives the scene's lighting ---

  shaders::FogData fog;
  glm::vec3 ambient{0.0f}; // added to every lit surface, times its color
  VolumetricFog air;       // enabled: it is drawn this frame
  glm::vec3 skyColor{0.0f};
  bool skyFound = false;
  std::string iblImage; // the sky's panorama, when it lights the scene
  glm::vec3 iblColor{0.0f};
  float iblStrength = 0.0f;
  float skyBlend = 0.0f; // from the first of these two to the second
  // One of the two skies blended at the border of an area: what it lights the scene with, and how it is drawn
  struct SkySlot {
    shaders::SkyLightData light;
    shaders::Sky drawn;   // no panorama: the color behind everything
    std::string areaPath; // whose it is, when it is an area's
  } skies[2];

  glm::vec3 toScene(const glm::vec3 &color) const { return gammaCorrect ? glm::pow(color, glm::vec3(2.2f)) : color; }
  void readSky();
  void blendAreas();
  void blendAreaFog();
  void lightFromSky();
  SkySlot sceneSky() const;
  static SkySlot areaSky(const AreaSkyEntry &entry, const std::string &path, float intensity, float rotation,
                         float strength);
  void blendSkies();
  glm::vec3 skyAverage() const;
  void drawSky();
  void drawGrid();

  // --- Ambient occlusion, reflections and refraction ---

  SsaoSettings ssao;       // the scene's Skybox, if it has one, sets radius and intensity
  bool ssrEnabled = false; // only a scene whose Skybox asks for SSR gets it (and the player must allow it)
  SsrSettings ssr;
  bool ssrWanted = false;
  bool prepassRan = false;
  bool aoActive = false, ssrActive = false; // ready for the scene's pass
  bool showsAo = false, showsSsr = false;   // alone, in place of the picture

  // --- The draws ---

  bool anyBlend = false; // some material blends
  void gatherOpaque();
  bool isBlend(uint32_t material);
  void addMotion(const SceneModel &placed, const shaders::Instance &instance);
  shaders::Instance instanceOf(const SceneModel &placed);

  // How runs of parts are drawn
  struct RunStyle {
    SurfacePass surface = SurfacePass::Lit;
    SurfacePass cutting = SurfacePass::Lit;      // of a surface shader that may cut parts of it away
    SurfacePass cutOut = SurfacePass::LitCutOut; // of a material whose alpha does
    gpu::Blend blend = gpu::Blend::None;
    bool keepsAll = false;  // cut-outs are drawn whole: the depth there is already only of what is not cut out
    bool coverage = false;  // the edges of cut-out surfaces are smoothed by alpha-to-coverage
    bool frontOnly = false; // what is double-sided too
    bool edges = false;
  };
  void drawRuns(const std::vector<DrawRun> &runs, size_t from, size_t to, uint64_t pass, const RunStyle &style);

  void drawScene(const shaders::FrameData &data, uint64_t pass);
  void drawOpaque(uint64_t pass);
  void drawTerrains(uint64_t pass, const Shader &shader, const glm::vec3 &from, const Frustum &seen, bool edges);
  void drawDecals(uint64_t pass);
  void drawImpostors(uint64_t pass, const Shader &shader, bool fading, bool coverage);
  bool anyImpostor(bool fading) const;
  void drawMotion(shaders::FrameData data);

  // A part that blends with what is behind it
  struct TransparentDraw {
    DrawPart part;
    float distance;
    float opacity;
  };
  std::vector<TransparentDraw> softDraws, transparentDraws; // those that write their depth, and the others
  std::vector<shaders::Instance> transparentInstances;
  bool opaqueCopyWanted = false; // one of them reflects or refracts what is behind it
  bool refractionWanted = false;
  void gatherTransparent();
  bool wantsRefraction(uint32_t material);
  bool wantsReflections(uint32_t material); // in screen space
  void drawTransparent(std::vector<TransparentDraw> &draws, uint64_t pass, bool writesDepth);
  void prepareEdges();
};
