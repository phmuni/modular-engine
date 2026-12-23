#pragma once
// Image pixels decoded on any thread, turned into a texture later on the main thread (Material::uploadTexture).
//
// After TextureProcessing::prepare, an image carries its whole mip chain, either as plain pixels (pixels + mipmaps)
// or compressed for the GPU (compressedLevels), so the main thread only copies bytes and never builds mipmaps.

#include "gpu/types.h"
#include <cstdint>
#include <vector>

// What a texture holds: colors (diffuse, emission), tangent-space normals, which are compressed differently (BC5
// keeps X and Y precisely; Z is rebuilt in the shader) and must never be stood in for by a color, or Data: values
// read per channel (occlusion, metallic-roughness), which are not colors and are kept uncompressed
enum class TextureKind { Color, Normal, Data };

struct DecodedImage {
  int width = 0;
  int height = 0;
  int channels = 0; // 1 to 4, a byte each
  TextureKind kind = TextureKind::Color;
  std::vector<uint8_t> pixels; // level 0, bottom row first, tightly packed

  // Levels 1, 2... of `pixels`, each half the size of the previous one; empty means the GPU makes them
  std::vector<std::vector<uint8_t>> mipmaps;

  // When set (BC1, BC3 or BC5), the image is in compressedLevels (level 0 first) instead of pixels
  gpu::Format compressedFormat = gpu::Format::None;
  std::vector<std::vector<uint8_t>> compressedLevels;

  bool empty() const { return pixels.empty() && compressedLevels.empty(); }
  bool compressed() const { return compressedFormat != gpu::Format::None; }
};
