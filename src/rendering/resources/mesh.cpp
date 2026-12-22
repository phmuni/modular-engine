// Mesh class core: buffer management and loader dispatch by file extension.

#include "rendering/resources/mesh.h"
#include "rendering/resources/clipSharing.h"
#include "rendering/resources/modelExtract.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/material.h"
#include "rendering/resources/meshCache.h"
#include "foundation/core/fileCache.h"
#include "rendering/resources/textureProcessing.h"
#include <algorithm>
#include <cstring>
#include <cctype>
#include <filesystem>
#include <future>
#include <meshoptimizer.h>
#include <xatlas.h>

namespace {

std::string toLowerCopy(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}


} // namespace

Mesh::Mesh(std::string filename) {
  MeshData data = parse(std::move(filename));
  upload(data);
}

MeshData Mesh::parse(std::string filename) {
  MeshData data;
  const std::string originalFilename = filename;
  std::string normalized = PathUtils::normalizeSeparators(std::move(filename));
  std::string extension = toLowerCopy(std::filesystem::path(normalized).extension().string());

  bool loaded = false;
  auto baseDirOf = [](const std::string &path) {
    auto slash = path.rfind('/');
    return slash != std::string::npos ? path.substr(0, slash + 1) : std::string("./");
  };
  if (extension == ".glb" || extension == ".gltf") {
    // Like OBJ files, from the mesh cache after the first time, with the embedded images from the texture cache
    if (MeshCache::read(normalized, data) && loadCachedImages(normalized, data)) {
      data.baseDir = baseDirOf(normalized);
      data.fromCache = loaded = true;
    } else {
      data = MeshData{};
      loaded = parseGLB(normalized, data);
      if (loaded)
        generateLods(data);
      if (loaded && !data.animation) // animated models are read from the file each time (the cache has no skeletons)
        MeshCache::write(normalized, data);
    }
  } else if (extension == ".obj") {
    // Parsing a large OBJ takes long; after the first time its result comes from the mesh cache
    if (MeshCache::read(normalized, data)) {
      data.baseDir = baseDirOf(normalized);
      data.fromCache = loaded = true;
    } else {
      loaded = parseOBJ(normalized, data);
      if (loaded) {
        generateLods(data);
        MeshCache::write(normalized, data);
      }
    }
  } else {
    loaded = parseOBJ(normalized, data);
    if (!loaded) {
      data = MeshData{};
      loaded = parseGLB(normalized, data);
    }
    if (loaded)
      generateLods(data);
  }

  if (!loaded || data.vertices.empty() || data.indices.empty()) {
    LOG_E("[Mesh] Failed to load: %s", originalFilename.c_str());
    return MeshData{};
  }

  if (data.animation) // `<model>.import.json` may name files whose clips it plays too
    for (const ModelAnimation &shared : readModelAnimations(normalized))
      ClipSharing::addFrom(*data.animation, shared.file, shared.options);

  // Where the vertices are at rest: an animated model's sit in their joints' spaces until skinned
  std::vector<glm::vec3> rest(data.vertices.size());
  for (size_t i = 0; i < data.vertices.size(); ++i)
    rest[i] = data.vertices[i].position;
  if (data.animation && data.skin.size() == data.vertices.size()) {
    const auto &joints = data.animation->restJointMatrices;
    for (size_t i = 0; i < rest.size(); ++i) {
      const VertexSkin &skin = data.skin[i];
      glm::mat4 matrix(0.0f);
      for (int k = 0; k < 4; ++k) {
        const int joint = static_cast<int>(skin.joints[k]);
        if (skin.weights[k] > 0.0f && joint >= 0 && joint < static_cast<int>(joints.size()))
          matrix += joints[joint] * skin.weights[k];
      }
      rest[i] = glm::vec3(matrix * glm::vec4(rest[i], 1.0f));
    }
    // The body at rest, each vertex with the node that moves it most, for shapes fitted to it (hurtboxes)
    MeshAnimation &animation = *data.animation;
    const auto &jointNodes = animation.skeleton.jointNodes;
    animation.bodyPoints.clear();
    animation.bodyPoints.reserve(rest.size());
    for (size_t i = 0; i < rest.size(); ++i) {
      const VertexSkin &skin = data.skin[i];
      int best = -1;
      for (int k = 0; k < 4; ++k) {
        const int joint = static_cast<int>(skin.joints[k]);
        if (skin.weights[k] > 0.0f && joint >= 0 && joint < static_cast<int>(jointNodes.size()) &&
            (best < 0 || skin.weights[k] > skin.weights[best]))
          best = k;
      }
      if (best < 0)
        continue;
      const size_t joint = static_cast<size_t>(skin.joints[best]);
      animation.bodyPoints.push_back({rest[i], jointNodes[joint], joint >= animation.skinJointCount});
    }
  }

  glm::vec3 boundsMin = rest.front();
  glm::vec3 boundsMax = boundsMin;
  for (const glm::vec3 &position : rest) {
    boundsMin = glm::min(boundsMin, position);
    boundsMax = glm::max(boundsMax, position);
  }
  data.boundsCenter = (boundsMin + boundsMax) * 0.5f;
  data.boundsMin = boundsMin;
  data.boundsMax = boundsMax;
  buildCollisionGeometry(data, rest);
  for (const glm::vec3 &position : rest)
    data.boundsRadius = glm::max(data.boundsRadius, glm::length(position - data.boundsCenter));
  if (data.animation)
    data.boundsRadius *= 1.5f; // animation reaches past the rest pose: culled a little later

  // Texture files are decoded here too, so the main thread only uploads them; several at once when there are several
  std::vector<std::pair<std::string, TextureKind>> textures;
  auto collect = [&](const std::string &relativePath, int embeddedImage, TextureKind kind) {
    if (relativePath.empty() || embeddedImage >= 0)
      return;
    std::string path = PathUtils::normalizeSeparators(data.baseDir + relativePath);
    if (std::none_of(textures.begin(), textures.end(), [&](const auto &texture) { return texture.first == path; }))
      textures.emplace_back(std::move(path), kind);
  };
  for (const auto &material : data.materials) {
    collect(material.diffuseTexPath, material.diffuseImage, TextureKind::Color);
    collect(material.normalTexPath, material.normalImage, TextureKind::Normal);
    collect(material.emissionTexPath, material.emissionImage, TextureKind::Color);
    collect(material.metallicRoughnessTexPath, material.metallicRoughnessImage, TextureKind::Data);
    collect(material.occlusionTexPath, material.occlusionImage, TextureKind::Data);
  }
  std::vector<std::future<DecodedImage>> decoding;
  for (size_t i = 1; i < textures.size(); ++i)
    decoding.push_back(std::async(std::launch::async, [&texture = textures[i]] {
      return Material::decodeTexture(texture.first, texture.second);
    }));
  if (!textures.empty())
    data.externalImages.emplace(textures[0].first, Material::decodeTexture(textures[0].first, textures[0].second));
  for (size_t i = 1; i < textures.size(); ++i)
    data.externalImages.emplace(textures[i].first, decoding[i - 1].get());

  data.loaded = true;
  return data;
}

void Mesh::upload(MeshData &data) {
  resetMesh();
  if (!data.loaded)
    return;

  // Embedded images become textures owned by this mesh's materials
  std::vector<GLuint> imageTextures(data.images.size(), 0);
  for (size_t i = 0; i < data.images.size(); ++i)
    if (!data.images[i].empty())
      imageTextures[i] = Material::uploadTexture(std::move(data.images[i]));
  auto textureFor = [&](int image) { return image >= 0 && image < static_cast<int>(imageTextures.size()) ? imageTextures[image] : 0; };
  for (auto &material : data.materials) {
    material.diffuseTextureId = textureFor(material.diffuseImage);
    material.normalTextureId = textureFor(material.normalImage);
    material.emissionTextureId = textureFor(material.emissionImage);
    material.metallicRoughnessTextureId = textureFor(material.metallicRoughnessImage);
    material.occlusionTextureId = textureFor(material.occlusionImage);
  }
  data.images.clear();

  m_indexCount = baseIndexCount(data);
  m_submeshes = std::move(data.submeshes);
  m_lods = std::move(data.lods);
  m_mtlMaterials = std::move(data.materials);
  m_baseDir = std::move(data.baseDir);
  m_boundsCenter = data.boundsCenter;
  m_boundsRadius = data.boundsRadius;
  m_boundsMin = data.boundsMin;
  m_boundsMax = data.boundsMax;
  m_collisionVertices = std::move(data.collisionVertices);
  m_collisionIndices = std::move(data.collisionIndices);
  m_collisionSubmeshes = std::move(data.collisionSubmeshes);
  static uint64_t lastCollisionId = 0; // (uploads are on the main thread only)
  m_collisionId = ++lastCollisionId;

  m_drawOrder.resize(m_submeshes.size());
  for (uint32_t i = 0; i < m_drawOrder.size(); ++i)
    m_drawOrder[i] = i;
  std::sort(m_drawOrder.begin(), m_drawOrder.end(),
            [&](uint32_t a, uint32_t b) { return m_submeshes[a].indexStart < m_submeshes[b].indexStart; });

  glGenVertexArrays(1, &m_VAO);
  glBindVertexArray(m_VAO);

  glGenBuffers(1, &m_VBO);
  glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
  glBufferData(GL_ARRAY_BUFFER, data.vertices.size() * sizeof(Vertex), data.vertices.data(), GL_STATIC_DRAW);

  glGenBuffers(1, &m_EBO);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_EBO);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, data.indices.size() * sizeof(uint32_t), data.indices.data(), GL_STATIC_DRAW);

  setVertexAttributes();
  m_vertexCount = static_cast<uint32_t>(data.vertices.size());
  ++m_revision;

  // Skinned: joints and weights in a second buffer, so static meshes do not carry them
  if (data.animation && data.skin.size() == data.vertices.size()) {
    glGenBuffers(1, &m_skinVBO);
    glBindBuffer(GL_ARRAY_BUFFER, m_skinVBO);
    glBufferData(GL_ARRAY_BUFFER, data.skin.size() * sizeof(VertexSkin), data.skin.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(11, 4, GL_FLOAT, GL_FALSE, sizeof(VertexSkin), (void *)offsetof(VertexSkin, joints));
    glEnableVertexAttribArray(11);
    glVertexAttribPointer(12, 4, GL_FLOAT, GL_FALSE, sizeof(VertexSkin), (void *)offsetof(VertexSkin, weights));
    glEnableVertexAttribArray(12);
    m_animation = std::move(data.animation);
  }

  glBindVertexArray(0);

  data.vertices = {};
  data.indices = {};
}

// Of the vertex buffer that is bound, on the vertex array that is bound
void Mesh::setVertexAttributes() {
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, position));
  glEnableVertexAttribArray(0);

  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, normal));
  glEnableVertexAttribArray(1);

  glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, texCoord));
  glEnableVertexAttribArray(2);

  // Location 10: 3-9 hold the per-instance matrices (Renderer::InstanceData)
  glVertexAttribPointer(10, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, tangent));
  glEnableVertexAttribArray(10);
}

MeshGeometry Mesh::readGeometry() const {
  MeshGeometry geometry;
  if (!m_VAO)
    return geometry;
  geometry.vertices.resize(m_vertexCount);
  geometry.indices.resize(m_indexCount);
  // As plain copies: binding the index buffer to its own target would change the bound vertex array
  glBindBuffer(GL_COPY_READ_BUFFER, m_VBO);
  glGetBufferSubData(GL_COPY_READ_BUFFER, 0, static_cast<GLsizeiptr>(geometry.vertices.size() * sizeof(Vertex)),
                     geometry.vertices.data());
  glBindBuffer(GL_COPY_READ_BUFFER, m_EBO);
  glGetBufferSubData(GL_COPY_READ_BUFFER, 0, static_cast<GLsizeiptr>(geometry.indices.size() * sizeof(uint32_t)),
                     geometry.indices.data());
  glBindBuffer(GL_COPY_READ_BUFFER, 0);
  return geometry;
}

std::vector<VertexSkin> Mesh::readSkin() const {
  std::vector<VertexSkin> skin;
  if (!m_skinVBO)
    return skin;
  skin.resize(m_vertexCount);
  glBindBuffer(GL_COPY_READ_BUFFER, m_skinVBO);
  glGetBufferSubData(GL_COPY_READ_BUFFER, 0, static_cast<GLsizeiptr>(skin.size() * sizeof(VertexSkin)), skin.data());
  glBindBuffer(GL_COPY_READ_BUFFER, 0);
  return skin;
}

uint64_t Mesh::lightmapHash(size_t vertexCount, const std::vector<uint32_t> &indices) {
  uint64_t hash = 1469598103934665603ull ^ vertexCount;
  for (uint32_t index : indices)
    hash = (hash ^ index) * 1099511628211ull;
  return hash;
}

std::shared_ptr<const LightmapUvs> Mesh::makeLightmapUvs(float texelsPerUnit) const {
  if (m_lightmapUvs)
    return m_lightmapUvs;
  const MeshGeometry geometry = readGeometry();
  if (geometry.indices.size() < 3)
    return nullptr;
  double area = 0.0;
  for (size_t i = 0; i + 2 < geometry.indices.size(); i += 3) {
    const glm::vec3 &a = geometry.vertices[geometry.indices[i]].position;
    area += 0.5 * glm::length(glm::cross(geometry.vertices[geometry.indices[i + 1]].position - a,
                                         geometry.vertices[geometry.indices[i + 2]].position - a));
  }
  if (!(area > 0.0) || !std::isfinite(area))
    return nullptr;

  struct Deleter {
    void operator()(xatlas::Atlas *atlas) const { xatlas::Destroy(atlas); }
  };
  std::unique_ptr<xatlas::Atlas, Deleter> atlas(xatlas::Create());
  xatlas::MeshDecl mesh;
  mesh.vertexCount = static_cast<uint32_t>(geometry.vertices.size());
  mesh.vertexPositionData = &geometry.vertices[0].position;
  mesh.vertexPositionStride = sizeof(Vertex);
  mesh.vertexNormalData = &geometry.vertices[0].normal;
  mesh.vertexNormalStride = sizeof(Vertex);
  mesh.indexCount = static_cast<uint32_t>(geometry.indices.size());
  mesh.indexData = geometry.indices.data();
  mesh.indexFormat = xatlas::IndexFormat::UInt32;
  if (xatlas::AddMesh(atlas.get(), mesh) != xatlas::AddMeshError::Success)
    return nullptr;
  xatlas::ChartOptions charts;
  charts.normalSeamWeight = 1001.0f; // a hard edge is a cut: light does not bleed around a corner
  xatlas::PackOptions packing;
  // As if for a lightmap this many texels across, the pieces 2 apart there: one for the filtering of each. Never for
  // more than 128 (in a finer one they are only farther apart), nor so few that the margins would be most of it.
  double across = 128.0;
  if (texelsPerUnit > 0.0f)
    across = std::clamp(texelsPerUnit * std::sqrt(area / 0.6), 16.0, 128.0);
  packing.padding = 2;
  packing.texelsPerUnit = static_cast<float>(across * std::sqrt(0.6 / area));
  packing.bruteForce = geometry.indices.size() < 3000;
  xatlas::Generate(atlas.get(), charts, packing);
  if (atlas->meshCount != 1 || atlas->width == 0 || atlas->height == 0 ||
      atlas->meshes[0].indexCount != geometry.indices.size())
    return nullptr;

  auto made = std::make_shared<LightmapUvs>();
  made->meshHash = lightmapHash(geometry.vertices.size(), geometry.indices);
  const xatlas::Mesh &out = atlas->meshes[0];
  const float size = static_cast<float>(std::max(atlas->width, atlas->height));
  for (uint32_t i = 0; i < out.vertexCount; ++i) {
    made->vertices.push_back(out.vertexArray[i].xref);
    made->uvs.emplace_back(out.vertexArray[i].uv[0] / size, out.vertexArray[i].uv[1] / size);
  }
  made->indices.assign(out.indexArray, out.indexArray + out.indexCount);
  return made;
}

bool Mesh::applyLightmapUvs(const std::shared_ptr<const LightmapUvs> &uvs) {
  if (!uvs || !m_VAO || isSkinned())
    return false;
  if (m_lightmapUvs) // the same ones, made by another bake (or read from another file)
    return m_lightmapUvs == uvs || (m_lightmapUvs->meshHash == uvs->meshHash && m_lightmapUvs->uvs == uvs->uvs &&
                                    m_lightmapUvs->vertices == uvs->vertices);
  const MeshGeometry geometry = readGeometry();
  if (uvs->indices.size() != geometry.indices.size() || uvs->uvs.size() != uvs->vertices.size() ||
      lightmapHash(geometry.vertices.size(), geometry.indices) != uvs->meshHash)
    return false;
  MeshData data;
  data.vertices.reserve(uvs->vertices.size());
  for (uint32_t vertex : uvs->vertices) {
    if (vertex >= geometry.vertices.size())
      return false;
    data.vertices.push_back(geometry.vertices[vertex]);
  }
  for (uint32_t index : uvs->indices)
    if (index >= data.vertices.size())
      return false;
  data.indices = uvs->indices;
  data.submeshes = m_submeshes;
  generateLods(data);

  m_lods = std::move(data.lods);
  m_vertexCount = static_cast<uint32_t>(data.vertices.size());
  glDeleteVertexArrays(1, &m_VAO);
  glGenVertexArrays(1, &m_VAO);
  glBindVertexArray(m_VAO);
  glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.vertices.size() * sizeof(Vertex)), data.vertices.data(),
               GL_STATIC_DRAW);
  setVertexAttributes();
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_EBO);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.indices.size() * sizeof(uint32_t)),
               data.indices.data(), GL_STATIC_DRAW);
  glGenBuffers(1, &m_lightmapVBO);
  glBindBuffer(GL_ARRAY_BUFFER, m_lightmapVBO);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(uvs->uvs.size() * sizeof(glm::vec2)), uvs->uvs.data(),
               GL_STATIC_DRAW);
  glVertexAttribPointer(14, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), nullptr);
  glEnableVertexAttribArray(14);
  glBindVertexArray(0);
  m_lightmapUvs = uvs;
  ++m_revision;
  return true;
}

std::string Mesh::embeddedImageKey(const std::string &file, size_t image) {
  return FileCache::canonicalKey(file) + "#image" + std::to_string(image);
}

bool Mesh::loadCachedImages(const std::string &file, MeshData &data) {
  for (size_t i = 0; i < data.images.size(); ++i) {
    DecodedImage &image = data.images[i];
    if (!TextureProcessing::loadCached(embeddedImageKey(file, i), file, image.kind, image))
      return false;
  }
  return true;
}

void Mesh::generateTangents(MeshData &data) {
  std::vector<Vertex> &vertices = data.vertices;
  bool missing = false;
  for (const Vertex &vertex : vertices)
    missing = missing || vertex.tangent == glm::vec4(0.0f);
  if (!missing)
    return;

  // Per vertex, the sum of the +u (tangents) and +v (bitangents) directions of the triangles around it
  std::vector<glm::vec3> tangents(vertices.size(), glm::vec3(0.0f));
  std::vector<glm::vec3> bitangents(vertices.size(), glm::vec3(0.0f));
  for (size_t i = 0; i + 2 < data.indices.size(); i += 3) {
    const uint32_t ia = data.indices[i], ib = data.indices[i + 1], ic = data.indices[i + 2];
    const Vertex &a = vertices[ia], &b = vertices[ib], &c = vertices[ic];
    const glm::vec3 edge1 = b.position - a.position, edge2 = c.position - a.position;
    const glm::vec2 uv1 = b.texCoord - a.texCoord;
    const glm::vec2 uv2 = c.texCoord - a.texCoord;
    const float determinant = uv1.x * uv2.y - uv2.x * uv1.y;
    if (std::abs(determinant) < 1e-12f)
      continue; // no UV area: says nothing about directions
    const float r = 1.0f / determinant;
    const glm::vec3 tangent = (edge1 * uv2.y - edge2 * uv1.y) * r;
    const glm::vec3 bitangent = (edge2 * uv1.x - edge1 * uv2.x) * r;
    for (uint32_t index : {ia, ib, ic}) {
      tangents[index] += tangent;
      bitangents[index] += bitangent;
    }
  }

  for (size_t i = 0; i < vertices.size(); ++i) {
    Vertex &vertex = vertices[i];
    if (vertex.tangent != glm::vec4(0.0f))
      continue; // read from the file
    const glm::vec3 normal = vertex.normal;
    // Made perpendicular to the normal (Gram-Schmidt); without UVs, any perpendicular direction will do
    glm::vec3 tangent = tangents[i] - normal * glm::dot(normal, tangents[i]);
    if (glm::dot(tangent, tangent) < 1e-12f)
      tangent = glm::cross(normal, std::abs(normal.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
    tangent = glm::normalize(tangent);
    const float handedness = glm::dot(glm::cross(normal, tangent), bitangents[i]) < 0.0f ? -1.0f : 1.0f;
    vertex.tangent = glm::vec4(tangent, handedness);
  }
}

void Mesh::layoutParts(std::vector<PendingPart> &parts, MeshData &data) {
  // Materials in order of first use, so the layout is deterministic and follows the file
  std::vector<int> materialOrder;
  for (const auto &part : parts)
    if (std::find(materialOrder.begin(), materialOrder.end(), part.materialIndex) == materialOrder.end())
      materialOrder.push_back(part.materialIndex);

  size_t total = 0;
  for (const auto &part : parts)
    total += part.indices.size();
  data.indices.clear();
  data.indices.reserve(total);

  data.submeshes.assign(parts.size(), Submesh{});
  for (int material : materialOrder) {
    for (size_t i = 0; i < parts.size(); ++i) {
      if (parts[i].materialIndex != material)
        continue;
      data.submeshes[i] = {static_cast<uint32_t>(data.indices.size()), static_cast<uint32_t>(parts[i].indices.size()),
                           parts[i].materialIndex, std::move(parts[i].name)};
      data.indices.insert(data.indices.end(), parts[i].indices.begin(), parts[i].indices.end());
    }
  }
}

uint32_t Mesh::baseIndexCount(const MeshData &data) {
  return data.lods.empty() ? static_cast<uint32_t>(data.indices.size()) : data.lods.front().range.start;
}

IndexRange Mesh::partRange(uint32_t part, int level) const {
  if (level <= 0 || m_lods.empty())
    return {m_submeshes[part].indexStart, m_submeshes[part].indexCount};
  return m_lods[std::min(static_cast<size_t>(level), m_lods.size()) - 1].parts[part];
}

IndexRange Mesh::lodRange(int level) const {
  if (level <= 0 || m_lods.empty())
    return {0, m_indexCount};
  return m_lods[std::min(static_cast<size_t>(level), m_lods.size()) - 1].range;
}

float Mesh::lodError(int level) const {
  if (level <= 0 || m_lods.empty())
    return 0.0f;
  return m_lods[std::min(static_cast<size_t>(level), m_lods.size()) - 1].error;
}

namespace {
// Parts smaller than this are not simplified (the levels keep them as they are): there is little to save
constexpr uint32_t kLodMinPartTriangles = 24;
// A level is kept only if it has at most this share of the triangles of the one before
constexpr float kLodMaxShare = 0.75f;
// The most each level's surface may stray from the original, as a share of the mesh's bounding box diagonal: a part
// that cannot be halved within it is simplified as far as it allows, and the level is kept if it saves enough overall
constexpr float kLodErrors[Mesh::kMaxLodLevels] = {0.008f, 0.02f, 0.04f};
// What simplification weighs besides position (the unit is the part's extent): normals and texture coordinates keep
// shading and seams, and a skinned mesh's anchor (below) keeps it from collapsing across distant joints
constexpr float kNormalWeight = 0.5f;
constexpr float kUvWeight = 1.0f;
constexpr float kSkinWeight = 1.0f;
} // namespace

void Mesh::generateLods(MeshData &data) {
  data.lods.clear();
  const uint32_t base = static_cast<uint32_t>(data.indices.size());
  if (data.submeshes.empty() || base / 3 < kLodMinTriangles)
    return;
  const size_t vertexCount = data.vertices.size();

  glm::vec3 low = data.vertices.front().position, high = low;
  for (const Vertex &vertex : data.vertices) {
    low = glm::min(low, vertex.position);
    high = glm::max(high, vertex.position);
  }
  const float diagonal = glm::length(high - low);
  if (!(diagonal > 0.0f))
    return;

  // What simplification weighs besides position, per vertex: the normal and the texture coordinates, then for a skinned
  // mesh the weighted average of its joints' rest positions. Two vertices bound to joints far apart then differ in
  // that, so a limb is not drawn into its neighbor (it does not know the joints' indices or the exact weights: a
  // blend of unrelated joints that averages to the same point is not told apart).
  const bool skinned = data.animation && data.skin.size() == vertexCount;
  const size_t attributeCount = skinned ? 8 : 5;
  std::vector<float> attributes(vertexCount * attributeCount);
  std::vector<glm::vec3> jointOrigins;
  if (skinned) {
    const MeshAnimation &animation = *data.animation;
    const size_t joints = std::min(animation.restJointMatrices.size(), animation.skeleton.inverseBind.size());
    jointOrigins.resize(joints);
    for (size_t j = 0; j < joints; ++j)
      jointOrigins[j] =
          glm::vec3((animation.restJointMatrices[j] * glm::inverse(animation.skeleton.inverseBind[j]))[3]);
  }
  for (size_t i = 0; i < vertexCount; ++i) {
    float *out = &attributes[i * attributeCount];
    const Vertex &vertex = data.vertices[i];
    out[0] = vertex.normal.x;
    out[1] = vertex.normal.y;
    out[2] = vertex.normal.z;
    out[3] = vertex.texCoord.x;
    out[4] = vertex.texCoord.y;
    if (skinned) {
      glm::vec3 anchor(0.0f);
      for (int k = 0; k < 4; ++k) {
        const size_t joint = static_cast<size_t>(data.skin[i].joints[k]);
        if (data.skin[i].weights[k] > 0.0f && joint < jointOrigins.size())
          anchor += jointOrigins[joint] * data.skin[i].weights[k];
      }
      out[5] = anchor.x;
      out[6] = anchor.y;
      out[7] = anchor.z;
    }
  }
  std::vector<float> weights = {kNormalWeight, kNormalWeight, kNormalWeight, kUvWeight, kUvWeight};
  if (skinned)
    weights.insert(weights.end(), {kSkinWeight, kSkinWeight, kSkinWeight});

  // Parts in index-buffer order, so each level's parts are contiguous in the same order and can still be merged
  std::vector<uint32_t> order(data.submeshes.size());
  for (uint32_t i = 0; i < order.size(); ++i)
    order[i] = i;
  std::sort(order.begin(), order.end(),
            [&](uint32_t a, uint32_t b) { return data.submeshes[a].indexStart < data.submeshes[b].indexStart; });

  // Per part: what the level before has, and how far its surface already is from the original
  std::vector<IndexRange> previous(data.submeshes.size());
  for (size_t i = 0; i < previous.size(); ++i)
    previous[i] = {data.submeshes[i].indexStart, data.submeshes[i].indexCount};
  std::vector<float> partError(data.submeshes.size(), 0.0f);
  uint32_t previousTriangles = base / 3;

  std::vector<uint32_t> input, output;
  for (int level = 1; level <= kMaxLodLevels; ++level) {
    MeshLod lod;
    lod.parts.resize(data.submeshes.size());
    std::vector<uint32_t> indices;
    std::vector<float> errors = partError;
    for (uint32_t part : order) {
      const IndexRange from = previous[part];
      input.assign(data.indices.begin() + from.start, data.indices.begin() + from.start + from.count);
      size_t kept = input.size();
      const float budget = kLodErrors[level - 1] * diagonal - partError[part];
      // Cards with a picture cut out of them (leaves) have nothing to simplify: it would only take some away, which
      // shows, in their shadow too
      const int material = data.submeshes[part].materialIndex;
      const bool cutOut = material >= 0 && static_cast<size_t>(material) < data.materials.size() &&
                          data.materials[static_cast<size_t>(material)].alphaMode == AlphaMode::Mask;
      if (from.count / 3 >= kLodMinPartTriangles && budget > 0.0f && !cutOut) {
        output.resize(input.size());
        // The part's border stays where it is, which keeps the parts that touch it from opening cracks between them;
        // the input is a small share of the vertices, and the error limit and result are in model units
        float error = 0.0f;
        const size_t target = std::max<size_t>(3, (input.size() / 2) / 3 * 3);
        const unsigned int options =
            meshopt_SimplifyLockBorder | meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute;
        auto simplify = [&](unsigned int extra) {
          return meshopt_simplifyWithAttributes(output.data(), input.data(), input.size(), &data.vertices[0].position.x,
                                                vertexCount, sizeof(Vertex), attributes.data(),
                                                attributeCount * sizeof(float), weights.data(), attributeCount,
                                                nullptr, target, budget, options | extra, &error);
        };
        kept = simplify(0);
        // Flat-shaded or heavily split meshes (every triangle with its own vertices and normals) are all attribute
        // seams, which the simplifier will not collapse across: let it, the attribute error still counts
        if (kept > input.size() * 9 / 10)
          kept = simplify(meshopt_SimplifyPermissive);
        if (kept < input.size()) {
          errors[part] = partError[part] + error; // errors add up through the levels: an upper bound
          input.swap(output);
        } else {
          kept = input.size(); // nothing could be removed: the part stays as it was
        }
      }
      lod.parts[part] = {static_cast<uint32_t>(indices.size()), static_cast<uint32_t>(kept)}; // moved below
      indices.insert(indices.end(), input.begin(), input.begin() + kept);
    }

    lod.triangles = static_cast<uint32_t>(indices.size() / 3);
    lod.error = *std::max_element(errors.begin(), errors.end());
    if (lod.triangles > static_cast<uint32_t>(previousTriangles * kLodMaxShare))
      break;

    // The level goes after everything so far; its parts were placed from the start of its own indices
    const uint32_t start = static_cast<uint32_t>(data.indices.size());
    for (IndexRange &range : lod.parts)
      range.start += start;
    lod.range = {start, static_cast<uint32_t>(indices.size())};
    data.indices.insert(data.indices.end(), indices.begin(), indices.end());
    previous = lod.parts;
    partError = std::move(errors);
    previousTriangles = lod.triangles;
    data.lods.push_back(std::move(lod));
  }
}

int Mesh::findSubmesh(std::string_view name) const {
  for (size_t i = 0; i < m_submeshes.size(); ++i)
    if (m_submeshes[i].name == name)
      return static_cast<int>(i);
  return -1;
}

Mesh::~Mesh() {
  resetMesh();
}

void Mesh::buildCollisionGeometry(MeshData &data, const std::vector<glm::vec3> &positions) {
  // Welds vertices that share a position, by their exact bits
  struct PositionHash {
    size_t operator()(const glm::vec3 &p) const {
      uint32_t bits[3];
      std::memcpy(bits, &p, sizeof(bits));
      return (static_cast<size_t>(bits[0]) * 73856093u) ^ (static_cast<size_t>(bits[1]) * 19349663u) ^
             (static_cast<size_t>(bits[2]) * 83492791u);
    }
  };
  std::unordered_map<glm::vec3, uint32_t, PositionHash> welded;
  welded.reserve(data.vertices.size());
  std::vector<uint32_t> remap(data.vertices.size());
  data.collisionVertices.clear();
  for (size_t i = 0; i < data.vertices.size(); ++i) {
    auto [it, added] = welded.try_emplace(data.vertices[i].position, static_cast<uint32_t>(data.collisionVertices.size()));
    if (added)
      data.collisionVertices.push_back(data.vertices[i].position);
    remap[i] = it->second;
  }
  data.collisionIndices.clear();
  data.collisionSubmeshes.clear();
  const size_t indexCount = baseIndexCount(data); // the simplified levels are not geometry to hit
  data.collisionIndices.reserve(indexCount);
  data.collisionSubmeshes.reserve(indexCount / 3);
  // Map each triangle's index position to its submesh (submeshes may not be in indexStart order)
  struct SubRange {
    uint32_t start;
    uint32_t end;
    int submesh;
  };
  std::vector<SubRange> ranges;
  ranges.reserve(data.submeshes.size());
  for (size_t s = 0; s < data.submeshes.size(); ++s)
    ranges.push_back({data.submeshes[s].indexStart, data.submeshes[s].indexStart + data.submeshes[s].indexCount,
                      static_cast<int>(s)});
  std::sort(ranges.begin(), ranges.end(), [](const SubRange &x, const SubRange &y) { return x.start < y.start; });
  size_t r = 0;
  for (size_t i = 0; i + 2 < indexCount; i += 3) {
    while (r < ranges.size() && i >= ranges[r].end)
      ++r;
    const int submesh = (r < ranges.size() && i >= ranges[r].start) ? ranges[r].submesh : -1;
    const uint32_t a = remap[data.indices[i]], b = remap[data.indices[i + 1]], c = remap[data.indices[i + 2]];
    if (a != b && b != c && a != c) { // degenerate triangles have no surface to hit
      data.collisionIndices.insert(data.collisionIndices.end(), {a, b, c});
      data.collisionSubmeshes.push_back(submesh);
    }
  }
}

void Mesh::resetMesh() {
  if (m_skinVBO) {
    glDeleteBuffers(1, &m_skinVBO);
    m_skinVBO = 0;
  }
  if (m_lightmapVBO) {
    glDeleteBuffers(1, &m_lightmapVBO);
    m_lightmapVBO = 0;
  }
  m_lightmapUvs.reset();
  m_animation.reset();
  m_lods.clear();
  m_collisionVertices.clear();
  m_collisionIndices.clear();
  m_collisionSubmeshes.clear();
  m_collisionId = 0;
  m_submeshes.clear();
  m_mtlMaterials.clear();
  m_drawOrder.clear();

  if (m_VAO != 0) {
    glDeleteVertexArrays(1, &m_VAO);
    m_VAO = 0;
  }
  if (m_VBO != 0) {
    glDeleteBuffers(1, &m_VBO);
    m_VBO = 0;
  }
  if (m_EBO != 0) {
    glDeleteBuffers(1, &m_EBO);
    m_EBO = 0;
  }
}
