#pragma once
// Decals at run time (see components/decal.h). Each is made of triangles cut from the surfaces inside its box, once, on
// the CPU; they are drawn over those surfaces, pulled a little toward the camera, with the lit shader. So a decal costs
// what its few triangles cover, follows a body that moves, and takes the surface's lightmap and shadows.
//
// On an animated model it is cut from the pose of the moment and bends with the bones after that (setPoses).
// See-through and cut-out parts take none.

#include "components/decal.h"
#include "foundation/ecs/componentManager.h"
#include "gpu/owned.h"
#include "rendering/resources/mesh.h"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

class ResourceSystem;

// A decal a game sticks on (Engine::addDecal): its look, and where
struct DecalOptions : Decal {
  glm::vec3 position{0.0f};           // on the surface
  glm::vec3 normal{0.0f, 1.0f, 0.0f}; // of the surface
  std::optional<float> turn;          // degrees around the normal; none: any
  std::optional<float> reach;         // how near surfaces are painted, in place of `depth`; none: half its size
  float life = 0.0f;                  // seconds it lasts; 0: until it makes room for another
  float fade = 1.0f;                  // seconds of those it takes to fade out
  Entity entity = -1;                 // paint only this one; -1: whatever is there
};

// As decal.vert has it
struct DecalVertex {
  glm::vec3 position; // in the space of what it is on
  glm::vec3 normal;
  glm::vec2 uv;
  glm::vec4 tangent;
  glm::vec4 color;
  float end;       // when it is gone, 0: never
  float fadeSpeed; // 1 over how long it takes to fade
  float height;    // in the box, from -0.5 to 0.5
  glm::vec2 lightmapUv;
  glm::vec4 joints{0.0f}, weights{0.0f}; // on an animated model: the bones that move it (Mesh's VertexSkin)
};

namespace decals {
// Where a decal's box is, from the cube of side 1 around the origin: up is +Y, the picture's right +X, its top -Z
glm::mat4 boxAt(const glm::vec3 &position, const glm::vec3 &normal, float turnDegrees, const glm::vec2 &size,
                float depth);

// Cuts triangles of a thing placed by `model` against a decal's box
class Cutter {
public:
  struct Corner {
    glm::vec3 position, normal;
    glm::vec2 lightmapUv{0.0f};
    glm::vec4 joints{0.0f}, weights{0.0f}; // of an animated model; a point between corners takes the bones of both
  };
  Cutter(const glm::mat4 &box, const glm::mat4 &model, float maxAngleDegrees);
  // False when the box or the model is flat: nothing can be cut
  bool valid() const { return m_valid; }
  // Whether anything inside these bounds (in the model's space) can be in the box
  bool reaches(const glm::vec3 &min, const glm::vec3 &max) const;
  // Adds what of the triangle is inside the box, as triangles. `bothSides`: it is seen from behind too.
  void cut(const Corner (&triangle)[3], bool bothSides, std::vector<DecalVertex> &out) const;

private:
  glm::mat4 m_toBox{1.0f};
  glm::mat3 m_normals{1.0f};
  glm::vec3 m_up{0.0f}, m_tangent{0.0f};
  float m_minCosine = 0.0f;
  bool m_valid = false;
};
} // namespace decals

class Decals {
public:
  struct Batch {   // drawn at once
    Entity entity; // what it is on
    int first = 0, count = 0;
    gpu::Texture texture, normalMap;
    float roughness = 0.9f, metallic = 0.0f;
    DecalBlend blend = DecalBlend::Lit;
    bool bothSides = false;
    bool skinned =
        false; // on an animated model: its vertices are moved by the bones, and center and radius are of the rest pose
    glm::vec3 center{0.0f}; // of a sphere around it, in the entity's space
    float radius = 0.0f;
  };
  using Test = std::function<bool(Entity)>;
  // The joint matrices an animated model is drawn with now (AnimationSystem::getJointMatrices); none: they take no
  // decals
  using Poses = std::function<const std::vector<glm::mat4> *(Entity)>;
  void setPoses(Poses poses) { m_poses = std::move(poses); }

  // Sticks one on. Its number, or 0 when there is no surface there.
  int add(const DecalOptions &options, ComponentManager &components, ResourceSystem &resources, float now);
  bool remove(int id);
  // Those added (not the Decal components')
  void clear();
  int count() const;
  void setMax(int count);
  int max() const { return m_max; }
  int triangleCount() const { return static_cast<int>(m_vertices.size() / 3); } // of them all

  // Each frame: follows the Decal components and what they are on, forgets decals that ended or lost what they were
  // on. A component's paints whatever is in its box; while the game is `running`, what moves (not `isStatic`) keeps
  // the decal it had and is not painted as it goes by.
  void update(ComponentManager &components, ResourceSystem &resources, float now, const Test &isStatic, bool running);
  // Calls visit(texture) with every texture a decal has
  template <typename Visit> void forEachTexture(Visit visit) const {
    const auto each = [&](gpu::Texture texture, gpu::Texture normalMap) {
      if (texture)
        visit(texture);
      if (normalMap)
        visit(normalMap);
    };
    for (const Item &item : m_added)
      each(item.texture, item.normalMap);
    for (const auto &[entity, item] : m_placed)
      each(item.texture, item.normalMap);
  }
  const std::vector<Batch> &batches() const { return m_batches; }
  const std::vector<DecalVertex> &vertices() const { return m_vertices; } // the batches' triangles, in order
  // Where shaders read the triangles
  uint64_t vertexAddress();
  void shutdown() { *this = Decals(); }
  float now() const { return m_now; }

  static constexpr int kDefaultMax = 256;

private:
  struct Surface {
    Entity entity;
    glm::mat4 model;
    uint64_t state; // changes with anything that would change the cut
  };
  struct Piece {
    Surface surface;
    bool bothSides = false, skinned = false;
    std::vector<DecalVertex> vertices;
  };
  struct Item {
    int id = 0;
    Decal look;
    gpu::Texture texture, normalMap;
    glm::mat4 box{1.0f};
    float ends = 0.0f, fade = 0.0f;
    std::vector<Piece> pieces;
    uint64_t surfaces = 0;  // of a component's decal: what was inside its box
    bool waiting = false;   // a component's, not cut yet
    glm::mat4 cutBox{0.0f}; // the box and the angle of the last cut
    float cutMaxAngle = -1.0f;
  };
  struct Shape {
    uint64_t revision = 0;
    uint64_t used = 0; // the last update that needed it
    MeshGeometry geometry;
    std::vector<VertexSkin> skin; // of an animated mesh
  };
  std::vector<Item> m_added;                    // oldest first
  std::map<Entity, Item> m_placed;              // the Decal components'
  std::unordered_map<uint32_t, Shape> m_shapes; // read back from the GPU, by mesh
  std::vector<Batch> m_batches;
  std::vector<DecalVertex> m_vertices;
  gpu::OwnedBuffer m_buffer; // of m_vertices; none: they changed
  bool m_dirty = false;
  int m_nextId = 1, m_max = kDefaultMax;
  uint64_t m_frame = 0;
  Entity m_lastChecked = -1;
  float m_now = 0.0f;
  Poses m_poses;

  std::vector<Surface> surfacesIn(const glm::mat4 &box, ComponentManager &components, ResourceSystem &resources,
                                  const Test &accept) const;
  static uint64_t stateOf(Entity entity, ComponentManager &components, ResourceSystem &resources);
  void cut(Item &item, const std::vector<Surface> &surfaces, ComponentManager &components, ResourceSystem &resources);
  bool cutOn(Item &item, const Surface &surface, ComponentManager &components, ResourceSystem &resources);
  // False when nothing is left of what it was on
  bool keepUp(Item &item, ComponentManager &components, ResourceSystem &resources);
  void place(Entity entity, Item &item, ComponentManager &components, ResourceSystem &resources, const Test &isStatic,
             bool running);
  void rebuild();
  void loadTextures(Item &item, ResourceSystem &resources);
};
