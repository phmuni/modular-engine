#pragma once
// What the shaders are given, as they declare it: every structure here is in a file of assets/shaders under the same
// name, member by member. Both sides lay them out alike (GLSL's scalar layout is C++'s: a uint64_t is the address of a
// buffer), which tests/cpp/shaderTypesTests.cpp checks.

#include "foundation/config.h"
#include "gpu/types.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <string>

namespace shaders {

constexpr int kMaxLightVolumes = 8;
constexpr int kMaxLightmaps = 8;
constexpr int kMaxLightFlickers = 64;
constexpr int kTerrainGrid = 32; // squares along a side of the grid the ground is drawn with
constexpr float kPointShadowNear = 0.05f;
constexpr int kImpostorViews = 8; // pictures of a far model along each side of their map (systems/render/impostors.h)
constexpr float kImpostorPadding = 1.0f / 16.0f; // empty around each, of its size
// With a lamp's number in a cluster's list: what it has besides a LampData, which only then is read
constexpr uint32_t kLampHasCone = 1u << 31, kLampHasShadow = 1u << 30;

// Those numbers and EngineConfig's, as the lines every shader begins with
std::string constants();

// --- What a pass gives everything it draws (frame.glsl) ---

struct LightData {
  glm::vec3 position{0.0f};
  float inverseRange = 0.0f; // 1 / the distance where it ends
  glm::vec3 radiance{0.0f};  // linear color * intensity * PI
  glm::vec3 toLight{0.0f, 1.0f, 0.0f};
  float coneScale = 0.0f, coneOffset = 1.0f;
  float shadowFar = 0.0f;
  int shadowSlot = -1;
  int bakedShadow = -1; // which lightmap * 4 + the channel
};

struct LampData {
  glm::vec4 place{0.0f};    // the position, and in w 1 / the distance where it ends
  glm::vec4 radiance{0.0f}; // rgb the light's
};

struct CascadeData {
  glm::mat4 matrix{1.0f};
  float end = 0.0f;
  float texel = 0.0f;
};

struct SkyLightData {
  int mode = 0; // 0 none, 1 one color, 2 the cube maps
  gpu::Texture irradiance;
  gpu::Texture reflections;
  glm::vec2 turn{1.0f, 0.0f}; // cosine and sine of its rotation
  glm::vec3 color{0.0f};
};

struct ProbeData {
  glm::vec3 center{0.0f};
  float blend = 0.0f;
  glm::vec3 low{0.0f};
  float intensity = 1.0f;
  glm::vec3 high{0.0f};
  gpu::Texture reflections;
  glm::vec3 irradiance[9]{};
  int followsBox = 0;
};

struct LightVolumeData {
  glm::vec3 low{0.0f};
  float blend = 0.0f;
  glm::vec3 high{0.0f};
  float intensity = 1.0f;
  glm::vec3 points{0.0f};
  gpu::Texture light;
  glm::vec4 flickers[4]{};
};

struct LightmapData {
  gpu::Texture texture;
  float intensity = 1.0f;
  int firstFlicker = 0;
  int firstFlickerLayer = 0;
  int flickerLayers = 0;
};

struct FogData {
  glm::vec3 color{0.0f}; // linear
  int mode = 0;          // 0 none, 1 linear, 2 exponential
  float start = 0.0f, end = 0.0f, density = 0.0f;
};

struct AirData {
  float density = 0.0f; // 0: none
  float height = 0.0f;
  float falloff = 0.0f;
  float reach = 0.0f;
};

struct FrameData {
  glm::mat4 view{1.0f};
  glm::mat4 projection{1.0f};
  glm::mat4 viewProjection{1.0f};
  glm::vec3 eye{0.0f};
  float time = 0.0f;
  glm::vec3 forward{0.0f, 0.0f, -1.0f};
  int gammaCorrect = 1;
  glm::vec2 pixel{1.0f};

  uint64_t directionalLights = 0; // LightData
  uint64_t lamps = 0;             // LampData: the point and spot lights
  uint64_t lampDetails = 0;       // LightData: the same ones
  uint64_t clusters = 0;          // glm::uvec2: where its lights begin, and how many
  uint64_t clusterLamps = 0;      // uint32_t: their numbers, and what they have (kLampHasCone, kLampHasShadow)
  uint64_t joints = 0;            // glm::mat3x4
  uint64_t probes = 0;            // ProbeData
  int directionalCount = 0;
  float plainAmbient = 0.0f;
  int showLightCounts = 0;
  glm::vec2 clusterTiles{0.0f};
  glm::vec2 clusterSlices{0.0f};

  CascadeData cascades[EngineConfig::SHADOW_CASCADES];
  gpu::Texture sunShadows;
  gpu::Texture pointShadows;
  int sunHasShadow = 0;
  float pointShadowTexel = 0.0f;

  glm::vec3 ambient{0.0f};
  float skyBlend = 0.0f;
  SkyLightData skies[2];
  gpu::Texture brdf;
  float lastReflectionLevel = 0.0f;
  int lightVolumeCount = 0;
  LightVolumeData volumes[kMaxLightVolumes];
  LightmapData lightmaps[kMaxLightmaps];
  float lightFlickers[kMaxLightFlickers] = {};

  FogData fog;
  AirData air;

  gpu::Texture ambientOcclusion;
  gpu::Texture reflections;
  gpu::Texture opaqueColor;
  gpu::Texture opaqueDepth;
  float textureBias = 0.0f;

  float reflectionReach = 0.0f;
  float reflectionThickness = 0.0f;
  float reflectionRoughest = 0.0f;
  float reflectionIntensity = 0.0f;
  float near = 0.1f;
};

// --- What a draw is given (draw.glsl) ---

struct Instance {
  glm::mat4 model{1.0f};
  glm::mat3 normal{1.0f};
  int firstJoint = -1;                         // in the frame's joints, -1 for a model that is not skinned
  uint32_t probes = 0xffffffffu;               // Cubemaps::select's
  glm::vec4 lightmap{0.0f, 0.0f, 0.0f, -1.0f}; // where its lightmap is (Lightmaps::surfaceOf), w -1 for none
};

constexpr uint32_t kHasNormalMap = 1, kDoubleSided = 2, kUnlit = 4, kNoScreenReflections = 8;

struct MaterialData {
  glm::vec4 baseColor{1.0f};
  glm::vec3 emission{0.0f};
  float metallic = 0.0f;
  float roughness = 0.5f;
  float occlusionStrength = 1.0f;
  float heightScale = 0.0f;
  float refraction = 0.0f;
  uint32_t flags = 0;
  gpu::Texture diffuse;
  gpu::Texture normal;
  gpu::Texture emissionMap;
  gpu::Texture metallicRoughness;
  gpu::Texture occlusion;
  gpu::Texture height;
};

struct Draw {
  uint64_t pass = 0;        // FrameData
  uint64_t instances = 0;   // Instance
  uint64_t material = 0;    // MaterialData
  uint64_t vertices = 0;    // Vertex (mesh.h)
  uint64_t skins = 0;       // VertexSkin
  uint64_t lightmapUvs = 0; // glm::vec2
  uint64_t extra = 0;       // what only its shader has
  float opacity = 1.0f;
  float alphaCutoff = -1.0f;
  int coverage = 0;
};

// What `extra` is of: a far model's picture (impostor.glsl)
struct ImpostorBox {
  glm::vec3 center{0.0f};
  glm::vec3 extent{1.0f};
};

// a model being pictured for one (surface.frag)
struct CaptureData {
  glm::vec4 depth{0.0f};
  float emission = 1.0f;
};

// the ground (terrain.glsl)
struct TerrainData {
  uint64_t squares = 0; // glm::vec3
  glm::vec3 corner{0.0f};
  float spacing = 1.0f;
  glm::vec2 eye{0.0f};
  float away = 0.0f;
  float reach = 1.0f;
  float height = 1.0f;
  float samples = 1.0f;
  float lastLevel = 0.0f;
  gpu::Texture heights;
  gpu::Texture weights;
  gpu::Texture colors;
  gpu::Texture normals;
  glm::vec4 layers[4]{};
  glm::vec4 tiles{1.0f};
};

// what moved since the last frame (motion.vert)
struct Before {
  glm::mat4 model{1.0f};
  int firstJoint = -1; // in the last frame's joints, -1: the pose has not changed
};
struct MotionData {
  glm::mat4 viewProjection{1.0f};
  glm::mat4 beforeViewProjection{1.0f};
  uint64_t beforeJoints = 0; // glm::mat3x4
  uint64_t before = 0;       // Before
  uint64_t custom = 0;       // a surface shader's Params
  float beforeTime = 0.0f;
};

// --- Particles and trails ---

struct Particle {
  glm::vec3 position;
  glm::vec4 color;
  float size;
};
struct TrailVertex {
  glm::vec3 position;
  glm::vec4 color;
  float across; // 0 at the edge's start, 1 at its tip
};
struct ParticlePush {
  uint64_t pass = 0;      // FrameData
  uint64_t particles = 0; // Particle
  float scale = 1.0f;
  float lensRadius = 0.0f;
  glm::vec3 lensPosition{0.0f};
  float lensMaxMagnification = 1.0f;
  int count = 1;
};
struct TrailPush {
  uint64_t pass = 0;     // FrameData
  uint64_t vertices = 0; // TrailVertex
};

// --- The windows of the editor and the launcher, and the game's UI (ui.glsl) ---

struct WindowPush {      // imgui.vert and imgui.frag
  uint64_t vertices = 0; // ImDrawVert
  glm::vec2 origin{0.0f};
  glm::vec2 size{1.0f};
  gpu::Texture picture;
};
constexpr int kUiStops = 16;
struct UiGradient {
  int kind = 0; // 0 linear, 1 radial, 2 conic
  int repeats = 0;
  glm::vec2 from{0.0f};
  glm::vec2 along{0.0f};
  int stops = 0;
  float positions[kUiStops] = {};
  glm::vec4 colors[kUiStops]{};
};
struct UiPush {
  glm::mat4 toClip{1.0f};
  uint64_t vertices = 0; // Rml::Vertex
  uint64_t gradient = 0; // UiGradient
  glm::vec2 move{0.0f};
  gpu::Texture picture;
  gpu::Texture clip;
  float inside = 1.0f;
};
struct UiCopyPush {
  gpu::Texture source;
  gpu::Texture mask;
  gpu::Texture clip;
  glm::vec2 from{0.0f};
  glm::vec2 size{1.0f};
  float opacity = 1.0f;
};
struct UiColorsPush {
  glm::mat4 colors{1.0f};
  gpu::Texture source;
};
struct UiBlurPush {
  gpu::Texture source;
  glm::vec2 texel{0.0f};
  glm::vec2 low{0.0f}, high{1.0f};
  float weights[4] = {};
};
struct UiShadowPush {
  gpu::Texture source;
  glm::vec2 move{0.0f};
  glm::vec2 low{0.0f}, high{1.0f};
  glm::vec4 color{0.0f};
};

// --- The passes over the whole screen: the push constants of the shader each is named after ---

struct Sky {
  gpu::Texture panorama;
  glm::vec3 color{0.0f};
  float rotation = 0.0f;
};
struct SkyboxPush {
  glm::mat4 inverseViewProjection{1.0f};
  Sky skies[2];
  float blend = 0.0f;
  int gammaCorrect = 1;
};
struct EditorGridPush {
  glm::mat4 inverseViewProjection{1.0f};
  glm::vec3 eye{0.0f};
  int gammaCorrect = 1;
};
struct AoPush { // ssao.frag and gtao.frag (aoView.glsl)
  glm::vec4 projInfo{0.0f};
  gpu::Texture depth;
  int depthScale = 1;
  float radius = 0.5f;
  float intensity = 1.0f;
  gpu::Texture noise;
  int sampleCount = 0;
  uint64_t samples = 0; // glm::vec3
  float maxReach = 0.0f;
  int slices = 0;
  int steps = 0;
  int frame = 0;
};
struct TexturePush { // ssaoBlur.frag, ssaoDebug.frag and ssrDebug.frag
  gpu::Texture image;
};
struct SsrData { // ssr.frag, by address
  glm::mat4 projection{1.0f};
  glm::mat4 viewToPreviousClip{1.0f};
  gpu::Texture depth;
  gpu::Texture surface;
  gpu::Texture previous;
  int depthScale = 1;
  int steps = 16;
  float reach = 0.0f;
  float thickness = 0.0f;
  float roughest = 0.0f;
  float intensity = 0.0f;
  float near = 0.1f;
  int frame = 0;
};
struct SsrUpsamplePush {
  gpu::Texture reflections;
  gpu::Texture depthRoughness;
  gpu::Texture depth;
  glm::vec2 depthInfo{0.0f};
  int depthScale = 1;
  float roughest = 0.0f;
};
struct TaaPush {
  glm::mat4 reproject{1.0f};
  gpu::Texture scene;
  gpu::Texture depth;
  gpu::Texture motion;
  gpu::Texture history;
  gpu::Texture previousDepth;
  glm::vec2 depthInfo{0.0f};
  glm::vec2 previousDepthInfo{0.0f};
  glm::vec2 shift{0.0f};
  glm::vec2 size{1.0f};
};
constexpr int kMaxFogSteps = 48; // the counts are multiples of 4: they are walked in groups (volumetricFog.frag)
static_assert(EngineConfig::SHADOW_CASCADES == 3); // volumetricFog.frag chooses between these
struct VolumetricFogPush {
  uint64_t pass = 0;      // FrameData
  uint64_t tiles = 0;     // glm::uvec2 for each
  uint64_t tileLamps = 0; // uint32_t
  gpu::Texture depth;
  int steps = 0;
  glm::vec3 color{1.0f};
  float forward = 0.0f;
  glm::vec3 ambient{0.0f};
  int turn = 0;
};
struct VolumetricFogBlurPush {
  gpu::Texture fog;
  gpu::Texture fogDepth;
  gpu::Texture sceneDepth;
  glm::vec2 depthInfo{0.0f};
};
struct BloomDownsamplePush {
  gpu::Texture source;
  gpu::Texture target;
  glm::vec2 texel{0.0f};
  glm::vec2 pixel{0.0f};
  int prefilter = 0;
  float threshold = 0.0f;
  float knee = 0.0f;
};
struct BloomUpsamplePush {
  gpu::Texture source;
  gpu::Texture larger;
  gpu::Texture target;
  glm::vec2 texel{0.0f};
  glm::vec2 pixel{0.0f};
};
struct TonemapPush {
  gpu::Texture scene;
  gpu::Texture bloom;
  float bloomStrength = 0.0f;
  float sharpening = 0.0f;
  int gammaCorrect = 1;
};
struct CompositePush {
  gpu::Texture display;
  gpu::Texture bloom;
  float bloomStrength = 0.0f;
  int gammaCorrect = 1;
};
struct FxaaPush {
  gpu::Texture source;
  glm::vec2 texel{0.0f};
};
struct FsrEasuPush {
  gpu::Texture source;
  glm::vec2 inputSize{1.0f};
  glm::vec2 outputSize{1.0f};
};
struct FsrRcasPush {
  gpu::Texture source;
  float sharpness = 0.0f;
};
struct IblEquirectPush {
  gpu::Texture panorama;
  int face = 0;
  int toLinear = 0;
};
struct IblIrradiancePush {
  gpu::Texture environment;
  int face = 0;
  float environmentSize = 1.0f;
};
struct IblPrefilterPush {
  gpu::Texture environment;
  int face = 0;
  float roughness = 0.0f;
  float environmentSize = 1.0f;
  float targetSize = 1.0f;
};

} // namespace shaders
