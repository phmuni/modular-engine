// The .hdr reader the sky lighting uses: the same values as stb_image (flat and run-length encoded files), large skies
// averaged down as they are read, and the files it does not read left to stb_image.

#include "foundation/core/config.h"
#include "rendering/hdrReader.h"
#include "rendering/ibl.h"
#include "testing.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stb_image/stb_image.h>
#include <stb_image/stb_image_write.h>
#include <string>
#include <vector>

namespace {
struct StbImage {
  int width = 0, height = 0;
  std::vector<float> rgb;
};

StbImage loadWithStb(const std::string &path) {
  StbImage image;
  int channels = 0;
  stbi_set_flip_vertically_on_load_thread(1);
  float *pixels = stbi_loadf(path.c_str(), &image.width, &image.height, &channels, 3);
  stbi_set_flip_vertically_on_load_thread(0);
  if (pixels) {
    image.rgb.assign(pixels, pixels + static_cast<size_t>(image.width) * image.height * 3);
    stbi_image_free(pixels);
  }
  return image;
}

// A sky with a different value in every pixel, written by stb_image_write (run-length encoded rows)
std::string writeGradientSky(const std::string &dir, int width, int height) {
  std::vector<float> rgb(static_cast<size_t>(width) * height * 3);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      float *p = &rgb[(static_cast<size_t>(y) * width + x) * 3];
      p[0] = 0.1f + x * 0.01f;
      p[1] = 0.2f + y * 0.05f;
      p[2] = (x + y) % 7 == 0 ? 40.0f : 0.5f; // bright spots, as a sun would be
    }
  const std::string path = dir + "/gradient_" + std::to_string(width) + "x" + std::to_string(height) + ".hdr";
  std::ofstream file(path, std::ios::binary);
  auto write = [](void *context, void *data, int size) {
    static_cast<std::ofstream *>(context)->write(static_cast<const char *>(data), size);
  };
  CHECK(stbi_write_hdr_to_func(write, &file, width, height, 3, rgb.data()) != 0);
  return path;
}

std::string writeText(const std::string &dir, const std::string &name, const std::string &content) {
  const std::string path = dir + "/" + name;
  std::ofstream(path, std::ios::binary) << content;
  return path;
}
} // namespace

TEST_CASE(hdr_reader_matches_stb_image) {
  const std::string dir = testing::tempDir("hdr_reader_match");
  for (const std::string &path : {EngineConfig::resolveAsset("../tests/fixtures/sky/sky_red.hdr"),
                                  EngineConfig::resolveAsset("../tests/fixtures/sky/sky_blue.hdr"),
                                  writeGradientSky(dir, 300, 40)}) {
    const StbImage expected = loadWithStb(path);
    HdrReader::Image image;
    CHECK(HdrReader::read(path, 4096, 0, image));
    CHECK_EQ(image.factor, 1);
    CHECK_EQ(image.width, expected.width);
    CHECK_EQ(image.height, expected.height);
    CHECK(image.rgb == expected.rgb);
  }
}

TEST_CASE(hdr_reader_averages_a_large_sky_as_it_reads) {
  const std::string dir = testing::tempDir("hdr_reader_shrink");
  const std::string path = writeGradientSky(dir, 610, 100);
  const StbImage full = loadWithStb(path);
  HdrReader::Image image;
  CHECK(HdrReader::read(path, 200, 0, image)); // 610 wide in at most 200: blocks of 4 (610 / 3 is 203)
  CHECK_EQ(image.factor, 4);
  CHECK_EQ(image.width, 152);
  CHECK_EQ(image.height, 25);
  CHECK_EQ(image.sourceWidth, 610);
  // Each pixel the average of its block in the full image (rows bottom first in both)
  bool same = true;
  for (int y = 0; y < image.height && same; ++y)
    for (int x = 0; x < image.width && same; ++x)
      for (int c = 0; c < 3; ++c) {
        double sum = 0.0;
        // The block's rows from the top of the file, which stb_image (flipped) holds at the bottom
        for (int by = 0; by < 4; ++by)
          for (int bx = 0; bx < 4; ++bx) {
            const int fileRow = (image.height - 1 - y) * 4 + by;
            const int stbRow = full.height - 1 - fileRow;
            sum += full.rgb[(static_cast<size_t>(stbRow) * full.width + x * 4 + bx) * 3 + c];
          }
        const float got = image.rgb[(static_cast<size_t>(y) * image.width + x) * 3 + c];
        if (std::abs(got - static_cast<float>(sum / 16.0)) > 1e-4f * std::max(1.0f, got)) {
          CHECK_NEAR(got, static_cast<float>(sum / 16.0), 1e-4f);
          same = false;
        }
      }
  CHECK(same);
}

TEST_CASE(hdr_reader_shrink_factor) {
  CHECK_EQ(HdrReader::shrinkFactor(2048, 1024, 2048, 0), 1);
  CHECK_EQ(HdrReader::shrinkFactor(8192, 4096, 2048, 0), 4);
  CHECK_EQ(HdrReader::shrinkFactor(8193, 4096, 2048, 0), 4); // 8193 / 4 is 2048.25, floored to 2048: 4 fits
  CHECK_EQ(HdrReader::shrinkFactor(8196, 4096, 2048, 0), 5);
  CHECK_EQ(HdrReader::shrinkFactor(4096, 8192, 2048, 4096), 4); // the height is held to the width's limit
  CHECK_EQ(HdrReader::shrinkFactor(1024, 2048, 2048, 1024), 2); // and to the GPU's
  CHECK_EQ(HdrReader::shrinkFactor(16, 65536, 2048, 0), 32);   // a header claiming a tall image
  CHECK_EQ(HdrReader::shrinkFactor(16384, 8192, 2048, 1024), 16);
  CHECK_EQ(HdrReader::shrinkFactor(1, 1, 2048, 0), 1);
}

TEST_CASE(hdr_reader_leaves_other_files_to_stb_image) {
  const std::string dir = testing::tempDir("hdr_reader_refuse");
  HdrReader::Image image;
  // Another row order (stb_image reads only -Y +X too, so neither takes it)
  CHECK(!HdrReader::read(writeText(dir, "flipped.hdr", "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n+Y 1 +X 1\n\x80\x80\x80\x81"),
                         2048, 0, image));
  CHECK(image.rgb.empty());
  CHECK(!HdrReader::read(writeText(dir, "xyze.hdr", "#?RADIANCE\nFORMAT=32-bit_rle_xyze\n\n-Y 1 +X 1\n\x80\x80\x80\x81"),
                         2048, 0, image));
  CHECK(!HdrReader::read(writeText(dir, "short.hdr", "#?RADIANCE\n\n-Y 4 +X 4\n\x80\x80\x80\x81"), 2048, 0, image));
  CHECK(!HdrReader::read(writeText(dir, "not.hdr", "P6\n1 1\n255\nabc"), 2048, 0, image));
  CHECK(!HdrReader::read(dir + "/missing.hdr", 2048, 0, image));
  CHECK(image.rgb.empty());
}

// A side shorter than one block: one row (and one column) of what there is, not nothing
TEST_CASE(hdr_reader_side_shorter_than_a_block) {
  const std::string dir = testing::tempDir("hdr_reader_thin");
  HdrReader::Image image;
  CHECK(HdrReader::read(writeGradientSky(dir, 90, 4), 10, 0, image)); // blocks of 9, 4 rows
  CHECK_EQ(image.factor, 9);
  CHECK_EQ(image.width, 10);
  CHECK_EQ(image.height, 1);
  const StbImage full = loadWithStb(writeGradientSky(dir, 90, 4));
  double green = 0.0;
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 9; ++x)
      green += full.rgb[(static_cast<size_t>(y) * 90 + x) * 3 + 1];
  CHECK_NEAR(image.rgb[1], static_cast<float>(green / 36.0), 1e-4f);
  CHECK(HdrReader::read(writeGradientSky(dir, 3, 40), 2, 0, image)); // under 8 wide: flat rows; blocks of 20
  CHECK_EQ(image.width, 1);
  CHECK_EQ(image.height, 2);
  CHECK(HdrReader::read(writeGradientSky(dir, 12, 3), 2, 0, image)); // blocks of 6, 3 rows
  CHECK_EQ(image.width, 2);
  CHECK_EQ(image.height, 1);
  CHECK(image.rgb[0] > 0.0f);
}

// Broken run-length rows are refused (stb_image is tried then, and refuses them too); header lines it does not need
// are skipped
TEST_CASE(hdr_reader_refuses_broken_rows) {
  const std::string dir = testing::tempDir("hdr_reader_broken");
  const std::string header = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 8\n";
  auto rows = [&](const std::string &name, const std::string &bytes) {
    return writeText(dir, name, header + bytes);
  };
  HdrReader::Image image;
  const std::string start("\x02\x02\x00\x08", 4);
  const std::string channel("\x88\x40", 2); // a run of 8
  CHECK(HdrReader::read(rows("good.hdr", start + channel + channel + channel + std::string("\x88\x81", 2)), 2048, 0, image));
  CHECK_EQ(image.width, 8);
  CHECK_NEAR(image.rgb[0], 0.5f, 1e-6f); // 64 * 2^(129 - 136)
  CHECK(!HdrReader::read(rows("past.hdr", start + std::string("\x89\x40", 2) + channel + channel + channel), 2048, 0, image));
  CHECK(!HdrReader::read(rows("zero.hdr", start + std::string("\x00", 1) + channel + channel + channel), 2048, 0, image));
  CHECK(!HdrReader::read(rows("width.hdr", std::string("\x02\x02\x00\x09", 4) + channel + channel + channel + channel),
                         2048, 0, image));
  CHECK(!HdrReader::read(rows("cut.hdr", start + channel + channel), 2048, 0, image));
  CHECK(!HdrReader::read(writeText(dir, "tall.hdr", "#?RADIANCE\n\n-Y 60000 +X 2048\n"), 2048, 0, image));
  CHECK(image.rgb.empty());
  CHECK(HdrReader::read(writeText(dir, "exposure.hdr", "#?RADIANCE\n# made by hand\nEXPOSURE=2.0\nGAMMA=1.0\n" +
                                                         header.substr(header.find("FORMAT")) + start + channel +
                                                         channel + channel + std::string("\x88\x81", 2)),
                        2048, 0, image));
}

// The sky lighting decodes a sky wider than it uses at kMaxDecodedWidth
TEST_CASE(ibl_decode_shrinks_a_wide_sky) {
  const std::string dir = testing::tempDir("ibl_decode_wide");
  const std::string path = writeGradientSky(dir, Ibl::kMaxDecodedWidth * 2, 64);
  const Ibl::DecodedImage image = Ibl::decode(path, 16384);
  CHECK(image.ok());
  CHECK(image.hdr);
  CHECK_EQ(image.width, Ibl::kMaxDecodedWidth);
  CHECK_EQ(image.height, 32); // blocks of 2
}
