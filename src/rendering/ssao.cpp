// The AO pass and its depth-aware blur (see ssao.h).

#include "rendering/ssao.h"

#include "rendering/fullscreen.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

int ssaoSampleCount(SsaoQuality quality) {
  switch (quality) {
  case SsaoQuality::Low:
    return 8;
  case SsaoQuality::High:
    return 32;
  default:
    return 16;
  }
}

const char *ssaoQualityName(SsaoQuality quality) {
  switch (quality) {
  case SsaoQuality::Low:
    return "low";
  case SsaoQuality::High:
    return "high";
  default:
    return "medium";
  }
}

namespace {
std::string lowerCase(std::string_view name) {
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  return lower;
}
} // namespace

const char *aoMethodName(AoMethod method) { return method == AoMethod::Gtao ? "gtao" : "ssao"; }

std::optional<AoMethod> aoMethodFromName(std::string_view name) {
  const std::string lower = lowerCase(name);
  if (lower == "ssao")
    return AoMethod::Ssao;
  if (lower == "gtao")
    return AoMethod::Gtao;
  return std::nullopt;
}

std::optional<SsaoQuality> ssaoQualityFromName(std::string_view name) {
  const std::string lower = lowerCase(name);
  if (lower == "low")
    return SsaoQuality::Low;
  if (lower == "medium")
    return SsaoQuality::Medium;
  if (lower == "high")
    return SsaoQuality::High;
  return std::nullopt;
}

SsaoSettings SsaoSettings::clamped() const {
  SsaoSettings result = *this;
  result.radius = std::clamp(radius, kMinRadius, kMaxRadius);
  result.intensity = std::clamp(intensity, 0.0f, kMaxIntensity);
  return result;
}

namespace {
// A small deterministic generator, so the kernel and noise are the same every run
struct Random {
  uint32_t state = 12345u;
  float next() { // 0 to 1
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8) / 16777216.0f;
  }
};

// 4x4 rotations around the normal (x and y; the shader keeps z at 0)
gpu::OwnedTexture makeNoise() {
  Random random;
  float noise[4 * 4 * 4] = {}; // of each texel only x and y are used
  for (int i = 0; i < 16; ++i) {
    noise[i * 4] = random.next() * 2.0f - 1.0f;
    noise[i * 4 + 1] = random.next() * 2.0f - 1.0f;
  }
  gpu::TextureDesc desc;
  desc.name = "ssao noise";
  desc.format = gpu::Format::RGBA32F;
  desc.width = desc.height = 4;
  desc.sampling.filter = gpu::Filter::Nearest;
  gpu::Texture texture = gpu::createTexture(desc);
  gpu::upload(texture, noise, sizeof noise);
  return texture;
}

// Samples in the +Z hemisphere, more of them close to the point: occlusion nearby matters most
uint64_t kernelOf(int samples) {
  glm::vec3 kernel[32];
  samples = std::min(samples, static_cast<int>(std::size(kernel)));
  Random random;
  for (int i = 0; i < samples; ++i) {
    glm::vec3 direction(random.next() * 2.0f - 1.0f, random.next() * 2.0f - 1.0f, random.next() * 0.9f + 0.1f);
    direction = glm::normalize(direction);
    const float t = static_cast<float>(i + 1) / static_cast<float>(samples);
    kernel[i] = direction * (0.1f + 0.9f * t * t);
  }
  return gpu::allocate(kernel, static_cast<size_t>(samples)).address;
}
} // namespace

glm::ivec2 Ssao::sizeFor(glm::ivec2 renderSize, const SsaoSettings &settings) {
  return glm::max(renderSize / (settings.halfResolution ? 2 : 1), 1);
}

void Ssao::ensureShaders(AoMethod method) {
  Shader &shader = method == AoMethod::Gtao ? m_gtao : m_ssao;
  if (!shader.isValid())
    shader = fullscreenShader(method == AoMethod::Gtao ? "gtao.frag" : "ssao.frag", {gpu::Format::RG16F});
  if (!m_blur.isValid())
    m_blur = fullscreenShader("ssaoBlur.frag", {gpu::Format::RG16F});
}

void Ssao::compute(gpu::Texture depth, glm::ivec2 renderSize, const glm::mat4 &projection,
                   const SsaoSettings &requested, int frame) {
  if (!depth)
    return;
  const SsaoSettings settings = requested.clamped();
  const bool gtao = settings.method == AoMethod::Gtao;
  ensureShaders(settings.method);
  const glm::ivec2 size = sizeFor(renderSize, settings);
  if (!m_final || sizeOf(m_final) != size) {
    m_raw = makeTarget("ao before its blur", gpu::Format::RG16F, size);
    m_final = makeTarget("ao", gpu::Format::RG16F, size, gpu::Filter::Linear);
  }

  shaders::AoPush push;
  push.projInfo = glm::vec4(1.0f / projection[0][0], 1.0f / projection[1][1], projection[2][2], projection[3][2]);
  push.depth = depth;
  push.depthScale = sizeOf(depth).x > size.x ? 2 : 1; // pixels of the depth to one of the AO
  push.radius = settings.radius;
  push.intensity = settings.intensity;
  if (gtao) {
    // About as many looks at the depth as SSAO takes at the same quality
    const bool low = settings.quality == SsaoQuality::Low, high = settings.quality == SsaoQuality::High;
    push.slices = high ? 3 : 2; // with one, flat ground would darken too
    push.steps = low ? 3 : high ? 6 : 4;
    push.frame = frame;
    push.maxReach = settings.halfResolution && push.depthScale == 1 ? 128.0f : 256.0f; // the same on the screen
  } else {
    if (!m_noise)
      m_noise = makeNoise();
    push.noise = m_noise;
    push.sampleCount = ssaoSampleCount(settings.quality);
    push.samples = kernelOf(push.sampleCount);
  }
  fullscreenPass("ao", m_raw, gtao ? m_gtao : m_ssao, push);
  fullscreenPass("ao blur", m_final, m_blur, shaders::TexturePush{m_raw});
}

void Ssao::drawDebug() {
  if (!m_final)
    return;
  if (!m_debug.isValid())
    m_debug = fullscreenShader("ssaoDebug.frag", {gpu::Format::Screen});
  drawFullscreen(m_debug, shaders::TexturePush{m_final});
}
