#pragma once
// Mesh class for loading OBJ/GLB files and managing vertex/index buffers.

#include "rendering/resources/alphaMode.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/decodedImage.h"
#include <algorithm>
#include <cstdint>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

struct Vertex {
  glm::vec3 position;
  glm::vec3 normal;
  glm::vec2 texCoord;
  // Direction of +u on the surface (xyz) and the bitangent's sign (w: bitangent = cross(normal, tangent) * w), for
  // normal maps; all zero until a loader reads or generates it
  glm::vec4 tangent{0.0f};

  friend bool operator==(const Vertex &a, const Vertex &b) {
    return a.position == b.position && a.normal == b.normal && a.texCoord == b.texCoord && a.tangent == b.tangent;
  }
};

struct MtlMaterialData {
  std::string name;
  std::string diffuseTexPath;
  std::string normalTexPath;
  std::string emissionTexPath;
  std::string metallicRoughnessTexPath;
  std::string occlusionTexPath;
  // Embedded images (glTF), as indices into MeshData::images; Mesh::upload turns them into the texture ids below
  int diffuseImage = -1;
  int normalImage = -1;
  int emissionImage = -1;
  int metallicRoughnessImage = -1;
  int occlusionImage = -1;
  GLuint diffuseTextureId = 0;
  GLuint normalTextureId = 0;
  GLuint emissionTextureId = 0;
  GLuint metallicRoughnessTextureId = 0;
  GLuint occlusionTextureId = 0;
  glm::vec3 diffuseColor{0.8f};
  glm::vec3 emissionColor{0.0f};
  float metallic = 0.0f;  // glTF: metallicFactor; OBJ: 0
  float roughness = 0.5f; // glTF: roughnessFactor; OBJ: from Ns
  float occlusionStrength = 1.0f;
  float emissionStrength = 1.0f;   // KHR_materials_emissive_strength; scales the emission color
  glm::vec4 baseColorFactor{1.0f}; // multiplies the diffuse texture (glTF); alpha multiplies its alpha
  AlphaMode alphaMode = AlphaMode::Opaque;
  float alphaCutoff = 0.5f;
  bool doubleSided = false;
  bool unlit = false; // KHR_materials_unlit: shown at its base color, without lighting or shadows
};

// A named part of a mesh (an OBJ object/group or a glTF node primitive), kept in file order. Parts are what
// materials are assigned to; in the index buffer they are laid out by material, so parts that share a material sit
// next to each other and can be drawn with one call.
struct Submesh {
  uint32_t indexStart;
  uint32_t indexCount;
  int materialIndex = -1;
  std::string name;
};

// A run of indices in the index buffer
struct IndexRange {
  uint32_t start = 0;
  uint32_t count = 0;
};

// A simplified version of the whole mesh (level of detail), made at load time by Mesh::generateLods. Its indices follow
// the level before it in the same index buffer and use the same vertices, so a skinned mesh keeps its joints and
// weights; the submeshes' own ranges are level 0 and never change.
struct MeshLod {
  // How far the simplified surface can lie from the original, in model units (it grows with the level)
  float error = 0.0f;
  uint32_t triangles = 0;
  IndexRange range;              // every part together: the parts' ranges below, back to back
  std::vector<IndexRange> parts; // one per submesh, in the submeshes' order; laid out in Mesh::getDrawOrder's order
};

// Skeletal animation (glTF skins and animations). A vertex follows up to four joints, by weight; the joints are nodes
// of the model's node tree, which the clips animate. Parts of an animated model that have no skin follow their own
// node as a single joint, so a sword parented to a hand moves with it.
struct VertexSkin {
  glm::vec4 joints{0.0f};  // joint indices
  glm::vec4 weights{0.0f}; // summing to 1
};

// One node's position, rotation and scale relative to its parent
struct NodePose {
  glm::vec3 translation{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 scale{1.0f};
};

struct SkeletonNode {
  std::string name;
  int parent = -1; // index in Skeleton::nodes
  // Rest pose, relative to the parent
  glm::vec3 translation{0.0f};
  glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 scale{1.0f};
};

struct Skeleton {
  std::vector<SkeletonNode> nodes;
  std::vector<int> order;             // node indices, parents before children
  std::vector<int> jointNodes;        // joint -> node
  std::vector<glm::mat4> inverseBind; // per joint: from the model's space into the joint's, at rest
};

struct AnimationChannel {
  enum class Path { Translation, Rotation, Scale };
  enum class Interpolation { Linear, Step, CubicSpline };
  int node = -1;
  Path path = Path::Translation;
  Interpolation interpolation = Interpolation::Linear;
  int track = 0;                 // index in AnimationClip::tracks: the key times the values belong to
  std::vector<glm::vec4> values; // xyz (rotation: xyzw); CubicSpline: in-tangent, value, out-tangent per key
  // Linear rotation only, made by AnimationClip::addChannel: the keys are unit quaternions, each taking the short way
  // from the one before, and per interval this holds the angle between the two, 1/sin and cot of it, so a sample is one
  // sine and one cosine (angle 0: the keys are so close that a normalized lerp is within 1e-6 of the slerp)
  std::vector<glm::vec3> arcs;
};

// The key times that one or more channels of a clip share (the channels of a clip mostly do), so that a sample finds
// where it falls once for all of them
struct AnimationTrack {
  std::vector<float> times; // ascending, not empty
  size_t firstChannel = 0;  // its channels are AnimationClip::channels[firstChannel, firstChannel + channelCount)
  size_t channelCount = 0;
};

// A channel whose value is the same at every key (exporters write one for every bone, moving or not): it is laid over
// the rest pose once, not found at every sample
struct ConstantChannel {
  int node = -1;
  AnimationChannel::Path path = AnimationChannel::Path::Translation;
  glm::vec4 value{0.0f}; // as for AnimationChannel::values; a rotation is a unit quaternion
};

struct AnimationClip {
  std::string name;
  float duration = 0.0f;                  // seconds
  std::vector<AnimationChannel> channels; // those that change, grouped by track
  std::vector<AnimationTrack> tracks;
  std::vector<ConstantChannel> constants;

  // Adds a channel with its key times (not empty): to the track of equal times or a new one, with its values prepared,
  // or, when its value never changes, to `constants`
  void addChannel(AnimationChannel channel, std::vector<float> times);
};

// A vertex of an animated model at rest, in the model's space, for fitting shapes to the body (hurtboxes): the node it
// follows most, and whether it belongs to a rigid piece hung from a node (a helmet, a sword) rather than the skin
struct BodyPoint {
  glm::vec3 position{0.0f};
  int node = -1;
  bool rigid = false;
};

// What a skinned or animated mesh keeps for the animation system
struct MeshAnimation {
  Skeleton skeleton;
  // skeleton.jointNodes from this one on are rigid pieces (unskinned mesh nodes), not the skins' joints
  size_t skinJointCount = 0;
  // Every vertex at rest (see BodyPoint), filled when the mesh is parsed. Kept for the mesh's life (20 bytes a vertex,
  // ~100 KB for the knight; shared by every entity of the model), because the skin weights are on the GPU only after
  // that and a ragdoll file edited in the editor fits the hurtboxes again
  std::vector<BodyPoint> bodyPoints;
  std::vector<AnimationClip> clips;
  std::vector<glm::mat4> restJointMatrices; // the rest pose, for entities without an Animator
  std::vector<glm::mat4> restGlobals; // every node's model-space matrix at rest (for bone sockets without an Animator)
  std::vector<NodePose> restPose;     // every node's rest pose (the loader fills it; sampling copes without)
  // Each clip posed at time 0, the reference of an additive layer; made on first use, by the main thread alone (the
  // one that poses), so it lives and dies with the model. Empty until worked out.
  mutable std::vector<std::vector<NodePose>> firstFrames;
  // Each clip's starting point for sampling: the rest pose with the clip's constant channels laid over it. The same.
  mutable std::vector<std::vector<NodePose>> clipBases;
  std::vector<ClipSharing::Source> sharedFrom; // the files whose clips were added to its own
  int findClip(std::string_view name) const {
    for (size_t i = 0; i < clips.size(); ++i)
      if (clips[i].name == name)
        return static_cast<int>(i);
    return -1;
  }
};

// A part as a loader produces it, before Mesh::layoutParts places its indices
struct PendingPart {
  std::string name;
  int materialIndex = -1;
  std::vector<uint32_t> indices;
};

// Everything a loader produces, without touching OpenGL, so it can be built on a worker thread
struct MeshData {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices; // parts laid out by material, then the simplified levels (see lods)
  std::vector<Submesh> submeshes;
  // The simplified levels (1, 2...), after the original indices; the original is whatever precedes lods.front().range
  std::vector<MeshLod> lods;
  std::vector<MtlMaterialData> materials;
  std::vector<DecodedImage> images;                             // embedded images
  std::unordered_map<std::string, DecodedImage> externalImages; // texture files, by baseDir + relative path
  std::string baseDir;
  glm::vec3 boundsCenter{0.0f};
  float boundsRadius = 0.0f;
  glm::vec3 boundsMin{0.0f}, boundsMax{0.0f};
  // Skinned or animated models: one entry per vertex, and the skeleton and clips (empty for static models)
  std::vector<VertexSkin> skin;
  std::shared_ptr<MeshAnimation> animation;
  // Welded positions and triangles for queries, built by parse (on the loading thread); Mesh keeps them
  std::vector<glm::vec3> collisionVertices;
  std::vector<uint32_t> collisionIndices;
  std::vector<int> collisionSubmeshes; // submesh index of each triangle in collisionIndices (-1 if none)
  bool loaded = false;
  bool fromCache = false; // read from the mesh cache instead of parsing the file
};

// Texture coordinates for lightmaps: no two triangles share a spot. Making them cuts the mesh into pieces, so some
// vertices are repeated; a mesh takes them (Mesh::applyLightmapUvs) when something that has a lightmap is drawn with
// it.
struct LightmapUvs {
  uint64_t meshHash = 0;          // of the mesh they were made for (Mesh::lightmapHash)
  std::vector<uint32_t> vertices; // the mesh's vertex that each one is
  std::vector<glm::vec2> uvs;     // of each, from 0 to 1
  std::vector<uint32_t> indices;  // in place of the mesh's, triangle by triangle
};

// A mesh's triangles at full detail, read back from the GPU
struct MeshGeometry {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
};

class Mesh {
private:
  GLuint m_VAO = 0;
  GLuint m_VBO = 0;
  GLuint m_EBO = 0;
  std::vector<Submesh> m_submeshes;
  std::vector<MeshLod> m_lods; // level 1 and up; level 0 is the submeshes
  std::vector<MtlMaterialData> m_mtlMaterials;
  std::string m_baseDir;

  // Bounding sphere in model space, used for frustum culling
  glm::vec3 m_boundsCenter{0.0f};
  float m_boundsRadius = 0.0f;
  // Bounding box in model space
  glm::vec3 m_boundsMin{0.0f}, m_boundsMax{0.0f};
  // The triangles in memory, for picking and collision queries: one vertex per distinct position (the GPU copy
  // repeats positions for each normal and UV), three indices per triangle
  std::vector<glm::vec3> m_collisionVertices;
  std::vector<uint32_t> m_collisionIndices;
  std::vector<int> m_collisionSubmeshes;
  uint64_t m_collisionId = 0; // see collisionId
  // Skinned or animated meshes: joint indices and weights (vertex attributes 11 and 12), and the skeleton and clips
  GLuint m_skinVBO = 0;
  std::shared_ptr<MeshAnimation> m_animation;
  // From where each vertex is at rest (`positions`): an animated model's own are in their joints' spaces
  static void buildCollisionGeometry(MeshData &data, const std::vector<glm::vec3> &positions);
  // How many indices the original (level 0) triangles take: the simplified levels come after them
  static uint32_t baseIndexCount(const MeshData &data);

  std::vector<uint32_t> m_drawOrder; // submesh indices sorted by indexStart
  uint32_t m_indexCount = 0;
  // Lightmap coordinates: those it has (attribute 14, in a buffer of their own) and how often its buffers changed
  GLuint m_lightmapVBO = 0;
  std::shared_ptr<const LightmapUvs> m_lightmapUvs;
  uint64_t m_revision = 0;
  uint32_t m_vertexCount = 0;
  void setVertexAttributes();

  void resetMesh();
  // Fills data.submeshes (in file order) and data.indices (grouped by material, in order of first use)
  static void layoutParts(std::vector<PendingPart> &parts, MeshData &data);
  // Fills the tangents still zero from each triangle's UVs. The bitangent follows +v, which is up in the image for
  // every format: the glTF loader flips v and the image rows together, so normal maps keep their green direction.
  static void generateTangents(MeshData &data);
  // Embedded images of a cached glTF (MeshCache restores how many and their kinds), from the texture cache only;
  // false if any is missing, and the file must be parsed
  static bool loadCachedImages(const std::string &file, MeshData &data);
  // Levels of detail for a mesh of at least kLodMinTriangles triangles (see MeshLod): up to kMaxLodLevels, each aiming
  // at half the triangles of the one before, part by part so materials and shaders stay right, with the borders of
  // each part kept so no cracks open between parts. Fills data.lods and appends their indices; a loader's result is
  // given them before it goes to the mesh cache.
  static void generateLods(MeshData &data);
  static bool parseOBJ(std::string filename, MeshData &data);
  static bool parseGLB(std::string filename, MeshData &data);

public:
  // Texture cache key of a glTF file's embedded image, shared by the glTF loader and the mesh cache
  static std::string embeddedImageKey(const std::string &file, size_t image);
  // Meshes smaller than this get no levels of detail; the others up to kMaxLodLevels simplified ones
  static constexpr uint32_t kLodMinTriangles = 1000;
  static constexpr int kMaxLodLevels = 3;

  Mesh() = default;
  // Parses and uploads in one go, on the calling (main) thread
  explicit Mesh(const std::string filename);

  // Reads the file and decodes its textures (embedded and external) without touching OpenGL; safe on any thread
  static MeshData parse(std::string filename);
  // Only the skeleton and the clips of a glTF file (no meshes, no images); null when it cannot be read. Any thread.
  static std::shared_ptr<MeshAnimation> parseAnimation(std::string filename);
  // Creates the GL buffers and textures; main thread only. Leaves data.externalImages for the texture cache.
  void upload(MeshData &data);
  ~Mesh();

  Mesh(const Mesh &) = delete;
  Mesh &operator=(const Mesh &) = delete;

  Mesh(Mesh &&other) noexcept
      : m_VAO(std::exchange(other.m_VAO, 0)), m_VBO(std::exchange(other.m_VBO, 0)),
        m_EBO(std::exchange(other.m_EBO, 0)), m_submeshes(std::move(other.m_submeshes)),
        m_lods(std::move(other.m_lods)), m_mtlMaterials(std::move(other.m_mtlMaterials)),
        m_baseDir(std::move(other.m_baseDir)), m_boundsCenter(other.m_boundsCenter),
        m_boundsRadius(other.m_boundsRadius), m_boundsMin(other.m_boundsMin), m_boundsMax(other.m_boundsMax),
        m_collisionVertices(std::move(other.m_collisionVertices)),
        m_collisionIndices(std::move(other.m_collisionIndices)),
        m_collisionSubmeshes(std::move(other.m_collisionSubmeshes)),
        m_collisionId(std::exchange(other.m_collisionId, 0)), m_skinVBO(std::exchange(other.m_skinVBO, 0)),
        m_animation(std::move(other.m_animation)), m_drawOrder(std::move(other.m_drawOrder)),
        m_indexCount(other.m_indexCount), m_lightmapVBO(std::exchange(other.m_lightmapVBO, 0)),
        m_lightmapUvs(std::move(other.m_lightmapUvs)), m_revision(other.m_revision),
        m_vertexCount(other.m_vertexCount) {}

  Mesh &operator=(Mesh &&other) noexcept {
    if (this != &other) {
      glDeleteVertexArrays(1, &m_VAO);
      glDeleteBuffers(1, &m_VBO);
      glDeleteBuffers(1, &m_EBO);
      m_VAO = std::exchange(other.m_VAO, 0);
      m_VBO = std::exchange(other.m_VBO, 0);
      m_EBO = std::exchange(other.m_EBO, 0);
      m_submeshes = std::move(other.m_submeshes);
      m_lods = std::move(other.m_lods);
      m_mtlMaterials = std::move(other.m_mtlMaterials);
      m_baseDir = std::move(other.m_baseDir);
      m_boundsCenter = other.m_boundsCenter;
      m_boundsRadius = other.m_boundsRadius;
      m_boundsMin = other.m_boundsMin;
      m_boundsMax = other.m_boundsMax;
      m_collisionVertices = std::move(other.m_collisionVertices);
      m_collisionIndices = std::move(other.m_collisionIndices);
      m_collisionSubmeshes = std::move(other.m_collisionSubmeshes);
      m_collisionId = std::exchange(other.m_collisionId, 0);
      if (m_skinVBO)
        glDeleteBuffers(1, &m_skinVBO);
      m_skinVBO = std::exchange(other.m_skinVBO, 0);
      m_animation = std::move(other.m_animation);
      m_drawOrder = std::move(other.m_drawOrder);
      m_indexCount = other.m_indexCount;
      if (m_lightmapVBO)
        glDeleteBuffers(1, &m_lightmapVBO);
      m_lightmapVBO = std::exchange(other.m_lightmapVBO, 0);
      m_lightmapUvs = std::move(other.m_lightmapUvs);
      m_revision = std::max(m_revision, other.m_revision) + 1;
      m_vertexCount = other.m_vertexCount;
    }
    return *this;
  }

  GLuint getVAO() const { return m_VAO; }
  bool isLoaded() const { return m_VAO != 0; }
  const std::vector<Submesh> &getSubmeshes() const { return m_submeshes; }
  // Submesh indices in index-buffer order: neighbors here are contiguous ranges that can be merged into one draw
  const std::vector<uint32_t> &getDrawOrder() const { return m_drawOrder; }
  // All parts together, for passes that ignore materials (shadows)
  uint32_t getIndexCount() const { return m_indexCount; }
  // Levels of detail: 1 for a mesh with none, else the original (level 0) and its simplified versions, each coarser
  // than the one before. Out-of-range levels are clamped to the coarsest.
  int lodCount() const { return 1 + static_cast<int>(m_lods.size()); }
  // Where a part's triangles are at a level (level 0: the submesh's own range), and all parts' together
  IndexRange partRange(uint32_t part, int level) const;
  IndexRange lodRange(int level) const;
  uint32_t lodTriangles(int level) const { return lodRange(level).count / 3; }
  // How far a level's surface can lie from the original, in model units (0 for level 0)
  float lodError(int level) const;
  // Index of the first part with this name, or -1
  int findSubmesh(std::string_view name) const;
  const std::vector<MtlMaterialData> &getMtlMaterials() const { return m_mtlMaterials; }
  std::string_view getBaseDir() const { return m_baseDir; }
  glm::vec3 getBoundsCenter() const { return m_boundsCenter; }
  float getBoundsRadius() const { return m_boundsRadius; }
  glm::vec3 getBoundsMin() const { return m_boundsMin; }
  glm::vec3 getBoundsMax() const { return m_boundsMax; }
  // Model-space triangles for queries (see ModelQueries): positions, and three indices per triangle
  const std::vector<glm::vec3> &getCollisionVertices() const { return m_collisionVertices; }
  const std::vector<uint32_t> &getCollisionIndices() const { return m_collisionIndices; }
  const std::vector<int> &getCollisionSubmeshes() const { return m_collisionSubmeshes; }
  // Names these collision triangles: no other upload, of this mesh or another, ever has the same (0: none)
  uint64_t collisionId() const { return m_collisionId; }
  // Skinned or animated: drawn with its joints' matrices (see AnimationSystem); null for static meshes
  const MeshAnimation *getAnimation() const { return m_animation.get(); }
  // To add clips to it (ClipSharing), on the main thread and not while posing; AnimationSystem::clipsChanged after it
  MeshAnimation *editAnimation() { return m_animation.get(); }
  bool isSkinned() const { return m_animation != nullptr; }

  // Lightmaps (static meshes). The triangles as they are on the GPU now; main thread only.
  MeshGeometry readGeometry() const;
  // A skinned mesh's joints and weights, a vertex each, as they are on the GPU (empty when it is not skinned)
  std::vector<VertexSkin> readSkin() const;
  // Makes lightmap coordinates for the mesh (null when it cannot: no triangles); the ones it already has, if it has.
  // Takes a while for a large mesh. `texelsPerUnit` is how fine the coarsest lightmap that will use them is, in the
  // mesh's own units: the pieces are kept two texels apart there, so the light on one side of a thin wall does not show
  // on the other. 0: fine enough not to matter.
  std::shared_ptr<const LightmapUvs> makeLightmapUvs(float texelsPerUnit = 0.0f) const;
  // Gives the mesh these, once: false when they are for another mesh, or it has others. Its parts and their triangles
  // stay where they are; its levels of detail are made again.
  bool applyLightmapUvs(const std::shared_ptr<const LightmapUvs> &uvs);
  const std::shared_ptr<const LightmapUvs> &lightmapUvs() const { return m_lightmapUvs; }
  // Grows when the mesh's buffers are made again
  uint64_t revision() const { return m_revision; }
  static uint64_t lightmapHash(size_t vertexCount, const std::vector<uint32_t> &indices);
};