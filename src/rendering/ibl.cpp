// Image-based lighting: the environment, its diffuse light and the pre-filtered cube map and the BRDF table (see
// ibl.h).

#include "rendering/ibl.h"
#include "foundation/guarded.h"
#include "foundation/logger.h"
#include "rendering/fullscreen.h"
#include "rendering/hdrReader.h"
#include "rendering/resources/textureProcessing.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>
#include <memory>
#include <stb_image/stb_image.h>

namespace {
using Clock = std::chrono::steady_clock;
double millisecondsSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// RGB floats as RGBA halves. A half float holds up to 65504; NaN would spread in the blurs.
std::vector<uint8_t> halvesOf(const std::vector<float> &rgb) {
  const size_t count = rgb.size() / 3;
  std::vector<uint8_t> bytes(count * 4 * sizeof(uint16_t));
  auto *halves = reinterpret_cast<uint16_t *>(bytes.data());
  for (size_t i = 0; i < count; ++i) {
    for (int c = 0; c < 3; ++c) {
      const float value = rgb[i * 3 + c];
      halves[i * 4 + c] = glm::packHalf1x16(std::isfinite(value) ? std::clamp(value, 0.0f, 60000.0f) : 0.0f);
    }
    halves[i * 4 + 3] = glm::packHalf1x16(1.0f);
  }
  return bytes;
}

// Draws the six faces of a level; `pushOf` gives the constants of each
template <typename PushOf>
void drawFaces(const char *name, gpu::Texture cube, int level, const Shader &shader, const PushOf &pushOf) {
  for (int face = 0; face < 6; ++face) {
    gpu::Target target{cube, face, level};
    target.load = gpu::Load::Discard;
    gpu::beginPass({{target}, {}, name});
    drawFullscreen(shader, pushOf(face));
    gpu::endPass();
  }
}

struct Halves {
  int size = 0;
  std::vector<glm::u16vec4> faces[6];
};
Halves readFaces(gpu::Texture cube, int level) {
  Halves out;
  out.size = std::max(gpu::descOf(cube).width >> level, 1);
  gpu::Reading readings[6]; // all asked for first, to wait for the GPU once
  for (int face = 0; face < 6; ++face)
    readings[face] = gpu::startReading(cube, level, face);
  for (int face = 0; face < 6; ++face) {
    const std::vector<uint8_t> bytes = gpu::finishReading(readings[face]);
    out.faces[face].resize(static_cast<size_t>(out.size) * out.size);
    if (bytes.empty()) // the GPU stopped answering
      continue;
    std::memcpy(out.faces[face].data(), bytes.data(),
                std::min(bytes.size(), out.faces[face].size() * sizeof(glm::u16vec4)));
  }
  return out;
}
} // namespace

gpu::OwnedTexture Ibl::makeCube(const char *name, int size, int levels) {
  gpu::TextureDesc desc;
  desc.name = name;
  desc.kind = gpu::TextureKind::Cube;
  desc.format = gpu::Format::RGBA16F;
  desc.width = desc.height = size;
  desc.levels = levels;
  desc.target = true;
  desc.sampling.wrap = gpu::Wrap::Clamp;
  return gpu::createTexture(desc);
}

void Ibl::ensureShaders() {
  if (m_equirectShader.isValid())
    return;
  m_equirectShader = fullscreenShader("iblEquirect.frag", {gpu::Format::RGBA16F});
  m_irradianceShader = fullscreenShader("iblIrradiance.frag", {gpu::Format::RGBA16F});
  m_prefilterShader = fullscreenShader("iblPrefilter.frag", {gpu::Format::RGBA16F});
}

gpu::Texture Ibl::brdfLut() {
  if (!m_brdf) {
    m_brdfShader = fullscreenShader("iblBrdf.frag", {gpu::Format::RG16F});
    m_brdf = makeTarget("ibl brdf", gpu::Format::RG16F, glm::ivec2(kBrdfSize), gpu::Filter::Linear);
    fullscreenPass("ibl brdf", m_brdf, m_brdfShader, 0);
  }
  return m_brdf;
}

void Ibl::shutdown() { *this = Ibl(); }

void Ibl::update(const std::string &imagePath, bool gammaCorrect) {
  if (imagePath == m_image && gammaCorrect == m_gamma && (imagePath.empty() || hasMaps() || m_failed))
    return;
  m_image = imagePath;
  m_gamma = gammaCorrect;
  m_failed = !imagePath.empty() && !generate(imagePath, gammaCorrect);
  if (imagePath.empty() || m_failed)
    m_maps = {};
}

Ibl::DecodedImage Ibl::decode(const std::string &imagePath, int maxSize) {
  DecodedImage failed;
  failed.error = "it could not be read";
  return Guarded::read("the sky " + imagePath, [&] { return decodeFile(imagePath, maxSize); }, failed);
}

Ibl::DecodedImage Ibl::decodeFile(const std::string &imagePath, int maxSize) {
  DecodedImage out;
  const auto start = Clock::now();
  stbi_set_flip_vertically_on_load_thread(1); // bottom row first, like the other textures
  out.hdr = stbi_is_hdr(imagePath.c_str()) != 0;
  HdrReader::Image image;
  int channels = 0;
  // A .hdr is read and shrunk a row at a time: the maps have no use for more than kMaxDecodedWidth
  if (out.hdr && HdrReader::read(imagePath, kMaxDecodedWidth, maxSize, image)) {
    out.width = image.width;
    out.height = image.height;
    out.pixels = halvesOf(image.rgb);
    if (image.factor > 1)
      LOG_I("[Ibl] The sky image %s is %dx%d; its lighting is made from it at %dx%d", imagePath.c_str(),
            image.sourceWidth, image.sourceHeight, image.width, image.height);
    out.decodeMs = millisecondsSince(start);
    return out;
  }
  // Larger than the GPU takes (an 8K .hdr is fine, a 32K one is not): halved here. The maps are 512 wide at most, so
  // the detail lost does not show.
  int fullWidth = 0, fullHeight = 0;
  const auto takeFitting = [&](auto *pixels, int perPixel) {
    using Value = std::remove_pointer_t<decltype(pixels)>;
    const std::unique_ptr<Value, void (*)(void *)> freed(pixels, stbi_image_free);
    fullWidth = out.width;
    fullHeight = out.height;
    std::vector<Value> fitting = TextureProcessing::shrunkToFit(pixels, out.width, out.height, perPixel, maxSize);
    if (fitting.empty())
      fitting.assign(pixels, pixels + static_cast<size_t>(out.width) * out.height * perPixel);
    return fitting;
  };
  if (out.hdr) {
    if (float *pixels = stbi_loadf(imagePath.c_str(), &out.width, &out.height, &channels, 3))
      out.pixels = halvesOf(takeFitting(pixels, 3));
  } else if (stbi_uc *pixels = stbi_load(imagePath.c_str(), &out.width, &out.height, &channels, 4)) {
    out.pixels = takeFitting(pixels, 4);
  }
  if (!out.ok()) {
    const char *reason = stbi_failure_reason();
    out.error = reason ? reason : "unknown error";
    return out;
  }
  if (fullWidth != out.width)
    LOG_W("[Ibl] The sky image %s is %dx%d, over the GPU's %d limit; used at %dx%d", imagePath.c_str(), fullWidth,
          fullHeight, maxSize, out.width, out.height);
  out.decodeMs = millisecondsSince(start);
  return out;
}

Ibl::Maps Ibl::buildMaps(const DecodedImage &image, bool gammaCorrect) {
  if (!image.ok())
    return {};
  ensureShaders();
  gpu::TextureDesc desc;
  desc.name = "ibl panorama";
  desc.format = image.hdr ? gpu::Format::RGBA16F : gpu::Format::RGBA8;
  desc.width = image.width;
  desc.height = image.height;
  desc.levels = static_cast<int>(std::log2(std::max(image.width, image.height))) + 1;
  const gpu::OwnedTexture panorama = gpu::createTexture(desc);
  if (!panorama)
    return {};
  gpu::upload(panorama, image.pixels.data(), image.pixels.size());
  gpu::generateMipmaps(panorama);

  // The environment: the panorama as a cube, with its mip chain (the blurs sample those levels). An 8-bit image is
  // used as written when lighting is not gamma-correct.
  const gpu::OwnedTexture environment =
      makeCube("ibl environment", kEnvironmentSize, static_cast<int>(std::log2(kEnvironmentSize)) + 1);
  drawFaces("ibl environment", environment, 0, m_equirectShader,
            [&](int face) { return shaders::IblEquirectPush{panorama, face, !image.hdr && gammaCorrect ? 1 : 0}; });
  gpu::generateMipmaps(environment);

  Maps out;
  out.irradiance = makeCube("ibl irradiance", kIrradianceSize, 1);
  drawFaces("ibl irradiance", out.irradiance, 0, m_irradianceShader, [&](int face) {
    return shaders::IblIrradiancePush{environment, face, static_cast<float>(kEnvironmentSize)};
  });
  out.prefiltered = prefilterCube(environment, kEnvironmentSize);
  return out;
}

bool Ibl::generate(const std::string &imagePath, bool gammaCorrect) {
  // Decoded here and now rather than streamed in: the maps need all of it at once
  const DecodedImage decoded = decode(imagePath, gpu::limits().maxTextureSize);
  if (!decoded.ok()) {
    LOG_W("[Ibl] Cannot read the sky image %s: %s", imagePath.c_str(), decoded.error.c_str());
    return false;
  }
  m_decodeMs = decoded.decodeMs;
  const auto start = Clock::now();
  Maps maps = buildMaps(decoded, gammaCorrect);
  if (!maps.ok())
    return false;
  m_maps = std::move(maps);
  const Halves light = readFaces(m_maps.irradiance, 0); // waits for the passes, so the time below has them
  for (int face = 0; face < 6; ++face) {
    glm::vec3 sum(0.0f);
    for (const glm::u16vec4 &texel : light.faces[face])
      sum += glm::vec3(glm::unpackHalf(texel));
    m_faceAverages[static_cast<size_t>(face)] = sum / static_cast<float>(light.faces[face].size());
  }
  m_gpuMs = millisecondsSince(start);
  ++m_generations;
  LOG_I("[Ibl] Sky lighting from %s: decoded %dx%d in %.1f ms, maps made in %.1f ms", imagePath.c_str(), decoded.width,
        decoded.height, m_decodeMs, m_gpuMs);
  return true;
}

glm::vec3 Ibl::irradianceFaceAverage(int face) const {
  return hasMaps() && face >= 0 && face < 6 ? m_faceAverages[static_cast<size_t>(face)] : glm::vec3(0.0f);
}

Sh9 Ibl::irradianceSh(gpu::Texture environment, int size) {
  // The mip level of about kIrradianceSize: a box-filtered average keeps the energy, and is all a smooth function of
  // order 2 can follow anyway
  int level = 0;
  while ((size >> level) > kIrradianceSize)
    ++level;
  const Halves light = readFaces(environment, level);
  std::vector<glm::vec4> texels[6];
  const float *faces[6];
  for (int face = 0; face < 6; ++face) {
    for (const glm::u16vec4 &texel : light.faces[face])
      texels[face].push_back(glm::unpackHalf(texel));
    faces[face] = &texels[face][0].x;
  }
  return sh::fromCubeFaces(faces, light.size);
}

gpu::OwnedTexture Ibl::prefilterCube(gpu::Texture environment, int size) {
  ensureShaders();
  gpu::OwnedTexture cube = makeCube("ibl prefiltered", kPrefilterSize, kPrefilterLevels);
  for (int level = 0; level < kPrefilterLevels; ++level)
    drawFaces("ibl prefilter", cube, level, m_prefilterShader, [&](int face) {
      shaders::IblPrefilterPush push{environment, face};
      push.roughness = static_cast<float>(level) / static_cast<float>(kPrefilterLevels - 1);
      push.environmentSize = static_cast<float>(size);
      push.targetSize = static_cast<float>(kPrefilterSize >> level);
      return push;
    });
  return cube;
}
