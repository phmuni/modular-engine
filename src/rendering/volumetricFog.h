#pragma once
// Volumetric fog: the air itself is lit. For each pixel (of a picture half the size) the ray from the camera to what is
// seen there is walked, adding at each step the light that the sun, the point and spot lights and the ambient scatter
// toward the camera, shadows included: shafts of light through windows, cones around lamps. A depth-aware blur then
// brings it to the size of the scene, over which it is blended.
//
// The scene's Skybox says what the air is like (VolumetricFog, in components/skybox.h); how finely it is walked, or
// not at all, is the player's (VolumetricFogQuality).

#include "rendering/resources/shader.h"
#include <functional>
#include <glad/glad.h>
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
    glm::mat4 view, projection; // as the scene was drawn
    glm::vec3 position;
    GLuint depth;            // the scene's, resolved
    int width, height;       // its size
    GLuint sceneFramebuffer; // where to blend the fog: the scene's color, without its depth
    GLuint emptyVao;
    glm::vec3 ambient; // the light from everywhere
    int frame = 0;     // turns the pattern of the steps while the image is gathered over several frames (TAA)
  };
  // `setLights` gives the program the lights and shadows, as the lit shader takes them
  // `fog` as VolumetricFog::clamped gives it
  void draw(const View &view, const VolumetricFog &fog, VolumetricFogQuality quality,
            const std::function<void(const Shader &)> &setLights);
  void ensureShaders(bool logOnDemand = false);
  void reloadShaders();
  bool hasShaders() const { return m_marchShader.has_value(); }
  void shutdown();

private:
  int m_width = 0, m_height = 0; // the half-size picture's
  // The fog (what it adds, and how much of the scene it leaves) and how far each pixel is; blurred from 0 into 1
  GLuint m_fog[2] = {}, m_fogFBO[2] = {};
  GLuint m_depth = 0;
  std::optional<Shader> m_marchShader, m_blurShader;

  void resize(int width, int height);
  void releaseTargets();
};
