#include "rendering/resources/texturePicture.h"
#include "gpu/owned.h"
#include "rendering/resources/textureUploader.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

TexturePicture readPicture(gpu::Texture texture, int maxSize) {
  if (!texture)
    return {};
  TextureUploader::pump(SIZE_MAX);
  const gpu::TextureDesc source = gpu::descOf(texture);
  int level = 0;
  while (level + 1 < source.levels && std::max(source.width >> level, source.height >> level) > maxSize)
    ++level;

  // The GPU turns the format into plain colors
  gpu::TextureDesc desc;
  desc.name = "picture to read";
  desc.width = std::max(source.width >> level, 1);
  desc.height = std::max(source.height >> level, 1);
  const gpu::OwnedTexture plain = gpu::createTexture(desc);
  if (!plain)
    return {};
  gpu::copy(texture, plain, gpu::Filter::Nearest, 0, level);
  const std::vector<uint8_t> bytes = gpu::read(plain);

  if (bytes.empty())
    return {};
  TexturePicture picture{desc.width, desc.height, {}};
  picture.pixels.resize(bytes.size() / sizeof(glm::u8vec4));
  std::memcpy(picture.pixels.data(), bytes.data(), picture.pixels.size() * sizeof(glm::u8vec4));
  return picture;
}
