#include "rendering/farModelBaker.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <meshoptimizer.h>
#include <nlohmann/json.hpp>
#include <xatlas.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#ifdef _MSC_VER
#pragma warning(push, 0)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <stb_image/stb_image_write.h>
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

namespace {
using Kind = FarModelSource::Kind;
using Image = FarModelSource::Image;

// Fewer triangles of the same shape. Parts that touch do not share vertices, but the simplifier keeps vertices at one
// place together.
std::vector<uint32_t> simplified(const Kind &kind, float detail) {
  const size_t target =
      std::max<size_t>(static_cast<size_t>(kind.indices.size() / 3 * std::clamp(detail, 0.001f, 1.0f)), 12) * 3;
  if (kind.indices.size() <= target)
    return kind.indices;
  std::vector<uint32_t> result(kind.indices.size());
  const float weights[3] = {0.3f, 0.3f, 0.3f};
  constexpr float kMaxError = 0.08f; // of its size
  size_t count = meshopt_simplifyWithAttributes(
      result.data(), kind.indices.data(), kind.indices.size(), &kind.vertices[0].position.x, kind.vertices.size(),
      sizeof(FarModelSource::Vertex), &kind.vertices[0].normal.x, sizeof(FarModelSource::Vertex), weights, 3, nullptr,
      target, kMaxError, meshopt_SimplifyPermissive | meshopt_SimplifyPrune, nullptr);
  // Leaves and the like, which have no surface to simplify: any triangles of about that shape
  if (count > target * 3) {
    std::vector<uint32_t> loose(kind.indices.size());
    const size_t sloppy =
        meshopt_simplifySloppy(loose.data(), kind.indices.data(), kind.indices.size(), &kind.vertices[0].position.x,
                               kind.vertices.size(), sizeof(FarModelSource::Vertex), target, kMaxError, nullptr);
    if (sloppy >= 3 && sloppy < count) {
      result = std::move(loose);
      count = sloppy;
    }
  }
  result.resize(count);
  return result;
}

// The vertices that are used
Kind compact(const Kind &from, const std::vector<uint32_t> &indices) {
  Kind kind;
  std::vector<uint32_t> at(from.vertices.size(), UINT32_MAX);
  for (uint32_t index : indices) {
    if (at[index] == UINT32_MAX) {
      at[index] = static_cast<uint32_t>(kind.vertices.size());
      kind.vertices.push_back(from.vertices[index]);
    }
    kind.indices.push_back(at[index]);
  }
  return kind;
}

glm::vec4 sample(const Image &image, const glm::vec2 &uv) {
  const auto wrap = [](int value, int size) { return ((value % size) + size) % size; };
  const float x = (uv.x - std::floor(uv.x)) * image.width - 0.5f, y = (uv.y - std::floor(uv.y)) * image.height - 0.5f;
  const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
  const auto texel = [&](int tx, int ty) {
    return glm::vec4(image.pixels[static_cast<size_t>(wrap(ty, image.height)) * image.width + wrap(tx, image.width)]) /
           255.0f;
  };
  return glm::mix(glm::mix(texel(x0, y0), texel(x0 + 1, y0), x - x0),
                  glm::mix(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), x - x0), y - y0);
}

// Colors grow into the texels around them, so filtering at the edges of the pieces takes in nothing else
void fillGaps(std::vector<glm::vec4> &pixels, std::vector<uint8_t> known, int width, int height) {
  glm::vec4 average(0.0f);
  float count = 0.0f;
  for (size_t i = 0; i < pixels.size(); ++i)
    if (known[i]) {
      average += pixels[i];
      count += 1.0f;
    }
  average /= std::max(count, 1.0f);
  for (int pass = 0; pass < 8; ++pass) {
    const std::vector<uint8_t> before = known;
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < width; ++x) {
        const size_t at = static_cast<size_t>(y) * width + x;
        if (before[at])
          continue;
        glm::vec4 sum(0.0f);
        float found = 0.0f;
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height || !before[static_cast<size_t>(ny) * width + nx])
              continue;
            sum += pixels[static_cast<size_t>(ny) * width + nx];
            found += 1.0f;
          }
        if (found > 0.0f) {
          pixels[at] = sum / found;
          known[at] = 1;
        }
      }
  }
  for (size_t i = 0; i < pixels.size(); ++i)
    if (!known[i])
      pixels[i] = average;
}

std::vector<glm::u8vec4> toBytes(const std::vector<glm::vec4> &pixels) {
  std::vector<glm::u8vec4> bytes;
  bytes.reserve(pixels.size());
  for (const glm::vec4 &pixel : pixels)
    bytes.emplace_back(glm::u8vec4(glm::clamp(pixel, 0.0f, 1.0f) * 255.0f + 0.5f));
  return bytes;
}
} // namespace

FarModelResult makeFarModel(const FarModelSource &source) {
  FarModelResult result;
  struct Deleter {
    void operator()(xatlas::Atlas *atlas) const { xatlas::Destroy(atlas); }
  };
  std::unique_ptr<xatlas::Atlas, Deleter> atlas(xatlas::Create());

  // One of each kind goes onto the texture, at the size of its largest instance
  std::vector<float> scales(source.kinds.size(), 0.0f);
  for (const FarModelSource::Instance &instance : source.instances)
    if (instance.kind < scales.size())
      for (int axis = 0; axis < 3; ++axis)
        scales[instance.kind] = std::max(scales[instance.kind], glm::length(glm::vec3(instance.place[axis])));
  struct Piece {
    size_t kind;
    Kind mesh;
  };
  std::vector<Piece> pieces;
  double area = 0.0;
  float sumArea = 0.0f, roughness = 0.0f, metallic = 0.0f;
  for (size_t i = 0; i < source.kinds.size(); ++i) {
    if (!(scales[i] > 0.0f) || source.kinds[i].indices.size() < 3)
      continue;
    Piece piece{i, compact(source.kinds[i], simplified(source.kinds[i], source.detail))};
    std::vector<glm::vec3> scaled, normals;
    for (const auto &vertex : piece.mesh.vertices) {
      scaled.push_back(vertex.position * scales[i]);
      normals.push_back(vertex.normal);
    }
    for (size_t t = 0; t + 2 < piece.mesh.indices.size(); t += 3) {
      const uint32_t *index = &piece.mesh.indices[t];
      const float size =
          0.5f * glm::length(glm::cross(scaled[index[1]] - scaled[index[0]], scaled[index[2]] - scaled[index[0]]));
      const FarModelSource::Material &material = source.materials[piece.mesh.vertices[index[0]].material];
      area += size;
      sumArea += size;
      roughness += material.roughness * size;
      metallic += material.metallic * size;
    }
    xatlas::MeshDecl mesh;
    mesh.vertexCount = static_cast<uint32_t>(scaled.size());
    mesh.vertexPositionData = scaled.data();
    mesh.vertexPositionStride = sizeof(glm::vec3);
    mesh.vertexNormalData = normals.data();
    mesh.vertexNormalStride = sizeof(glm::vec3);
    mesh.indexCount = static_cast<uint32_t>(piece.mesh.indices.size());
    mesh.indexData = piece.mesh.indices.data();
    mesh.indexFormat = xatlas::IndexFormat::UInt32;
    if (piece.mesh.indices.empty() || xatlas::AddMesh(atlas.get(), mesh) != xatlas::AddMeshError::Success)
      continue;
    pieces.push_back(std::move(piece));
  }
  if (pieces.empty() || !(area > 0.0) || !std::isfinite(area))
    return result;
  result.roughness = std::clamp(roughness / sumArea, 0.0f, 1.0f);
  result.metallic = std::clamp(metallic / sumArea, 0.0f, 1.0f);

  const int wanted = std::clamp(source.textureSize, 64, 4096);
  xatlas::PackOptions packing;
  packing.padding = 2;
  packing.texelsPerUnit = static_cast<float>(wanted * std::sqrt(0.6 / area));
  packing.bilinear = true;
  xatlas::Generate(atlas.get(), xatlas::ChartOptions(), packing);
  if (atlas->meshCount != pieces.size() || atlas->width == 0 || atlas->height == 0 || atlas->atlasCount != 1)
    return result;
  const float shrink = static_cast<float>(wanted) / static_cast<float>(std::max(atlas->width, atlas->height));
  result.width = std::clamp(static_cast<int>(std::ceil(atlas->width * shrink)), 4, wanted);
  result.height = std::clamp(static_cast<int>(std::ceil(atlas->height * shrink)), 4, wanted);

  const size_t texels = static_cast<size_t>(result.width) * result.height;
  std::vector<glm::vec4> color(texels, glm::vec4(0.0f)), emission;
  std::vector<uint8_t> known(texels, 0);
  for (const Piece &piece : pieces)
    for (const auto &vertex : piece.mesh.vertices) {
      const FarModelSource::Material &material = source.materials[vertex.material];
      if (material.emission != glm::vec3(0.0f))
        result.emissionStrength = std::max(result.emissionStrength, material.emissionStrength);
    }
  if (result.emissionStrength > 0.0f)
    emission.assign(texels, glm::vec4(0.0f));

  for (size_t p = 0; p < pieces.size(); ++p) {
    const Piece &piece = pieces[p];
    const xatlas::Mesh &mesh = atlas->meshes[p];
    // What it looks like
    for (uint32_t t = 0; t + 2 < mesh.indexCount; t += 3) {
      const xatlas::Vertex *corner[3];
      const FarModelSource::Vertex *from[3];
      glm::vec2 place[3];
      for (int i = 0; i < 3; ++i) {
        corner[i] = &mesh.vertexArray[mesh.indexArray[t + i]];
        from[i] = &piece.mesh.vertices[corner[i]->xref];
        place[i] = glm::vec2(corner[i]->uv[0], corner[i]->uv[1]) * shrink;
      }
      if (corner[0]->atlasIndex < 0)
        continue;
      const FarModelSource::Material &material = source.materials[from[0]->material];
      result.cutOut = result.cutOut || material.cutOut;
      result.doubleSided = result.doubleSided || material.doubleSided;
      const glm::vec2 a = place[1] - place[0], b = place[2] - place[0];
      const float twice = a.x * b.y - a.y * b.x;
      if (std::abs(twice) < 1e-9f)
        continue;
      // With the texels that the triangle only touches
      const glm::vec2 low = glm::floor(glm::min(place[0], glm::min(place[1], place[2])) - 1.0f);
      const glm::vec2 high = glm::ceil(glm::max(place[0], glm::max(place[1], place[2])) + 1.0f);
      for (int y = std::max(static_cast<int>(low.y), 0); y < std::min(static_cast<int>(high.y), result.height); ++y)
        for (int x = std::max(static_cast<int>(low.x), 0); x < std::min(static_cast<int>(high.x), result.width); ++x) {
          constexpr int kAcross = 4;
          glm::vec4 sum(0.0f), glow(0.0f);
          int inside = 0;
          for (int s = 0; s < kAcross * kAcross; ++s) {
            const glm::vec2 point =
                glm::vec2(x, y) + (glm::vec2(s % kAcross, s / kAcross) + 0.5f) / static_cast<float>(kAcross);
            const glm::vec2 d = point - place[0];
            const float v = (d.x * b.y - d.y * b.x) / twice, w = (a.x * d.y - a.y * d.x) / twice;
            if (v < 0.0f || w < 0.0f || v + w > 1.0f)
              continue;
            const glm::vec2 uv = from[0]->uv * (1.0f - v - w) + from[1]->uv * v + from[2]->uv * w;
            glm::vec4 texel = material.color;
            if (material.image >= 0)
              texel *= sample(source.images[static_cast<size_t>(material.image)], uv);
            texel.a = material.cutOut ? (texel.a >= material.cutoff ? 1.0f : 0.0f) : 1.0f;
            sum += texel;
            if (!emission.empty() && material.emission != glm::vec3(0.0f)) {
              glm::vec3 light = material.emission;
              if (material.emissionImage >= 0)
                light *= glm::vec3(sample(source.images[static_cast<size_t>(material.emissionImage)], uv));
              // The strengths are one for all of it, so what is weaker is darker instead
              glow +=
                  glm::vec4(light * std::pow(material.emissionStrength / result.emissionStrength, 1.0f / 2.2f), 1.0f);
            }
            ++inside;
          }
          const size_t at = static_cast<size_t>(y) * result.width + x;
          if (inside == 0)
            continue;
          // A texel that several triangles share: the one that has more of it would be better, but hardly
          if (!known[at] || inside >= kAcross * kAcross / 2) {
            color[at] = sum / static_cast<float>(inside);
            if (!emission.empty())
              emission[at] = glow / static_cast<float>(inside);
            known[at] = 1;
          }
        }
    }
    // Where each one is
    for (const FarModelSource::Instance &instance : source.instances) {
      if (instance.kind != piece.kind)
        continue;
      const glm::mat3 linear(instance.place);
      const float determinant = glm::determinant(linear);
      if (std::abs(determinant) < 1e-12f)
        continue;
      const glm::mat3 normals = glm::transpose(glm::inverse(linear));
      const uint32_t first = static_cast<uint32_t>(result.vertices.size());
      for (uint32_t v = 0; v < mesh.vertexCount; ++v) {
        const FarModelSource::Vertex &from = piece.mesh.vertices[mesh.vertexArray[v].xref];
        glm::vec3 normal = normals * from.normal;
        normal = glm::dot(normal, normal) > 1e-20f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
        result.vertices.push_back({glm::vec3(instance.place * glm::vec4(from.position, 1.0f)), normal,
                                   glm::vec2(mesh.vertexArray[v].uv[0], mesh.vertexArray[v].uv[1]) * shrink /
                                       glm::vec2(result.width, result.height)});
      }
      for (uint32_t i = 0; i + 2 < mesh.indexCount; i += 3) {
        const uint32_t *index = &mesh.indexArray[i];
        if (mesh.vertexArray[index[0]].atlasIndex < 0)
          continue; // no area, so no place on the texture
        const bool mirrored = determinant < 0.0f;
        for (uint32_t which : {index[0], mirrored ? index[2] : index[1], mirrored ? index[1] : index[2]})
          result.indices.push_back(first + which);
      }
    }
  }
  fillGaps(color, known, result.width, result.height);
  result.color = toBytes(color);
  if (!emission.empty()) {
    fillGaps(emission, known, result.width, result.height);
    result.emission = toBytes(emission);
  }
  return result;
}

bool writeFarModel(const std::string &file, const FarModelResult &model) {
  if (model.empty())
    return false;
  using nlohmann::json;
  std::string bytes;
  json views = json::array();
  const auto add = [&](const void *data, size_t size, int target) {
    bytes.resize((bytes.size() + 3) / 4 * 4, '\0');
    json view = {{"buffer", 0}, {"byteOffset", bytes.size()}, {"byteLength", size}};
    if (target)
      view["target"] = target;
    views.push_back(view);
    bytes.append(static_cast<const char *>(data), size);
    return static_cast<int>(views.size()) - 1;
  };
  std::vector<glm::vec3> positions, normals;
  std::vector<glm::vec2> uvs;
  glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
  for (const FarModelResult::Vertex &vertex : model.vertices) {
    positions.push_back(vertex.position);
    normals.push_back(vertex.normal);
    uvs.push_back(vertex.uv);
    low = glm::min(low, vertex.position);
    high = glm::max(high, vertex.position);
  }
  json accessors = json::array();
  const size_t count = positions.size();
  accessors.push_back({{"bufferView", add(positions.data(), count * sizeof(glm::vec3), 34962)},
                       {"componentType", 5126},
                       {"count", count},
                       {"type", "VEC3"},
                       {"min", {low.x, low.y, low.z}},
                       {"max", {high.x, high.y, high.z}}});
  accessors.push_back({{"bufferView", add(normals.data(), count * sizeof(glm::vec3), 34962)},
                       {"componentType", 5126},
                       {"count", count},
                       {"type", "VEC3"}});
  accessors.push_back({{"bufferView", add(uvs.data(), count * sizeof(glm::vec2), 34962)},
                       {"componentType", 5126},
                       {"count", count},
                       {"type", "VEC2"}});
  accessors.push_back({{"bufferView", add(model.indices.data(), model.indices.size() * 4, 34963)},
                       {"componentType", 5125},
                       {"count", model.indices.size()},
                       {"type", "SCALAR"}});

  json images = json::array(), textures = json::array();
  const auto addImage = [&](const std::vector<glm::u8vec4> &pixels, int channels) {
    std::vector<uint8_t> packed;
    packed.reserve(pixels.size() * channels);
    for (const glm::u8vec4 &pixel : pixels)
      for (int i = 0; i < channels; ++i)
        packed.push_back(pixel[i]);
    std::string png;
    stbi_write_png_to_func(
        [](void *to, void *data, int size) { static_cast<std::string *>(to)->append(static_cast<char *>(data), size); },
        &png, model.width, model.height, channels, packed.data(), model.width * channels);
    images.push_back({{"bufferView", add(png.data(), png.size(), 0)}, {"mimeType", "image/png"}});
    textures.push_back({{"source", images.size() - 1}});
    return textures.size() - 1;
  };
  json material = {{"name", "Far"},
                   {"doubleSided", model.doubleSided},
                   {"pbrMetallicRoughness",
                    {{"baseColorTexture", {{"index", addImage(model.color, model.cutOut ? 4 : 3)}}},
                     {"metallicFactor", model.metallic},
                     {"roughnessFactor", model.roughness}}}};
  if (model.cutOut)
    material["alphaMode"] = "MASK";
  json root = {{"asset", {{"version", "2.0"}}},
               {"scene", 0},
               {"scenes", {{{"nodes", {0}}}}},
               {"nodes", {{{"mesh", 0}, {"name", "Far"}}}}};
  if (!model.emission.empty()) {
    material["emissiveFactor"] = {1.0f, 1.0f, 1.0f};
    material["emissiveTexture"] = {{"index", addImage(model.emission, 3)}};
    material["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"] = model.emissionStrength;
    root["extensionsUsed"] = {"KHR_materials_emissive_strength"};
  }
  root["meshes"] = {
      {{"primitives",
        {{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}}, {"indices", 3}, {"material", 0}}}}}};
  root["materials"] = json::array({material});
  root["images"] = images;
  root["textures"] = textures;
  root["accessors"] = accessors;
  root["bufferViews"] = views;
  bytes.resize((bytes.size() + 3) / 4 * 4, '\0');
  root["buffers"] = {{{"byteLength", bytes.size()}}};
  std::string text = root.dump();
  text.resize((text.size() + 3) / 4 * 4, ' ');

  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(file).parent_path(), error);
  std::ofstream out(file, std::ios::binary);
  const auto number = [&](uint32_t value) { out.write(reinterpret_cast<const char *>(&value), 4); };
  number(0x46546C67);
  number(2);
  number(static_cast<uint32_t>(12 + 8 + text.size() + 8 + bytes.size()));
  number(static_cast<uint32_t>(text.size()));
  number(0x4E4F534A);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  number(static_cast<uint32_t>(bytes.size()));
  number(0x004E4942);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  out.flush();
  if (!out)
    LOG_E("[FarModel] Cannot write %s", file.c_str());
  return static_cast<bool>(out);
}
