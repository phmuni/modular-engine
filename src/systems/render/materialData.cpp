#include "systems/render/materialData.h"
#include "gpu/gpu.h"
#include "rendering/resources/material.h"
#include "systems/render/resourceSystem.h"
#include <cstring>

shaders::MaterialData materialDataOf(const Material &material, const CustomShader *custom, bool gammaCorrect) {
  shaders::MaterialData data;
  data.baseColor = material.getBaseColorFactor();
  if (material.hasDiffuseTexture())
    data.diffuse = material.getDiffuse();
  else
    data.baseColor = glm::vec4(material.getDiffuseColor(), data.baseColor.a);
  const glm::vec3 emission = material.getEmissionColor();
  data.emission = (gammaCorrect ? glm::pow(emission, glm::vec3(2.2f)) : emission) * material.getEmissionStrength();
  data.metallic = material.getMetallic();
  data.roughness = material.getRoughness();
  data.occlusionStrength = material.getOcclusionStrength();
  data.heightScale = material.getHeight() ? material.getHeightScale() : 0.0f;
  data.refraction = material.getRefraction();
  data.normal = material.getNormal();
  data.emissionMap = material.getEmission();
  data.metallicRoughness = material.getMetallicRoughness();
  data.occlusion = material.getOcclusion();
  data.height = material.getHeight();
  data.flags = (data.normal ? shaders::kHasNormalMap : 0) | (material.isDoubleSided() ? shaders::kDoubleSided : 0) |
               (material.isUnlit() ? shaders::kUnlit : 0);
  if (!material.screenReflections() || material.isUnlit() || (custom && !custom->code.screenReflections))
    data.flags |= shaders::kNoScreenReflections;
  return data;
}

uint64_t writeShaderParams(const Material &material, const CustomShader &custom) {
  if (custom.code.paramsBytes == 0)
    return 0;
  const gpu::Slice slice = gpu::allocate(custom.code.paramsBytes);
  if (!slice.data)
    return 0;
  for (const ShaderParamDecl &decl : custom.code.params) {
    const auto found = material.getShaderParams().find(decl.name);
    const ShaderParam *param = found == material.getShaderParams().end() ? nullptr : &found->second;
    uint8_t *place = static_cast<uint8_t *>(slice.data) + decl.offset;
    if (decl.type == ShaderParamType::Texture) {
      const gpu::Texture texture = param ? param->texture : gpu::Texture();
      std::memcpy(place, &texture, sizeof(texture));
    } else {
      const glm::vec4 value = param ? shaderValueAsVec4(param->value) : decl.defaultValue;
      const size_t numbers = static_cast<size_t>(decl.type) - static_cast<size_t>(ShaderParamType::Float) + 1;
      std::memcpy(place, &value, numbers * sizeof(float));
    }
  }
  return slice.address;
}

void MaterialTable::begin(ResourceSystem &resources, bool gammaCorrect) {
  m_resources = &resources;
  m_gammaCorrect = gammaCorrect;
  ++m_drawing;
}

const MaterialTable::Place &MaterialTable::of(uint32_t handle) {
  if (handle >= m_entries.size())
    m_entries.resize(static_cast<size_t>(handle) + 1);
  Entry &entry = m_entries[handle];
  if (entry.drawing != m_drawing) {
    const Material &material = m_resources->getMaterial(handle);
    const CustomShader *custom = m_resources->customShader(material.getSurface());
    entry.material = gpu::allocateValue(materialDataOf(material, custom, m_gammaCorrect));
    entry.params = custom ? writeShaderParams(material, *custom) : 0;
    entry.drawing = m_drawing;
  }
  return entry;
}
