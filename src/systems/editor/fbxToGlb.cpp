#include "systems/editor/fbxToGlb.h"
#include "rendering/resources/clipSharing.h"

#include <stb_image/stb_image.h>
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations" // its sprintf, in a format not used here
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image/stb_image_write.h>
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <ufbx.h>
#include <unordered_map>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
std::string text(const ufbx_string &s) { return std::string(s.data, s.length); }

std::string lower(std::string value) {
  for (char &c : value)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return value;
}

std::vector<uint8_t> readAll(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

float number(ufbx_real value) { return std::isfinite(value) ? static_cast<float>(value) : 0.0f; }

struct SceneFree {
  void operator()(ufbx_scene *scene) const { ufbx_free_scene(scene); }
};
struct BakeFree {
  void operator()(ufbx_baked_anim *bake) const { ufbx_free_baked_anim(bake); }
};
struct PixelsFree {
  void operator()(stbi_uc *pixels) const { stbi_image_free(pixels); }
};

struct Pixels {
  std::unique_ptr<stbi_uc, PixelsFree> data; // RGBA
  int width = 0, height = 0;
};

constexpr int kFloat = 5126, kUnsigned = 5125, kShort = 5123, kByte = 5121;

struct Vertex {
  float position[3], normal[3], uv[2];
  uint16_t joints[4];
  uint8_t weights[4];
};
static_assert(sizeof(Vertex) == 44, "ufbx_generate_indices compares every byte: no padding");

struct Converter {
  const ufbx_scene &scene;
  fs::path folder; // the file's
  std::string stem;
  FbxConversion &result;
  json root = {{"asset", {{"version", "2.0"}, {"generator", "modular-engine fbx"}}}};
  std::vector<uint8_t> bytes;
  std::unordered_map<const ufbx_node *, int> nodes;
  std::unordered_map<std::string, int> images; // by what they are: a texture two materials use is written once
  std::unordered_map<const ufbx_material *, int> materials;
  std::vector<std::unique_ptr<ufbx_baked_anim, BakeFree>> bakes; // of each animation, null when it cannot be read
  // By ufbx_node::typed_id: where a node rests, and the scale taken out of it and of what is above it
  std::vector<ufbx_transform> rests;
  std::vector<double> scales;
  std::vector<bool> bound; // rests where its skin was bound, not where the file left it

  void bakeAnimations() {
    for (const ufbx_anim_stack *stack : scene.anim_stacks) {
      ufbx_bake_opts options = {};
      options.trim_start_time = true;
      options.resample_rate = 30.0;
      options.key_reduction_enabled = true;
      options.key_reduction_rotation = true;
      ufbx_error error;
      bakes.emplace_back(ufbx_bake_anim(&scene, stack->anim, &options, &error));
      if (!bakes.back())
        result.warnings.push_back(stem + ".fbx: the animation " + text(stack->name) + " cannot be read");
    }
  }

  static bool uniform(const ufbx_vec3 &scale) {
    const double close = 1e-3 * std::fabs(scale.x);
    return scale.x > 1e-9 && std::fabs(scale.y - scale.x) <= close && std::fabs(scale.z - scale.x) <= close;
  }

  void findRests() {
    const size_t count = scene.nodes.count;
    rests.resize(count);
    scales.assign(count, 1.0);
    bound.assign(count, false);
    for (size_t i = 0; i < count; ++i)
      rests[i] = scene.nodes.data[i]->local_transform;
    // The file has each bone where it was when it was written, any pose of any animation. A skeleton rests where its
    // skin was bound to it: where the skinned mesh is the mesh as it was modelled.
    std::vector<ufbx_matrix> places(count);
    for (const ufbx_mesh *mesh : scene.meshes)
      for (const ufbx_skin_deformer *deformer : mesh->skin_deformers)
        for (const ufbx_skin_cluster *cluster : deformer->clusters) {
          const ufbx_node *bone = cluster->bone_node;
          if (!bone || mesh->instances.count == 0 || bound[bone->typed_id] ||
              std::fabs(ufbx_matrix_determinant(&cluster->geometry_to_bone)) < 1e-18)
            continue;
          const ufbx_matrix back = ufbx_matrix_invert(&cluster->geometry_to_bone);
          places[bone->typed_id] = ufbx_matrix_mul(&mesh->instances.data[0]->geometry_to_world, &back);
          bound[bone->typed_id] = true;
        }
    for (const ufbx_node *node : scene.nodes) { // parents before children
      const size_t i = node->typed_id;
      const ufbx_matrix above = node->parent ? places[node->parent->typed_id] : ufbx_identity_matrix;
      if (bound[i] && std::fabs(ufbx_matrix_determinant(&above)) > 1e-18) {
        const ufbx_matrix inverse = ufbx_matrix_invert(&above), local = ufbx_matrix_mul(&inverse, &places[i]);
        rests[i] = ufbx_matrix_to_transform(&local);
      } else {
        const ufbx_matrix local = ufbx_transform_to_matrix(&rests[i]);
        places[i] = ufbx_matrix_mul(&above, &local);
      }
    }

    // Scales of 100 or 0.01 left on a skeleton (Blender puts one on every armature) would reach what is hung from its
    // bones: taken into the places and the vertices, when they are the same along every axis and stand still
    bool any = false;
    for (const ufbx_node *node : scene.nodes) {
      const size_t i = node->typed_id;
      if (!uniform(rests[i].scale) || !uniform(node->local_transform.scale) ||
          std::fabs(rests[i].scale.x - node->local_transform.scale.x) > 1e-3 * rests[i].scale.x)
        return;
      any = any || std::fabs(rests[i].scale.x - 1.0) > 1e-4;
      if (node->mesh && node->mesh->skin_deformers.count == 0 && node->mesh->instances.count > 1)
        return; // drawn in several places, perhaps in several sizes
    }
    for (const auto &bake : bakes)
      if (bake)
        for (const ufbx_baked_node &node : bake->nodes)
          for (const ufbx_baked_vec3 &key : node.scale_keys)
            if (!uniform(key.value) || std::fabs(key.value.x - rests[node.typed_id].scale.x) > 1e-3 * rests[node.typed_id].scale.x)
              return;
    if (!any)
      return;
    for (const ufbx_node *node : scene.nodes) {
      const size_t i = node->typed_id;
      const double above = node->parent ? scales[node->parent->typed_id] : 1.0;
      scales[i] = above * rests[i].scale.x;
      for (ufbx_real &v : rests[i].translation.v)
        v *= above;
      rests[i].scale = {1.0, 1.0, 1.0};
    }
    unscaled = true;
  }
  bool unscaled = false;

  // A new array of bytes in the buffer, aligned for any component
  int view(const void *data, size_t size, int target = 0) {
    bytes.resize((bytes.size() + 3) / 4 * 4);
    json made = {{"buffer", 0}, {"byteOffset", bytes.size()}, {"byteLength", size}};
    if (target)
      made["target"] = target;
    const auto *from = static_cast<const uint8_t *>(data);
    bytes.insert(bytes.end(), from, from + size);
    root["bufferViews"].push_back(std::move(made));
    return static_cast<int>(root["bufferViews"].size()) - 1;
  }

  template <typename T>
  int accessor(const std::vector<T> &values, int components, int component, const char *type, int target = 0,
               bool bounds = false, bool normalized = false) {
    json made = {{"bufferView", view(values.data(), values.size() * sizeof(T), target)},
                 {"componentType", component},
                 {"count", values.size() / static_cast<size_t>(components)},
                 {"type", type}};
    if (normalized)
      made["normalized"] = true;
    if (bounds) {
      std::vector<T> low(values.begin(), values.begin() + components), high = low;
      for (size_t i = 0; i < values.size(); ++i) {
        T &a = low[i % static_cast<size_t>(components)], &b = high[i % static_cast<size_t>(components)];
        a = std::min(a, values[i]);
        b = std::max(b, values[i]);
      }
      made["min"] = low;
      made["max"] = high;
    }
    root["accessors"].push_back(std::move(made));
    return static_cast<int>(root["accessors"].size()) - 1;
  }

  // --- Textures ---------------------------------------------------------------------------------------------------
  std::vector<uint8_t> textureFile(const ufbx_texture &texture) {
    if (texture.content.size > 0) {
      const auto *data = static_cast<const uint8_t *>(texture.content.data);
      return std::vector<uint8_t>(data, data + texture.content.size);
    }
    // Paths in the file are of the computer that wrote it: only names, looked for around the file
    std::string named = text(texture.relative_filename.length ? texture.relative_filename : texture.filename);
    std::replace(named.begin(), named.end(), '\\', '/');
    const fs::path relative = fs::u8path(named).lexically_normal(), name = relative.filename();
    if (name.empty())
      return {};
    std::vector<fs::path> places = {folder / name, folder / "textures" / name, folder / "Textures" / name,
                                    folder / fs::u8path(stem + ".fbm") / name};
    if (!relative.has_root_path() && *relative.begin() != "..")
      places.insert(places.begin(), folder / relative);
    std::error_code ec;
    for (const fs::path &place : places)
      if (fs::is_regular_file(place, ec))
        return readAll(place);
    result.warnings.push_back(stem + ".fbx names the texture " + name.u8string() + ", which is not beside it");
    return {};
  }

  // The texture that a map reads, through layers and shaders to the file
  static const ufbx_texture *fileOf(const ufbx_material_map &map) {
    const ufbx_texture *texture = map.texture_enabled ? map.texture : nullptr;
    if (texture && texture->type != UFBX_TEXTURE_FILE && texture->file_textures.count > 0)
      texture = texture->file_textures.data[0];
    return texture;
  }

  static Pixels decode(const std::vector<uint8_t> &file) {
    Pixels pixels;
    int channels = 0;
    stbi_set_flip_vertically_on_load_thread(0); // the engine's own loaders leave it on
    if (!file.empty())
      pixels.data.reset(stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &pixels.width, &pixels.height,
                                              &channels, 4));
    return pixels;
  }

  static std::vector<uint8_t> png(const uint8_t *rgba, int width, int height) {
    std::vector<uint8_t> out;
    stbi_write_png_to_func(
        [](void *to, void *data, int size) {
          auto &file = *static_cast<std::vector<uint8_t> *>(to);
          file.insert(file.end(), static_cast<uint8_t *>(data), static_cast<uint8_t *>(data) + size);
        },
        &out, width, height, 4, rgba, width * 4);
    return out;
  }

  int addImage(const std::string &key, const std::string &name, const std::vector<uint8_t> &file, const char *mime) {
    const int image = root.contains("images") ? static_cast<int>(root["images"].size()) : 0;
    root["images"].push_back({{"name", name}, {"mimeType", mime}, {"bufferView", view(file.data(), file.size())}});
    root["textures"].push_back({{"source", image}, {"sampler", 0}});
    root["samplers"] = {{{"magFilter", 9729}, {"minFilter", 9987}, {"wrapS", 10497}, {"wrapT", 10497}}};
    ++result.textures;
    return images[key] = image; // as many textures as images: one index is the other's
  }

  int texture(const ufbx_texture *source) {
    if (!source)
      return -1;
    const std::string key = std::to_string(source->has_file ? source->file_index + 1 : 0) + "/" +
                            (source->has_file ? "" : std::to_string(source->element_id));
    if (const auto known = images.find(key); known != images.end())
      return known->second;
    std::vector<uint8_t> file = textureFile(*source);
    if (file.empty())
      return images[key] = -1;
    const bool isPng = file.size() > 8 && std::memcmp(file.data(), "\x89PNG", 4) == 0;
    const bool isJpeg = file.size() > 3 && file[0] == 0xFF && file[1] == 0xD8 && file[2] == 0xFF;
    std::string named = text(source->relative_filename.length ? source->relative_filename : source->filename);
    std::replace(named.begin(), named.end(), '\\', '/');
    const std::string name = fs::u8path(named).stem().u8string();
    if (!isPng && !isJpeg) { // the two that glTF allows
      const Pixels pixels = decode(file);
      if (!pixels.data) {
        result.warnings.push_back(stem + ".fbx: the texture " + name + " is of a kind that cannot be read");
        return images[key] = -1;
      }
      file = png(pixels.data.get(), pixels.width, pixels.height);
    }
    return addImage(key, name, file, isJpeg ? "image/jpeg" : "image/png");
  }

  // glTF keeps roughness in green and metallic in blue of one image; FBX, each in its own
  int metallicRoughness(const ufbx_texture *metallic, const ufbx_texture *roughness) {
    if (!metallic && !roughness)
      return -1;
    const std::string key = "mr " + std::to_string(metallic ? metallic->element_id + 1 : 0) + " " +
                            std::to_string(roughness ? roughness->element_id + 1 : 0);
    if (const auto known = images.find(key); known != images.end())
      return known->second;
    const Pixels m = metallic ? decode(textureFile(*metallic)) : Pixels(), r = roughness ? decode(textureFile(*roughness)) : Pixels();
    if (!m.data && !r.data)
      return images[key] = -1;
    const int width = std::max(m.width, r.width), height = std::max(m.height, r.height);
    std::vector<uint8_t> packed(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 255);
    const auto at = [&](const Pixels &from, int x, int y) -> uint8_t {
      if (!from.data)
        return 255;
      const size_t px = static_cast<size_t>(x) * static_cast<size_t>(from.width) / static_cast<size_t>(width);
      const size_t py = static_cast<size_t>(y) * static_cast<size_t>(from.height) / static_cast<size_t>(height);
      return from.data.get()[(py * static_cast<size_t>(from.width) + px) * 4];
    };
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < width; ++x) {
        uint8_t *pixel = &packed[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4];
        pixel[1] = at(r, x, y);
        pixel[2] = at(m, x, y);
      }
    return addImage(key, "metallicRoughness", png(packed.data(), width, height), "image/png");
  }

  // --- Materials --------------------------------------------------------------------------------------------------
  int material(const ufbx_material *source) {
    if (!source)
      return -1;
    if (const auto known = materials.find(source); known != materials.end())
      return known->second;
    const ufbx_material_pbr_maps &pbr = source->pbr;
    const auto unit = [](ufbx_real value) { return std::clamp(number(value), 0.0f, 1.0f); };
    const auto factor = [&](const ufbx_material_map &map, float without) { return map.has_value ? unit(map.value_real) : without; };
    json made = {{"name", text(source->name)}};
    json &surface = made["pbrMetallicRoughness"];
    const int color = texture(fileOf(pbr.base_color));
    const float strength = factor(pbr.base_factor, 1.0f);
    const ufbx_vec4 &base = pbr.base_color.value_vec4;
    float alpha = factor(pbr.opacity, 1.0f);
    if (color >= 0) {
      surface["baseColorTexture"] = {{"index", color}}; // it takes the place of the color, in every program that writes FBX
      surface["baseColorFactor"] = {1.0f, 1.0f, 1.0f, alpha};
    } else if (pbr.base_color.has_value) {
      surface["baseColorFactor"] = {unit(base.x) * strength, unit(base.y) * strength, unit(base.z) * strength, alpha};
    } else {
      surface["baseColorFactor"] = {1.0f, 1.0f, 1.0f, alpha};
    }
    const int packed = metallicRoughness(fileOf(pbr.metalness), fileOf(pbr.roughness));
    if (packed >= 0)
      surface["metallicRoughnessTexture"] = {{"index", packed}};
    surface["metallicFactor"] = packed >= 0 && fileOf(pbr.metalness) ? 1.0f : factor(pbr.metalness, 0.0f);
    surface["roughnessFactor"] = packed >= 0 && fileOf(pbr.roughness) ? 1.0f : factor(pbr.roughness, 0.8f);
    if (const int normal = texture(fileOf(pbr.normal_map)); normal >= 0)
      made["normalTexture"] = {{"index", normal}};
    if (const int occlusion = texture(fileOf(pbr.ambient_occlusion)); occlusion >= 0)
      made["occlusionTexture"] = {{"index", occlusion}};
    const int glow = texture(fileOf(pbr.emission_color));
    const float glows = std::max(number(pbr.emission_factor.has_value ? pbr.emission_factor.value_real : 1.0), 0.0f);
    if (glow >= 0) {
      made["emissiveTexture"] = {{"index", glow}};
      made["emissiveFactor"] = {std::min(glows, 1.0f), std::min(glows, 1.0f), std::min(glows, 1.0f)};
    } else if (pbr.emission_color.has_value) {
      const ufbx_vec4 &e = pbr.emission_color.value_vec4;
      made["emissiveFactor"] = {std::min(unit(e.x) * glows, 1.0f), std::min(unit(e.y) * glows, 1.0f), std::min(unit(e.z) * glows, 1.0f)};
    }
    if (fileOf(pbr.opacity))
      made["alphaMode"] = "MASK"; // leaves, hair: the image's alpha cuts them out
    else if (alpha < 0.999f)
      made["alphaMode"] = "BLEND";
    if (source->features.double_sided.enabled)
      made["doubleSided"] = true;
    root["materials"].push_back(std::move(made));
    ++result.materials;
    return materials[source] = static_cast<int>(root["materials"].size()) - 1;
  }

  // --- Nodes, meshes and skins ------------------------------------------------------------------------------------
  void addNodes() {
    for (const ufbx_node *node : scene.nodes) {
      if (node->is_root)
        continue;
      nodes.emplace(node, static_cast<int>(nodes.size()));
    }
    std::vector<int> top;
    for (const ufbx_node *node : scene.nodes) {
      if (node->is_root)
        continue;
      json made = {{"name", text(node->name)}};
      const ufbx_transform &t = rests[node->typed_id];
      made["translation"] = {number(t.translation.x), number(t.translation.y), number(t.translation.z)};
      const ufbx_quat q = ufbx_quat_normalize(t.rotation);
      made["rotation"] = {number(q.x), number(q.y), number(q.z), number(q.w)};
      made["scale"] = {number(t.scale.x), number(t.scale.y), number(t.scale.z)};
      for (const ufbx_node *child : node->children)
        made["children"].push_back(nodes.at(child));
      if (!node->parent || node->parent->is_root)
        top.push_back(nodes.at(node));
      root["nodes"].push_back(std::move(made));
    }
    root["scenes"] = {{{"nodes", top}}};
    root["scene"] = 0;
  }

  int skin(const ufbx_skin_deformer &deformer) {
    std::vector<int> joints;
    std::vector<float> binds;
    for (const ufbx_skin_cluster *cluster : deformer.clusters) {
      joints.push_back(cluster->bone_node ? nodes.at(cluster->bone_node) : 0);
      const ufbx_matrix &m = cluster->geometry_to_bone;
      const double larger = cluster->bone_node ? scales[cluster->bone_node->typed_id] : 1.0;
      for (int c = 0; c < 4; ++c) {
        for (int k = 0; k < 3; ++k)
          binds.push_back(number(m.cols[c].v[k] * larger));
        binds.push_back(c == 3 ? 1.0f : 0.0f);
      }
    }
    result.joints += static_cast<int>(joints.size());
    root["skins"].push_back({{"joints", joints}, {"inverseBindMatrices", accessor(binds, 16, kFloat, "MAT4")}});
    return static_cast<int>(root["skins"].size()) - 1;
  }

  // The four strongest bones of a vertex, their weights adding to 255
  static void weigh(const ufbx_skin_deformer &deformer, uint32_t at, Vertex &vertex) {
    if (at >= deformer.vertices.count)
      return;
    const ufbx_skin_vertex &skinned = deformer.vertices.data[at];
    const uint32_t count = std::min<uint32_t>(skinned.num_weights, 4);
    float weights[4] = {}, sum = 0.0f;
    for (uint32_t k = 0; k < count; ++k) {
      const ufbx_skin_weight &weight = deformer.weights.data[skinned.weight_begin + k]; // the strongest first
      weights[k] = std::max(number(weight.weight), 0.0f);
      vertex.joints[k] = static_cast<uint16_t>(weight.cluster_index);
      sum += weights[k];
    }
    int left = 255;
    for (uint32_t k = 0; k < count && sum > 0.0f; ++k) {
      const int part = std::min(static_cast<int>(std::lround(weights[k] / sum * 255.0f)), left);
      vertex.weights[k] = static_cast<uint8_t>(part);
      left -= part;
    }
    vertex.weights[0] = static_cast<uint8_t>(vertex.weights[0] + left);
    for (int k = 0; k < 4; ++k)
      if (vertex.weights[k] == 0)
        vertex.joints[k] = 0;
  }

  void addMeshes() {
    bool shapes = false;
    for (const ufbx_mesh *mesh : scene.meshes) {
      if (mesh->instances.count == 0 || mesh->num_triangles == 0)
        continue;
      shapes = shapes || mesh->blend_deformers.count > 0;
      const ufbx_skin_deformer *deformer = mesh->skin_deformers.count > 0 ? mesh->skin_deformers.data[0] : nullptr;
      if (deformer && (deformer->clusters.count == 0 || deformer->clusters.count > 65535))
        deformer = nullptr;
      const double larger = deformer ? 1.0 : scales[mesh->instances.data[0]->typed_id];
      json primitives = json::array();
      std::vector<uint32_t> corners(mesh->max_face_triangles * 3);
      for (const ufbx_mesh_part &part : mesh->material_parts) {
        std::vector<Vertex> vertices;
        vertices.reserve(part.num_triangles * 3);
        for (const uint32_t face : part.face_indices) {
          const uint32_t triangles = ufbx_triangulate_face(corners.data(), corners.size(), mesh, mesh->faces.data[face]);
          for (uint32_t c = 0; c < triangles * 3; ++c) {
            const uint32_t corner = corners[c];
            Vertex vertex;
            std::memset(&vertex, 0, sizeof(vertex));
            const ufbx_vec3 p = ufbx_get_vertex_vec3(&mesh->vertex_position, corner);
            ufbx_vec3 n{};
            if (mesh->vertex_normal.exists)
              n = ufbx_vec3_normalize(ufbx_get_vertex_vec3(&mesh->vertex_normal, corner));
            for (int k = 0; k < 3; ++k) {
              vertex.position[k] = number(p.v[k] * larger) + 0.0f; // no -0, which would be another vertex
              vertex.normal[k] = number(n.v[k]) + 0.0f;
            }
            if (mesh->vertex_uv.exists) {
              const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, corner);
              vertex.uv[0] = number(uv.x);
              vertex.uv[1] = 1.0f - number(uv.y); // from the bottom, against from the top
            }
            if (deformer)
              weigh(*deformer, mesh->vertex_indices.data[corner], vertex);
            vertices.push_back(vertex);
          }
        }
        if (vertices.empty())
          continue;
        std::vector<uint32_t> indices(vertices.size());
        ufbx_vertex_stream stream = {vertices.data(), vertices.size(), sizeof(Vertex)};
        ufbx_error error;
        const size_t count = ufbx_generate_indices(&stream, 1, indices.data(), indices.size(), nullptr, &error);
        if (count == 0)
          continue;
        std::vector<float> positions, normals, uvs;
        std::vector<uint16_t> joints;
        std::vector<uint8_t> weights;
        for (size_t v = 0; v < count; ++v) {
          const Vertex &vertex = vertices[v];
          positions.insert(positions.end(), vertex.position, vertex.position + 3);
          normals.insert(normals.end(), vertex.normal, vertex.normal + 3);
          uvs.insert(uvs.end(), vertex.uv, vertex.uv + 2);
          joints.insert(joints.end(), vertex.joints, vertex.joints + 4);
          weights.insert(weights.end(), vertex.weights, vertex.weights + 4);
        }
        constexpr int kVertices = 34962, kIndices = 34963;
        json attributes = {{"POSITION", accessor(positions, 3, kFloat, "VEC3", kVertices, true)}};
        if (mesh->vertex_normal.exists)
          attributes["NORMAL"] = accessor(normals, 3, kFloat, "VEC3", kVertices);
        if (mesh->vertex_uv.exists)
          attributes["TEXCOORD_0"] = accessor(uvs, 2, kFloat, "VEC2", kVertices);
        if (deformer) {
          attributes["JOINTS_0"] = accessor(joints, 4, kShort, "VEC4", kVertices);
          attributes["WEIGHTS_0"] = accessor(weights, 4, kByte, "VEC4", kVertices, false, true);
        }
        json primitive = {{"attributes", attributes}, {"indices", accessor(indices, 1, kUnsigned, "SCALAR", kIndices)}};
        const int used = part.index < mesh->materials.count ? material(mesh->materials.data[part.index]) : -1;
        if (used >= 0)
          primitive["material"] = used;
        primitives.push_back(std::move(primitive));
      }
      if (primitives.empty())
        continue;
      const int skinned = deformer ? skin(*deformer) : -1;
      root["meshes"].push_back({{"name", text(mesh->name.length ? mesh->name : mesh->instances.data[0]->name)}, {"primitives", primitives}});
      const int made = static_cast<int>(root["meshes"].size()) - 1;
      ++result.meshes;
      for (const ufbx_node *instance : mesh->instances) {
        json &node = root["nodes"][static_cast<size_t>(nodes.at(instance))];
        node["mesh"] = made;
        if (skinned >= 0)
          node["skin"] = skinned;
      }
    }
    if (shapes)
      result.warnings.push_back(stem + ".fbx has blend shapes, which were left out");
  }

  // --- Animations -------------------------------------------------------------------------------------------------
  template <typename Keys> static bool sameTimes(const Keys &keys, const std::vector<float> &times) {
    if (keys.count != times.size())
      return false;
    for (size_t k = 0; k < keys.count; ++k)
      if (static_cast<float>(keys.data[k].time) != times[k])
        return false;
    return true;
  }

  // Blender calls an animation "<object>|<action>": the action, unless another object has one of that name
  std::vector<std::string> clipNames() const {
    std::vector<std::string> full, names;
    for (const ufbx_anim_stack *stack : scene.anim_stacks) {
      full.push_back(text(stack->name));
      std::string name = full.back();
      if (const size_t bar = name.find('|'); bar != std::string::npos && bar + 1 < name.size())
        for (const ufbx_node *node : scene.nodes)
          if (text(node->name) == full.back().substr(0, bar))
            name = full.back().substr(bar + 1);
      names.push_back(name);
    }
    std::vector<std::string> result = names;
    for (size_t i = 0; i < names.size(); ++i)
      if (std::count(names.begin(), names.end(), names[i]) > 1)
        result[i] = full[i];
    return result;
  }

  void addAnimations() {
    const size_t stacks = scene.anim_stacks.count;
    const std::vector<std::string> named = clipNames();
    for (size_t s = 0; s < stacks; ++s) {
      const ufbx_baked_anim *bake = bakes[s].get();
      std::string name = named[s];
      if (!bake)
        continue;
      if (stacks == 1 && ClipSharing::saysNothing(name))
        name = stem;
      json samplers = json::array(), channels = json::array();
      std::vector<std::pair<std::vector<float>, int>> clocks; // key times many channels share
      const auto channel = [&](const auto &keys, uint32_t typed, const char *path, int components, auto &&value) {
        if (keys.count == 0)
          return;
        std::vector<float> values;
        for (size_t k = 0; k < keys.count; ++k)
          for (int c = 0; c < components; ++c)
            values.push_back(value(keys.data[k].value, c));
        int clock = -1;
        for (const auto &[times, made] : clocks)
          if (sameTimes(keys, times))
            clock = made;
        if (clock < 0) {
          std::vector<float> times;
          for (size_t k = 0; k < keys.count; ++k)
            times.push_back(static_cast<float>(keys.data[k].time));
          clock = accessor(times, 1, kFloat, "SCALAR", 0, true);
          clocks.emplace_back(std::move(times), clock);
        }
        samplers.push_back({{"input", clock}, {"output", accessor(values, components, kFloat, components == 4 ? "VEC4" : "VEC3")}});
        channels.push_back({{"sampler", samplers.size() - 1},
                            {"target", {{"node", nodes.at(scene.nodes.data[typed])}, {"path", path}}}});
      };
      const auto vector = [](const ufbx_vec3 &v, int c) { return number(v.v[c]); };
      std::vector<bool> moved(scene.nodes.count, false);
      const auto turn = [](const ufbx_quat &q, int c) { return number(q.v[c]); };
      for (const ufbx_baked_node &node : bake->nodes) {
        if (scene.nodes.data[node.typed_id]->is_root)
          continue;
        const ufbx_node *above = scene.nodes.data[node.typed_id]->parent;
        const double larger = above ? scales[above->typed_id] : 1.0;
        moved[node.typed_id] = true;
        channel(node.translation_keys, node.typed_id, "translation", 3,
                [larger](const ufbx_vec3 &v, int c) { return number(v.v[c] * larger); });
        channel(node.rotation_keys, node.typed_id, "rotation", 4, turn);
        // A scale of one all along, which is every bone's: nothing to say
        const ufbx_vec3 &scale = rests[node.typed_id].scale;
        const bool still = node.constant_scale && node.scale_keys.count > 0 &&
                           std::fabs(node.scale_keys.data[0].value.x - scale.x) < 1e-6 &&
                           std::fabs(node.scale_keys.data[0].value.y - scale.y) < 1e-6 &&
                           std::fabs(node.scale_keys.data[0].value.z - scale.z) < 1e-6;
        if (!still && !unscaled)
          channel(node.scale_keys, node.typed_id, "scale", 3, vector);
      }
      // A bone the animation does not name stays where the file has it, which is no longer where it rests
      for (const ufbx_node *node : scene.nodes) {
        if (!bound[node->typed_id] || moved[node->typed_id] || node->is_root)
          continue;
        const double larger = node->parent ? scales[node->parent->typed_id] : 1.0;
        ufbx_baked_vec3 place = {0.0, node->local_transform.translation, {}};
        ufbx_baked_quat turned = {0.0, node->local_transform.rotation, {}};
        channel(ufbx_baked_vec3_list{&place, 1}, node->typed_id, "translation", 3,
                [larger](const ufbx_vec3 &v, int c) { return number(v.v[c] * larger); });
        channel(ufbx_baked_quat_list{&turned, 1}, node->typed_id, "rotation", 4, turn);
      }
      if (channels.empty())
        continue;
      root["animations"].push_back({{"name", name}, {"samplers", samplers}, {"channels", channels}});
      ++result.clips;
    }
  }

  bool write(const fs::path &to) {
    bytes.resize((bytes.size() + 3) / 4 * 4);
    root["buffers"] = {{{"byteLength", bytes.size()}}};
    std::string head = root.dump(-1, ' ', false, json::error_handler_t::replace);
    head.resize((head.size() + 3) / 4 * 4, ' ');
    if (12 + 8 + head.size() + 8 + bytes.size() > UINT32_MAX) {
      result.error = "it is too large for a .glb (4 GB)";
      return false;
    }
    std::ofstream out(to, std::ios::binary);
    const auto put = [&](size_t value) {
      const auto word = static_cast<uint32_t>(value);
      out.write(reinterpret_cast<const char *>(&word), 4);
    };
    put(0x46546C67);
    put(2);
    put(12 + 8 + head.size() + 8 + bytes.size());
    put(head.size());
    put(0x4E4F534A);
    out.write(head.data(), static_cast<std::streamsize>(head.size()));
    put(bytes.size());
    put(0x004E4942);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out)
      result.error = "cannot write " + to.u8string();
    return static_cast<bool>(out);
  }
};
} // namespace

FbxConversion fbxToGlb(const fs::path &from, const fs::path &to) {
  FbxConversion result;
  const std::vector<uint8_t> file = readAll(from);
  if (file.empty()) {
    result.error = "it cannot be read";
    return result;
  }
  ufbx_load_opts options = {};
  options.target_axes = ufbx_axes_right_handed_y_up;
  options.target_unit_meters = 1.0f;
  // Into the vertices and places themselves, not as a scale or a turn on a node above them
  options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
  options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
  options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
  options.generate_missing_normals = true;
  options.clean_skin_weights = true;
  ufbx_error error;
  const std::unique_ptr<ufbx_scene, SceneFree> scene(ufbx_load_memory(file.data(), file.size(), &options, &error));
  if (!scene) {
    result.error = text(error.description);
    if (error.info_length > 0)
      result.error += " (" + std::string(error.info, error.info_length) + ")";
    return result;
  }
  Converter converter{*scene, from.parent_path(), from.stem().u8string(), result};
  converter.bakeAnimations();
  converter.findRests();
  converter.addNodes();
  converter.addMeshes();
  converter.addAnimations();
  if (result.meshes == 0 && result.clips == 0) {
    result.error = "it has no mesh and no animation";
    return result;
  }
  converter.write(to);
  return result;
}
