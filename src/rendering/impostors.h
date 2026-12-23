#pragma once
// Impostors: far models drawn as one flat quad each, from pictures of the model taken from 64 directions of the upper
// half of a sphere (8 by 8 on a hemi-octahedral map). The shader (the IMPOSTOR variant of the lit shader) blends the
// three pictures nearest to where the camera is. They hold the surface (base color, normal, how near the camera it is)
// rather than the lit result, so lights, shadows and fog work as on the model itself.
// The pictures are taken on the GPU, the first time enough far models of a kind are on screen, and shared by every
// model with the same mesh and materials. See RenderSystem::setImpostors. Main thread only.

#include <cstdint>
#include <functional>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

class Renderer;
class ResourceSystem;
class Shader;
struct InstanceData;
struct Model;

class Impostors {
public:
  static constexpr int kViews = 8;           // along each side of the map
  static constexpr int kCell = 128;          // texels across each picture
  static constexpr int kPadding = 8;         // empty texels around each, for the mip levels
  static constexpr int kMaxLevel = 3;        // the last mip level: kPadding is one texel there
  static constexpr int kSupersample = 2;     // pictures are drawn at this many times kCell, then averaged
  static constexpr int kMaxAtlases = 16;     // about 11 MB each; the longest unused make room for others
  static constexpr int kMinTriangles = 4000; // what a kind's far models must add up to on screen for an Auto atlas

  // The pictures of one mesh with one set of materials
  struct Atlas {
    GLuint color = 0;    // base color and coverage (colors times coverage)
    GLuint surface = 0;  // normal in the model's space and depth (times coverage)
    GLuint emission = 0; // emitted light over emissionScale; 0 when the model emits none
    float emissionScale = 0.0f;
    float metallic = 0.0f, roughness = 1.0f, occlusion = 1.0f; // averages over the model
    glm::vec3 center{0.0f}, extent{1.0f};                      // the model's box: its middle and half its size

    bool ready() const { return color != 0; }

  private:
    friend class Impostors;
    uint32_t mesh = 0;
    std::vector<uint32_t> materials;
    uint64_t materialHash = 0;
    uint64_t meshRevision = 0;
    bool eligible = false; // what its materials are can be drawn this way
    uint64_t checkedFrame = 0, usedFrame = 0;
    int wantedTriangles = 0;
    bool wanted = false;
  };

  // Once a frame, before any request
  void beginFrame();
  // The atlas to draw `model` with this frame, or null when there is none (yet): not a kind that can have one, or not
  // worth one. `triangles` is what drawing its mesh would cost; `always` asks for an atlas however little that is.
  const Atlas *request(const Model &model, ResourceSystem &resources, int triangles, bool always);
  // Whether captureWanted takes a model's pictures over several frames (the model is drawn as itself until they are
  // done) or, as at first, all at once
  void setSpread(bool spread) { m_spread = spread; }
  // Takes the pictures the frame's requests ask for, at most one model's. False when there were none to take.
  bool hasWanted() const;
  bool captureWanted(Shader &shader, Renderer &renderer, ResourceSystem &resources);
  // Takes the pictures of `model` at once, its textures as they are now. Null when it is not a kind that can have them.
  const Atlas *captureNow(const Model &model, Shader &shader, Renderer &renderer, ResourceSystem &resources);

  // Draws instances of one atlas with the IMPOSTOR shader, which is in use
  void draw(const Atlas &atlas, Shader &shader, Renderer &renderer, const std::vector<InstanceData> &instances);

  int atlasCount() const;
  // Lets go of the pictures of meshes that are gone
  void forgetReleased(const ResourceSystem &resources);
  void clear();
  void shutdown();

  // The direction a picture is taken from, towards the camera; `cell` can be between pictures (tests, and the shader's
  // own copy of it)
  static glm::vec3 viewDirection(const glm::vec2 &cell);
  // Where a direction is on the map, in pictures (0 to kViews - 1)
  static glm::vec2 viewCell(const glm::vec3 &direction);

private:
  static constexpr int kRowsPerStep = 2; // of the kViews rows of pictures, when spread over frames

  // What an atlas is of: a mesh and its materials, compared whole. A hash of them would let two kinds share an atlas,
  // whose materials may be gone while the other's model is drawn.
  using Kind = std::tuple<uint32_t, std::vector<uint32_t>>;

  // Pictures being taken (see captureStep)
  struct Capture {
    static constexpr int kTargets = 4;
    Kind key; // of its atlas in m_atlases
    uint64_t materialHash = 0, meshRevision = 0;
    int level = 0;   // of detail the model is drawn at
    int nextRow = 0; // of pictures left to draw
    GLuint drawn[kTargets] = {}, frame = 0, depth = 0;
    GLuint color = 0, surface = 0, emission = 0; // the atlas's when it is over
    GLsync drawnAll = nullptr;                   // when the GPU is done with all of it
  };

  std::unique_ptr<Capture> m_capture;
  bool m_spread = false;
  uint64_t m_frame = 0;
  std::map<Kind, Atlas, std::less<>> m_atlases;
  GLuint m_vao = 0, m_black = 0;

  void check(Atlas &atlas, ResourceSystem &resources);
  void capture(Atlas &atlas, Shader &shader, Renderer &renderer, ResourceSystem &resources);
  static Capture startCapture(const Kind &key, Atlas &atlas, ResourceSystem &resources);
  static bool captureStep(Atlas &atlas, Capture &capture, Shader &shader, Renderer &renderer, ResourceSystem &resources,
                          bool now);
  static void endCapture(Capture &capture);
  void makeRoom();
  static void release(Atlas &atlas);
};
