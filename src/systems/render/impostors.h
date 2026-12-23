#pragma once
// Impostors: far models drawn as one flat quad each, from pictures of the model taken from 64 directions of the upper
// half of a sphere (8 by 8 on a hemi-octahedral map). The shader (the IMPOSTOR variant of the lit shader) blends the
// three pictures nearest to where the camera is. They hold the surface (base color, normal, how near the camera it is)
// rather than the lit result, so lights, shadows and fog work as on the model itself.
// The pictures are taken on the GPU, the first time enough far models of a kind are on screen, and shared by every
// model with the same mesh and materials. See RenderSystem::setImpostors. Main thread only.

#include "gpu/owned.h"
#include "rendering/shaderTypes.h"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <optional>
#include <unordered_map>
#include <vector>

class Renderer;
class ResourceSystem;
class Shader;
struct Model;

class Impostors {
public:
  static constexpr int kViews = shaders::kImpostorViews; // along each side of the map
  static constexpr int kCell = 128;                      // texels across each picture
  // Empty texels around each, for the mip levels
  static constexpr int kPadding = static_cast<int>(kCell * shaders::kImpostorPadding);
  static constexpr int kMaxLevel = 3;        // the last mip level: kPadding is one texel there
  static constexpr int kSupersample = 2;     // pictures are drawn at this many times kCell, then averaged
  static constexpr int kMaxAtlases = 16;     // about 11 MB each; the longest unused make room for others
  static constexpr int kMinTriangles = 4000; // what a kind's far models must add up to on screen for an Auto atlas

  // The pictures of one mesh with one set of materials
  struct Atlas {
    gpu::OwnedTexture color;    // base color and coverage (colors times coverage)
    gpu::OwnedTexture surface;  // normal in the model's space and depth (times coverage)
    gpu::OwnedTexture emission; // emitted light over emissionScale; none when the model emits none
    float emissionScale = 0.0f;
    float metallic = 0.0f, roughness = 1.0f, occlusion = 1.0f; // averages over the model
    glm::vec3 center{0.0f}, extent{1.0f};                      // the model's box: its middle and half its size

    bool ready() const { return static_cast<bool>(color); }

  private:
    friend class Impostors;
    uint32_t mesh = 0;
    std::vector<uint32_t> materials;
    uint64_t materialHash = 0;
    uint64_t meshRevision = 0;
    bool eligible = false; // what its materials are can be drawn this way
    uint64_t askedFrame = 0, checkedFrame = 0, usedFrame = 0;
    int wantedTriangles = 0;
    bool wanted = false;
  };

  // Once a frame, before any request
  void beginFrame();
  // The atlas to draw `model` with this frame, or null when there is none (yet): not a kind that can have one, or not
  // worth one. `triangles` is what drawing its mesh would cost; `always` asks for an atlas however little that is.
  const Atlas *request(const Model &model, ResourceSystem &resources, int triangles, bool always);
  // Has what draws the pictures made ahead of the first ones
  void prepare(const Shader &shader) const;
  // Whether captureWanted takes a model's pictures over several frames (the model is drawn as itself until they are
  // done) or, as at first, all at once
  void setSpread(bool spread) { m_spread = spread; }
  // Takes, outside a pass, the pictures the frame's requests ask for, at most one model's. False when there were none
  // to take.
  bool hasWanted() const;
  bool captureWanted(const Shader &shader, Renderer &renderer, ResourceSystem &resources);

  // What the shader needs of an atlas: its material and its box
  static void describe(const Atlas &atlas, shaders::Draw &draw);

  int atlasCount() const;
  // Lets go of the pictures of meshes that are gone
  void forgetReleased(const ResourceSystem &resources);
  void clear();

  // The direction a picture is taken from, towards the camera; `cell` can be between pictures (tests, and the shader's
  // own copy of it)
  static glm::vec3 viewDirection(const glm::vec2 &cell);
  // Where a direction is on the map, in pictures (0 to kViews - 1)
  static glm::vec2 viewCell(const glm::vec3 &direction);

private:
  static constexpr int kRowsPerStep = 2; // of the kViews rows of pictures, when spread over frames

  // Pictures being taken (see captureStep)
  struct Capture {
    // Drawn large: color, surface, the material's properties, emission
    static constexpr int kTargets = 4;
    Atlas *atlas = nullptr;
    uint64_t materialHash = 0, meshRevision = 0;
    int level = 0;   // of detail the model is drawn at
    int nextRow = 0; // of pictures left to draw
    gpu::OwnedTexture drawn[kTargets], depth;
    gpu::OwnedTexture color, surface, emission; // the atlas's when it is over
    gpu::Reading properties;                    // on their way back once all of it is drawn
  };

  std::optional<Capture> m_capture;
  bool m_spread = false;
  uint64_t m_frame = 0;
  // By a hash of the mesh and its materials, which are then compared whole: two kinds that shared an atlas would show
  // each other's pictures
  std::unordered_multimap<uint64_t, Atlas> m_atlases;
  std::vector<Atlas *> m_wanted; // this frame, in the order they were asked for

  Atlas &atlasOf(const Model &model);
  template <typename Condition> void forgetIf(Condition condition);
  static void check(Atlas &atlas, ResourceSystem &resources);
  static void capture(Atlas &atlas, const Shader &shader, Renderer &renderer, ResourceSystem &resources);
  static Capture startCapture(Atlas &atlas, ResourceSystem &resources);
  static bool captureStep(Capture &capture, const Shader &shader, Renderer &renderer, ResourceSystem &resources,
                          bool now);
  static void drawViews(const Capture &capture, int rowsEnd, const Shader &shader, Renderer &renderer,
                        ResourceSystem &resources);
  void dropCapture();
  void makeRoom();
  static void release(Atlas &atlas);
};
