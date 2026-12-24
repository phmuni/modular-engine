#pragma once
// Volumetric fog: the air itself is lit. For each pixel (of a picture half the size) the ray from the camera to what is
// seen there is walked, adding at each step the light that the sun, the point and spot lights and the ambient scatter
// toward the camera, shadows included: shafts of light through windows, cones around lamps. A depth-aware blur then
// brings it to the size of the scene, over which it is blended.
//
// The scene's Skybox says what the air is like (VolumetricFog, in components/skybox.h); how finely it is walked, or
// not at all, is the player's (VolumetricFogQuality).

#include "gpu/owned.h"
#include "rendering/clusteredLights.h"
#include "rendering/resources/shader.h"
#include "rendering/shaderTypes.h"
#include <glm/glm.hpp>
#include <optional>
#include <string_view>

struct VolumetricFog;

enum class VolumetricFogQuality { Off, Low, Medium, High };
const char *volumetricFogQualityName(VolumetricFogQuality quality);
// "off", "low", "medium" or "high" (any case); nothing for another word
std::optional<VolumetricFogQuality> volumetricFogQualityFromName(std::string_view name);

class VolumetricFogRenderer {
public:
  struct View {
    uint64_t pass = 0; // the shaders::FrameData the scene was drawn with, its air included (airOf)
    glm::mat4 projection{1.0f};
    gpu::Texture color;      // the scene's, to blend the fog over
    gpu::Texture depth;      // and its depth
    glm::vec3 ambient{0.0f}; // the light from everywhere
    ClusteredLights::Tiles lamps;
    int frame = 0; // turns the pattern of the steps while the image is gathered over several frames (TAA)
  };
  // `fog` as VolumetricFog::clamped gives it
  void draw(const View &view, const VolumetricFog &fog, VolumetricFogQuality quality);
  static shaders::AirData airOf(const VolumetricFog &fog);
  // Compiles its shaders ahead of the first draw
  void ensureShaders();
  void shutdown() { *this = VolumetricFogRenderer(); }

private:
  // At half the size: the fog (what it adds, and how much of the scene it leaves), blurred from 0 into 1, and how far
  // each pixel is
  gpu::OwnedTexture m_fog[2], m_depth;
  Shader m_march, m_blur;
};
