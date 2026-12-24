#pragma once
// Image-based lighting (IBL): the scene's sky lights what is in it. From the Skybox's equirectangular panorama this
// draws:
//   - an environment cube map (kEnvironmentSize per face, mipmapped), the panorama as a cube,
//   - a diffuse irradiance cube map (kIrradianceSize per face): the cosine-weighted average of the environment around
//     each direction, which the lit shader multiplies by the albedo (an order-2 spherical harmonics fit loses too much
//     next to a very bright sun),
//   - a pre-filtered specular cube map (kPrefilterSize base, kPrefilterLevels mip levels): the environment blurred by
//     the GGX lobe of each roughness (mip level = roughness * (kPrefilterLevels - 1)), and
//   - the split-sum BRDF lookup table (kBrdfSize squared; made once per run).
// They are made again only when the image changes (not every frame). The panorama's `rotation` is not baked in: the
// lit shader rotates its lookup vectors instead. Without an image the environment is one color; the lit shader then
// needs no cube maps (see RenderSystem), so this class holds none.
//
// The environment cube map is only an intermediate: it goes once the other two are made. The two steps that turn an
// environment into the lighting (irradianceSh, prefilterCube) are public because a cubemap's capture goes through them
// as well (see cubemaps.h).

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include "rendering/sphericalHarmonics.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

class Ibl {
public:
  static constexpr int kEnvironmentSize = 512;
  // The widest a .hdr sky is decoded for the maps (as many texels around as the environment cube has); larger ones are
  // averaged down as they are read, so an 8K one never takes ~400 MB of floats
  static constexpr int kMaxDecodedWidth = kEnvironmentSize * 4;
  static constexpr int kIrradianceSize = 32;
  static constexpr int kPrefilterSize = 128;
  static constexpr int kPrefilterLevels = 5;
  static constexpr int kBrdfSize = 256;

  // A decoded equirectangular panorama, bottom row first, ready to be uploaded
  struct DecodedImage {
    int width = 0;
    int height = 0;
    bool hdr = false;            // linear light in half floats, else 8 bits as written
    std::vector<uint8_t> pixels; // RGBA
    double decodeMs = 0.0;
    std::string error;
    bool ok() const { return !pixels.empty(); }
  };

  struct Maps {
    gpu::OwnedTexture irradiance;
    gpu::OwnedTexture prefiltered;
    bool ok() const { return irradiance && prefiltered; }
  };

  // Decodes an equirectangular image, on any thread. Neither side comes out over `maxSize`.
  static DecodedImage decode(const std::string &imagePath, int maxSize);
  // The irradiance and pre-filtered cube maps of decoded pixels. Outside a pass, as everything below that draws.
  Maps buildMaps(const DecodedImage &image, bool gammaCorrect);

  // Makes the cube maps match the sky: `imagePath` is the panorama's file (empty: no image, the maps are freed), and
  // `gammaCorrect` how the scene is lit (it decides how an 8-bit image is read). Cheap when nothing changed.
  void update(const std::string &imagePath, bool gammaCorrect);
  // Whether there are maps made from an image
  bool hasMaps() const { return m_maps.ok(); }
  const Maps &maps() const { return m_maps; }
  // The average color of the diffuse light of one face (linear; faces in the order +X -X +Y -Y +Z -Z)
  glm::vec3 irradianceFaceAverage(int face) const;
  // The BRDF lookup table, made the first time it is asked for
  gpu::Texture brdfLut();
  // Compiles its shaders ahead of the first maps
  void ensureShaders();
  void shutdown();

  // The spherical harmonics of the diffuse light of an environment cube map (RGBA16F, `size` per face, with mip levels
  // down to at least kIrradianceSize: reads one back, a few KB)
  static Sh9 irradianceSh(gpu::Texture environment, int size);
  // The pre-filtered specular cube map of an environment cube map with its mip levels: kPrefilterSize base and
  // kPrefilterLevels levels
  gpu::OwnedTexture prefilterCube(gpu::Texture environment, int size);
  // A cube map of half floats to draw into
  static gpu::OwnedTexture makeCube(const char *name, int size, int levels);

  // How many times the maps were made, and how long the last time took (decoding the image, and the GPU passes)
  int generations() const { return m_generations; }
  double lastDecodeMs() const { return m_decodeMs; }
  double lastGpuMs() const { return m_gpuMs; }

private:
  static DecodedImage decodeFile(const std::string &imagePath, int maxSize);

  std::string m_image; // what the maps show
  bool m_gamma = true;
  bool m_failed = false; // the image could not be read: do not try again until it changes
  Maps m_maps;
  std::array<glm::vec3, 6> m_faceAverages{};
  gpu::OwnedTexture m_brdf;
  int m_generations = 0;
  double m_decodeMs = 0.0;
  double m_gpuMs = 0.0;
  Shader m_equirectShader, m_irradianceShader, m_prefilterShader, m_brdfShader;

  bool generate(const std::string &imagePath, bool gammaCorrect);
};
