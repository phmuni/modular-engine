#pragma once
// Lightmaps at run time (see components/lightmap.h): the baked files of the open scenes, in one 2D texture array that
// the lit shader samples per pixel.
//
// A baked file has pages: square textures where each surface has its rectangle. A page is 2 layers of the array (3 when
// its masks need more than two channels), RGBA16F:
//   layer 0: the light reaching the surface (rgb), shadow mask channel 0 (a)
//   layer 1: the direction it comes from (rgb, see LightBakeTexel::direction), channel 1 (a)
//   layer 2: channels 2 and 3 (rg)
// then, when there are lights that flicker (Light::flicker), up to 4 more, each with the light of one of them at each
// texel (rgb; layer 0 has the rest) and which one (a, LightmapData::BakedLight::flicker + 1; 0 for none).
//
// A file knows its surfaces by model and place, and its lights by kind and place: what moved since the bake, or was
// not there, is lit without it.

#include "components/light.h"
#include "components/lightmap.h"
#include "components/transform.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/lightFlicker.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/shader.h"
#include <cstdint>
#include <future>
#include <glad/glad.h>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class ResourceSystem;

struct LightmapData {
  static constexpr int kMaxPageSize = 2048;
  static constexpr int kMaxFlickers = 32;
  static constexpr int kMaxPages = 8; // of 2048: 512 to 768 MB
  struct MeshUvs {
    std::string path; // relative, as scenes have it
    std::shared_ptr<const LightmapUvs> uvs;
  };
  struct Surface {
    uint32_t mesh = 0; // in `meshes`
    Transform place;
    int page = 0;
    glm::vec2 offset{0.0f}; // in the page, from 0 to 1
    float scale = 0.0f;
  };
  struct BakedLight : BakedLightId {
    bool baked = false; // all of it is in the lightmap (else only its bounce, and its shadows)
    int channel = -1;   // of the shadow masks
    int flicker = -1;   // its place among the lights that flicker, below kMaxFlickers; -1: it does not
  };
  uint64_t hash = 0; // of what the bake depended on (Engine::isLightingStale)
  int pageSize = 0, pages = 0, layersPerPage = 2;
  int flickerLayers = 0; // of a page's, the last ones
  std::vector<MeshUvs> meshes;
  std::vector<Surface> surfaces;
  std::vector<BakedLight> lights;
  std::vector<uint16_t> texels; // half floats: pages * layersPerPage layers of pageSize squared, RGBA

  size_t layerTexels() const { return static_cast<size_t>(pageSize) * pageSize * 4; }
  bool valid() const;
};

bool writeLightmapFile(const std::string &path, const LightmapData &data);
// `why` says what was wrong
bool readLightmapFile(const std::string &path, LightmapData &data, std::string &why);

class Lightmaps {
public:
  // What InstanceData::lightmap says of a thing with none
  static constexpr glm::vec4 kNone{0.0f, 0.0f, 0.0f, -1.0f};

  // Follows the scene's Lightmap components and static models: reads new files, forgets gone ones, finds each
  // model's surface, giving its mesh the coordinates it needs. Needs the GL context.
  void update(ComponentManager &componentManager, ResourceSystem &resources);
  // Gets a file ready ahead of its Lightmap, whose first update() then costs next to nothing: read on a worker thread,
  // then sent to the GPU by pumpPreloads, a few megabytes at a time (the file of a big area has a hundred). An update
  // that needs it sooner does what is left at once.
  void preload(const std::string &path); // as Lightmap::bakedPath
  bool isPreloading(const std::string &path) const;
  bool pumpPreloads(size_t budgetBytes); // once per frame; needs the GL context. Whether it had something to do
  // Those no Lightmap takes by the next update() are let go
  void dropPreloads();
  size_t preloadCount() const { return m_ahead.size(); }
  int layerCount() const { return static_cast<int>(m_layerUsed.size()); } // the array's, in use or not
  // Replaces a Lightmap's data (a bake's result); `source` is the bakedPath it stands for
  void setData(Entity entity, LightmapData data, const std::string &source);
  const LightmapData *data(Entity entity) const;
  bool empty() const { return m_active.empty(); }
  // Where a model's lightmap is, for the shaders: xy offset and z scale of its coordinates in the array, w the lightmap
  // it is in * kLayersPerLightmap + its page's first layer
  const glm::vec4 &surfaceOf(Entity entity) const {
    const auto found = m_surfaces.find(entity);
    return found == m_surfaces.end() ? kNone : found->second.place;
  }
  int surfaceCount() const; // models drawn with a lightmap
  struct LightState {
    bool baked = false; // it must not shine: the lightmaps and light probes have it
    float mask = -1.0f; // the lightmap with its shadows * 4 + their channel, -1: none
  };
  LightState lightState(const Light &light, const glm::vec3 &position, const glm::vec3 &direction) const;
  // How bright the lights that flicker are at a moment; one that is not there any more, or is elsewhere, is off
  void updateFlickers(ComponentManager &componentManager, float time);
  // Always a 2D texture array, so the sampler is never left with another kind
  GLuint texture();
  void apply(const Shader &shader) const;
  void shutdown();

  static constexpr int kLayersPerLightmap = 4096; // (see surfaceOf)
  static constexpr int kMaxLightmaps = 8;         // used at once

private:
  struct Slot {
    LightmapData data;
    bool hasData = false;
    bool hidden = false;
    std::string sourcePath, triedPath;
    uint64_t revision = 0;
    float intensity = 1.0f;
    int firstLayer = -1;              // in the array; -1: it is not there
    bool noRoom = false;              // the array could not take it
    int firstFlicker = 0;             // in m_flickers; kMostFlickers when they do not fit: they stay steady
    std::vector<uint8_t> meshRefused; // the mesh is not the one that was baked
    std::unordered_map<std::string, std::vector<uint32_t>> surfacesOf; // by mesh path
  };
  struct Found {
    Transform transform; // when it was looked up
    uint32_t mesh = 0;
    uint64_t meshRevision = 0;
    uint64_t pass = 0; // the last update that saw it
    glm::vec4 place{0.0f, 0.0f, 0.0f, -1.0f};
  };
  // A file getting ready (preload)
  struct FileRead {
    LightmapData data;
    bool ok = false;
    std::string why;
  };
  struct Ahead {
    std::future<FileRead> read; // no longer valid once taken into `file`
    FileRead file;
    int firstLayer = -1;
    bool noRoom = false;
    size_t sentRows = 0; // of all its layers
    bool dropped = false;
    bool ready() const { return !read.valid() && (!file.ok || noRoom || sentRows == rowsOf(file.data)); }
  };
  static size_t rowsOf(const LightmapData &data) {
    return static_cast<size_t>(data.pages) * data.layersPerPage * data.pageSize;
  }
  static FileRead readFile(const std::string &path);
  std::unordered_map<std::string, Ahead> m_ahead; // by bakedPath
  std::map<Entity, Slot> m_slots;
  std::vector<std::pair<Entity, uint64_t>> m_active; // what the texture holds: the lightmap and its data's revision
  std::unordered_map<Entity, Found> m_surfaces;
  uint64_t m_pass = 0;
  std::unordered_map<std::string, std::string> m_meshPaths; // as resources have it, to as scenes have it
  GLuint m_texture = 0, m_empty = 0;
  static constexpr int kMostFlickers = 64; // of all the lightmaps in use; the last one is always 1, for those past it
  float m_flickers[kMostFlickers] = {};
  int m_size = 1; // of the array's layers
  // The array keeps its layers when a lightmap goes, for the next one; it goes when none is left
  std::vector<char> m_layerUsed;
  uint64_t m_nextRevision = 1;

  // Finds (making the array bigger if it has to) and marks layers for a lightmap; -1: there is no room
  int takeLayers(const LightmapData &data);
  void freeLayers(int first, const LightmapData &data);
  bool growArray(int size, int layers);
  // Sends rows of a lightmap to its layers, from row `from` on, up to about `budgetBytes`; how many it has sent in all
  size_t sendRows(const LightmapData &data, int firstLayer, size_t from, size_t budgetBytes);
  glm::vec4 find(const Transform &transform, const std::string &path, Mesh &mesh);
};
