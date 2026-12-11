#pragma once
// Makes the mesh and the texture of a FarModel (see components/farModel.h): the models put together, simplified, and
// what their materials look like painted onto one texture. No GL: any thread.

#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>
#include <string>
#include <vector>

struct FarModelSource {
  struct Image {
    int width = 0, height = 0;
    std::vector<glm::u8vec4> pixels; // as GL reads a texture: the first row is v = 0
  };
  struct Material {
    glm::vec4 color{1.0f}; // times the image, as they are stored (not linear)
    int image = -1;
    glm::vec3 emission{0.0f};
    float emissionStrength = 0.0f;
    int emissionImage = -1;
    float roughness = 0.8f, metallic = 0.0f;
    bool cutOut = false; // alpha below the cutoff is a hole
    float cutoff = 0.5f;
    bool doubleSided = false;
  };
  struct Vertex {
    glm::vec3 position, normal;
    glm::vec2 uv;
    uint32_t material = 0;
  };
  // A mesh with its materials, which any number of instances share
  struct Kind {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
  };
  struct Instance {
    size_t kind = 0;
    glm::mat4 place{1.0f}; // in the space of the result
  };
  std::vector<Image> images;
  std::vector<Material> materials;
  std::vector<Kind> kinds;
  std::vector<Instance> instances;
  float detail = 0.1f;
  int textureSize = 1024;
};

struct FarModelResult {
  struct Vertex {
    glm::vec3 position, normal;
    glm::vec2 uv; // v down, as glTF has it
  };
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  int width = 0, height = 0;
  std::vector<glm::u8vec4> color, emission; // the first row is v = 0; emission: empty when nothing glows
  float emissionStrength = 0.0f, roughness = 0.8f, metallic = 0.0f;
  bool cutOut = false, doubleSided = false;

  bool empty() const { return indices.empty(); }
};

FarModelResult makeFarModel(const FarModelSource &source);
// As a .glb, its textures inside
bool writeFarModel(const std::string &file, const FarModelResult &model);
