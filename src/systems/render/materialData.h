#pragma once
// Materials as the shaders read them (shaders::MaterialData, and the Params of a material's own shader), each written
// once for all the draws of one drawing of the scene.

#include "rendering/shaderTypes.h"
#include <cstdint>
#include <vector>

class Material;
class ResourceSystem;
struct CustomShader;

shaders::MaterialData materialDataOf(const Material &material, const CustomShader *custom, bool gammaCorrect);
// The address of the values it gives its own shader, the file's defaults for those it did not set; 0 for none
uint64_t writeShaderParams(const Material &material, const CustomShader &custom);

class MaterialTable {
public:
  // Before each drawing: a material may have changed, and the frame's memory gone
  void begin(ResourceSystem &resources, bool gammaCorrect);
  struct Place { // in the GPU's memory
    uint64_t material = 0;
    uint64_t params = 0;
  };
  const Place &of(uint32_t handle);

private:
  struct Entry : Place {
    uint64_t drawing = 0; // the one it was written for
  };
  std::vector<Entry> m_entries; // by handle
  ResourceSystem *m_resources = nullptr;
  bool m_gammaCorrect = true;
  uint64_t m_drawing = 0;
};
