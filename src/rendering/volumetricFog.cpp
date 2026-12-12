// Volumetric fog (see volumetricFog.h).

#include "rendering/volumetricFog.h"
#include "components/skybox.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <cctype>
#include <string>

const char *volumetricFogQualityName(VolumetricFogQuality quality) {
  switch (quality) {
  case VolumetricFogQuality::Off: return "off";
  case VolumetricFogQuality::Low: return "low";
  case VolumetricFogQuality::High: return "high";
  default: return "medium";
  }
}

std::optional<VolumetricFogQuality> volumetricFogQualityFromName(std::string_view name) {
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  for (const VolumetricFogQuality quality : {VolumetricFogQuality::Off, VolumetricFogQuality::Low,
                                             VolumetricFogQuality::Medium, VolumetricFogQuality::High})
    if (lower == volumetricFogQualityName(quality))
      return quality;
  return std::nullopt;
}

namespace {
GLuint createTarget(GLenum format, GLenum components, int width, int height) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, components, GL_FLOAT, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return texture;
}
} // namespace

void VolumetricFogRenderer::resize(int width, int height) {
  width = std::max(width / 2, 1);
  height = std::max(height / 2, 1);
  if (width == m_width && height == m_height)
    return;
  releaseTargets();
  m_width = width;
  m_height = height;
  m_depth = createTarget(GL_R32F, GL_RED, width, height);
  for (int i = 0; i < 2; ++i) {
    m_fog[i] = createTarget(GL_RGBA16F, GL_RGBA, width, height);
    glGenFramebuffers(1, &m_fogFBO[i]);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fogFBO[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_fog[i], 0);
    if (i == 0) {
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_depth, 0);
      const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
      glDrawBuffers(2, buffers);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      LOG_E("[VolumetricFog] A target is incomplete");
  }
}

void VolumetricFogRenderer::ensureShaders(bool logOnDemand) {
  if (m_marchShader)
    return;
  const std::string vertex = EngineConfig::resolvePath("../assets/shaders/fullscreen.vert");
  // The lit shader, with another main(): it has the lights, their clusters and their shadows
  m_marchShader.emplace(vertex, EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT),
                        "#define VOLUMETRIC_FOG\n#define NO_BAKED\n");
  m_blurShader.emplace(vertex, EngineConfig::resolvePath("../assets/shaders/volumetricFog.frag"));
  if (logOnDemand && m_marchShader->getShaderID())
    LOG_D("[Shaders] compiled on demand: #define VOLUMETRIC_FOG #define NO_BAKED");
}

void VolumetricFogRenderer::reloadShaders() {
  if (!m_marchShader)
    return;
  const std::string vertex = EngineConfig::resolvePath("../assets/shaders/fullscreen.vert");
  Shader rebuilt(vertex, EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT),
                 "#define VOLUMETRIC_FOG\n#define NO_BAKED\n");
  if (rebuilt.getShaderID())
    m_marchShader = std::move(rebuilt);
}

void VolumetricFogRenderer::draw(const View &view, const VolumetricFog &fog, VolumetricFogQuality quality,
                                 const std::function<void(const Shader &)> &setLights) {
  if (quality == VolumetricFogQuality::Off || view.width <= 0 || view.height <= 0)
    return;
  ensureShaders(true);
  if (!m_marchShader->getShaderID() || !m_blurShader->getShaderID())
    return;

  GLint polygonMode[2] = {GL_FILL, GL_FILL};
  glGetIntegerv(GL_POLYGON_MODE, polygonMode);
  const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST), cullFace = glIsEnabled(GL_CULL_FACE),
                  blend = glIsEnabled(GL_BLEND);
  glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  resize(view.width, view.height);
  const glm::vec4 projInfo(1.0f / view.projection[0][0], 1.0f / view.projection[1][1], view.projection[2][2],
                           view.projection[3][2]);
  glBindVertexArray(view.emptyVao);

  glBindFramebuffer(GL_FRAMEBUFFER, m_fogFBO[0]);
  glViewport(0, 0, m_width, m_height);
  const Shader &march = *m_marchShader;
  march.use();
  setLights(march);
  march.setTex("sceneDepth", view.depth, 0);
  march.setVec3("viewPos", view.position);
  march.setVec4("projInfo", projInfo);
  // View space to the world, for directions: the rows of the view's rotation
  march.setMat3("viewToWorld", glm::transpose(glm::mat3(view.view)));
  march.setVec3("airColor", fog.color);
  march.setVec3("airAmbient", view.ambient * fog.ambient);
  march.setVec4("airShape", glm::vec4(fog.density, fog.height, fog.falloff, fog.distance));
  march.setFloat("airForward", fog.anisotropy);
  march.setInt("airSteps", quality == VolumetricFogQuality::Low ? 16 : quality == VolumetricFogQuality::High ? 48 : 28);
  march.setInt("airFrame", view.frame);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  // The steps' pattern averaged out, at half size; then onto the scene: what it adds, over what it leaves of it
  const Shader &blur = *m_blurShader;
  blur.use();
  blur.setTex("fogTexture", m_fog[0], 0);
  blur.setTex("fogDepth", m_depth, 1);
  blur.setTex("sceneDepth", view.depth, 2);
  blur.setVec4("projInfo", projInfo);
  blur.setInt("toScene", 0);
  glBindFramebuffer(GL_FRAMEBUFFER, m_fogFBO[1]);
  glDrawArrays(GL_TRIANGLES, 0, 3);

  blur.setTex("fogTexture", m_fog[1], 0);
  blur.setInt("toScene", 1);
  glBindFramebuffer(GL_FRAMEBUFFER, view.sceneFramebuffer);
  glViewport(0, 0, view.width, view.height);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_SRC_ALPHA);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  glBindVertexArray(0);
  glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));
  if (depthTest)
    glEnable(GL_DEPTH_TEST);
  if (cullFace)
    glEnable(GL_CULL_FACE);
  if (!blend)
    glDisable(GL_BLEND);
}

void VolumetricFogRenderer::releaseTargets() {
  for (int i = 0; i < 2; ++i) {
    if (m_fogFBO[i])
      glDeleteFramebuffers(1, &m_fogFBO[i]);
    if (m_fog[i])
      glDeleteTextures(1, &m_fog[i]);
    m_fog[i] = m_fogFBO[i] = 0;
  }
  if (m_depth)
    glDeleteTextures(1, &m_depth);
  m_depth = 0;
  m_width = m_height = 0;
}

void VolumetricFogRenderer::shutdown() {
  releaseTargets();
  m_marchShader.reset();
  m_blurShader.reset();
}
