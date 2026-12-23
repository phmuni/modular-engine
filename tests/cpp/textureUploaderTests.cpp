// Texture bytes sent over several frames (textureUploader.h), and textures left uncompressed sent as RGBA.

#include "gpu/owned.h"
#include "rendering/resources/decodedImage.h"
#include "rendering/resources/textureProcessing.h"
#include "rendering/resources/textureUploader.h"
#include "testing.h"
#include "texels.h"

#include <algorithm>
#include <cstdint>
#include <vector>

TEST_CASE(texture_uploads_keep_each_texture_its_own_bytes) {
  // Many small textures sent one after the other, a piece of each at a time
  constexpr int kCount = 24;
  std::vector<gpu::OwnedTexture> textures;
  for (int i = 0; i < kCount; ++i) {
    DecodedImage image;
    image.width = image.height = 1 << (i % 5); // 1 to 16 a side, so several levels each
    image.channels = 4;
    image.kind = TextureKind::Data; // kept uncompressed, so the bytes come back exactly
    image.pixels.assign(static_cast<size_t>(image.width) * image.height * 4, static_cast<uint8_t>(10 + i * 9));
    TextureProcessing::prepare(image); // its mip levels
    textures.push_back(TextureUploader::upload(std::move(image)));
  }
  for (int frame = 0; frame < 100 && TextureUploader::pendingCount() > 0; ++frame)
    TextureUploader::pump(1024);
  CHECK_EQ(TextureUploader::pendingCount(), size_t(0));
  for (int i = 0; i < kCount; ++i) {
    const int levels = (i % 5) + 1;
    for (int level = 0; level < levels; ++level) {
      const std::vector<uint8_t> texels = testing::texelsOf<uint8_t>(textures[static_cast<size_t>(i)], level);
      const size_t side = static_cast<size_t>(std::max(1, (1 << (i % 5)) >> level));
      CHECK_EQ(texels.size(), side * side * 4);
      size_t wrong = 0;
      for (uint8_t value : texels)
        wrong += value != static_cast<uint8_t>(10 + i * 9) ? 1 : 0;
      CHECK_EQ(wrong, size_t(0));
    }
  }
}

TEST_CASE(uncompressed_rgb_textures_are_prepared_as_rgba) {
  DecodedImage image;
  image.width = image.height = 4;
  image.channels = 3;
  image.kind = TextureKind::Data; // never compressed
  for (int i = 0; i < 4 * 4 * 3; ++i)
    image.pixels.push_back(static_cast<uint8_t>(i * 5));
  const std::vector<uint8_t> rgb = image.pixels;
  TextureProcessing::prepare(image);
  CHECK(!image.compressed());
  CHECK_EQ(image.channels, 4);
  CHECK_EQ(image.pixels.size(), size_t(4 * 4 * 4));
  for (size_t texel = 0; texel < 16; ++texel) {
    CHECK_EQ(int(image.pixels[texel * 4 + 0]), int(rgb[texel * 3 + 0]));
    CHECK_EQ(int(image.pixels[texel * 4 + 1]), int(rgb[texel * 3 + 1]));
    CHECK_EQ(int(image.pixels[texel * 4 + 2]), int(rgb[texel * 3 + 2]));
    CHECK_EQ(int(image.pixels[texel * 4 + 3]), 255);
  }
  // The mip levels too: 2x2 and 1x1, opaque
  CHECK_EQ(image.mipmaps.size(), size_t(2));
  if (image.mipmaps.size() == 2) {
    CHECK_EQ(image.mipmaps[0].size(), size_t(2 * 2 * 4));
    CHECK_EQ(image.mipmaps[1].size(), size_t(4));
    for (const auto &mip : image.mipmaps)
      for (size_t texel = 0; texel < mip.size() / 4; ++texel)
        CHECK_EQ(int(mip[texel * 4 + 3]), 255);
  }

  // Sent and read back: the same colors
  const gpu::OwnedTexture texture = TextureUploader::upload(std::move(image));
  for (int frame = 0; frame < 100 && TextureUploader::pendingCount() > 0; ++frame)
    TextureUploader::pump(SIZE_MAX);
  const std::vector<uint8_t> texels = testing::texelsOf<uint8_t>(texture);
  CHECK_EQ(texels.size(), size_t(4 * 4 * 4));
  for (size_t texel = 0; texel < 16; ++texel)
    CHECK_EQ(int(texels[texel * 4 + 1]), int(rgb[texel * 3 + 1]));

  // Compressed kinds keep their three channels until they are compressed
  DecodedImage normal;
  normal.width = normal.height = 4;
  normal.channels = 3;
  normal.kind = TextureKind::Normal;
  normal.pixels.assign(4 * 4 * 3, 128);
  TextureProcessing::prepare(normal);
  CHECK(normal.compressed());
}
