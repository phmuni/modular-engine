// Mip generation, compression (stb_dxt) and the compressed texture cache.

#include "rendering/resources/textureProcessing.h"

#include "foundation/config.h"
#include "foundation/fileCache.h"
#include "foundation/logger.h"
#include "gpu/gpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <stb_dxt/stb_dxt.h>
#include <thread>
#include <type_traits>

namespace {

constexpr char kMagic[8] = {'T', 'E', 'X', 'C', 'A', 'C', 'H', 'E'};
// Bump when the encoder, mip filter or layout changes, so textures are converted again
constexpr uint32_t kVersion = 3;

// Halves an 8-bit image with a 2x2 box filter (a 1-pixel side stays 1)
std::vector<uint8_t> halve(const std::vector<uint8_t> &source, int width, int height, int channels, int &outWidth,
                           int &outHeight) {
  outWidth = std::max(width / 2, 1);
  outHeight = std::max(height / 2, 1);
  std::vector<uint8_t> result(static_cast<size_t>(outWidth) * outHeight * channels);
  for (int y = 0; y < outHeight; ++y) {
    const int y0 = std::min(y * 2, height - 1), y1 = std::min(y * 2 + 1, height - 1);
    for (int x = 0; x < outWidth; ++x) {
      const int x0 = std::min(x * 2, width - 1), x1 = std::min(x * 2 + 1, width - 1);
      for (int c = 0; c < channels; ++c) {
        auto at = [&](int px, int py) { return source[(static_cast<size_t>(py) * width + px) * channels + c]; };
        const int sum = at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1);
        result[(static_cast<size_t>(y) * outWidth + x) * channels + c] = static_cast<uint8_t>((sum + 2) / 4);
      }
    }
  }
  return result;
}

// One level to BC1 (RGB, 8 bytes per 4x4 block), BC3 (RGBA, 16 bytes) or BC5 (the red and green channels, 16 bytes);
// edge blocks repeat the last row/column. Rows of blocks are split across threads: an 8K texture is 4 million blocks.
std::vector<uint8_t> compressLevel(const std::vector<uint8_t> &pixels, int width, int height, int channels,
                                   gpu::Format format) {
  const bool alpha = format == gpu::Format::BC3;
  const bool twoChannels = format == gpu::Format::BC5;
  const int blocksX = (width + 3) / 4, blocksY = (height + 3) / 4;
  std::vector<uint8_t> output(gpu::bytesOf(format, width, height));
  const size_t blockBytes = output.size() / (static_cast<size_t>(blocksX) * blocksY);

  auto compressRows = [&](int firstRow, int lastRow) {
    unsigned char block[64];
    for (int by = firstRow; by < lastRow; ++by) {
      for (int bx = 0; bx < blocksX; ++bx) {
        const int stride = twoChannels ? 2 : 4;
        for (int py = 0; py < 4; ++py) {
          const int y = std::min(by * 4 + py, height - 1);
          for (int px = 0; px < 4; ++px) {
            const int x = std::min(bx * 4 + px, width - 1);
            const uint8_t *source = &pixels[(static_cast<size_t>(y) * width + x) * channels];
            unsigned char *target = &block[(py * 4 + px) * stride];
            target[0] = source[0];
            target[1] = source[1];
            if (!twoChannels) {
              target[2] = source[2];
              target[3] = alpha ? source[3] : 255;
            }
          }
        }
        unsigned char *destination = &output[(static_cast<size_t>(by) * blocksX + bx) * blockBytes];
        if (twoChannels)
          stb_compress_bc5_block(destination, block);
        else
          stb_compress_dxt_block(destination, block, alpha ? 1 : 0, STB_DXT_NORMAL);
      }
    }
  };

  const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, blocksY);
  if (threads == 1 || blocksY < 64) {
    compressRows(0, blocksY);
    return output;
  }
  std::vector<std::future<void>> workers;
  const int rowsPerThread = (blocksY + threads - 1) / threads;
  for (int first = 0; first < blocksY; first += rowsPerThread)
    workers.push_back(std::async(std::launch::async, compressRows, first, std::min(first + rowsPerThread, blocksY)));
  for (auto &worker : workers)
    worker.get();
  return output;
}

std::string entryPath(const std::string &key) { return FileCache::entryPath("textures", key, ".tex"); }

bool readCached(const std::string &key, const std::string &sourceFile, DecodedImage &image) {
  FileCache::FileStamp current;
  if (!FileCache::stampOf(sourceFile, current))
    return false;
  FileCache::Reader reader(entryPath(key));
  if (!reader)
    return false;

  char magic[8];
  uint32_t version = 0;
  FileCache::FileStamp stored;
  std::string storedKey;
  int32_t width = 0, height = 0, channels = 0;
  gpu::Format format = gpu::Format::None;
  uint32_t levels = 0;
  if (!reader.value(magic) || std::memcmp(magic, kMagic, sizeof(magic)) != 0 || !reader.value(version) ||
      version != kVersion || !reader.value(stored) || !(stored == current) || !reader.string(storedKey) ||
      storedKey != key || !reader.value(width) || !reader.value(height) || !reader.value(channels) ||
      !reader.value(format) || !reader.value(levels) || levels == 0 || levels > 32 || width <= 0 || height <= 0 ||
      width > 65536 || height > 65536 || !gpu::isCompressed(format))
    return false;

  DecodedImage loaded;
  loaded.width = width;
  loaded.height = height;
  loaded.channels = channels;
  loaded.compressedFormat = format;
  loaded.compressedLevels.resize(levels);
  // Each level holds exactly its 4x4 blocks; anything else is a damaged entry, decoded again from the source
  int levelWidth = width, levelHeight = height;
  for (auto &level : loaded.compressedLevels) {
    if (!reader.array(level) || level.size() != gpu::bytesOf(format, levelWidth, levelHeight))
      return false;
    levelWidth = std::max(levelWidth / 2, 1);
    levelHeight = std::max(levelHeight / 2, 1);
  }
  image = std::move(loaded);
  return true;
}

void writeCached(const std::string &key, const std::string &sourceFile, const DecodedImage &image) {
  FileCache::FileStamp stamp;
  if (!image.compressed() || !FileCache::stampOf(sourceFile, stamp))
    return;
  FileCache::Writer writer(entryPath(key));
  writer.value(kMagic);
  writer.value(kVersion);
  writer.value(stamp);
  writer.string(key); // guards against two keys sharing a hash
  writer.value(static_cast<int32_t>(image.width));
  writer.value(static_cast<int32_t>(image.height));
  writer.value(static_cast<int32_t>(image.channels));
  writer.value(image.compressedFormat);
  writer.value(static_cast<uint32_t>(image.compressedLevels.size()));
  for (const auto &level : image.compressedLevels)
    writer.array(level);
  if (!writer.commit())
    LOG_W("[Texture] Could not cache %s", key.c_str());
}

} // namespace

namespace TextureProcessing {

namespace {
// The format an image is compressed to, or None to leave it as RGBA
gpu::Format compressedFormatFor(const DecodedImage &image) {
  // Data textures keep every channel exact: BC1/BC3 quantize each block's colors and mix the channels
  if (!EngineConfig::COMPRESS_TEXTURES || !gpu::limits().compressedTextures || image.kind == TextureKind::Data)
    return gpu::Format::None;
  if (image.kind == TextureKind::Normal)
    return gpu::Format::BC5;
  return image.channels == 4 ? gpu::Format::BC3 : gpu::Format::BC1;
}

// With fewer channels than it takes for a color: gray (1), gray and alpha (2) or RGB (3), to RGBA
std::vector<uint8_t> widened(const std::vector<uint8_t> &source, int channels) {
  const size_t pixels = source.size() / static_cast<size_t>(channels);
  std::vector<uint8_t> rgba(pixels * 4);
  for (size_t i = 0; i < pixels; ++i) {
    const uint8_t *from = &source[i * static_cast<size_t>(channels)];
    uint8_t *to = &rgba[i * 4];
    to[0] = from[0];
    to[1] = channels >= 3 ? from[1] : from[0];
    to[2] = channels >= 3 ? from[2] : from[0];
    to[3] = channels == 2 ? from[1] : 255;
  }
  return rgba;
}

std::string cacheKey(const std::string &key, TextureKind kind) {
  return kind == TextureKind::Normal ? key + "#normal" : kind == TextureKind::Data ? key + "#data" : key;
}
} // namespace

void prepare(DecodedImage &image) {
  if (image.empty() || image.compressed() || image.channels < 1 || image.channels > 4)
    return;
  const gpu::Format format = compressedFormatFor(image);
  // (RGB is compressed as it is: an alpha would take it to BC3)
  if (image.channels < 3 || (image.channels == 3 && format == gpu::Format::None)) {
    image.pixels = widened(image.pixels, image.channels);
    image.channels = 4;
  }

  image.mipmaps.clear();
  int width = image.width, height = image.height;
  const std::vector<uint8_t> *previous = &image.pixels;
  while (width > 1 || height > 1) {
    int nextWidth = 0, nextHeight = 0;
    image.mipmaps.push_back(halve(*previous, width, height, image.channels, nextWidth, nextHeight));
    previous = &image.mipmaps.back();
    width = nextWidth;
    height = nextHeight;
  }
  if (format == gpu::Format::None)
    return;

  image.compressedFormat = format;
  width = image.width;
  height = image.height;
  image.compressedLevels.push_back(compressLevel(image.pixels, width, height, image.channels, format));
  for (const auto &mip : image.mipmaps) {
    width = std::max(width / 2, 1);
    height = std::max(height / 2, 1);
    image.compressedLevels.push_back(compressLevel(mip, width, height, image.channels, format));
  }
  image.pixels = {};
  image.mipmaps = {};
}

namespace {
// One 2x2 box-filter halving of `source`
template <typename T> std::vector<T> halved(const T *source, int &width, int &height, int channels) {
  const int outWidth = std::max(width / 2, 1), outHeight = std::max(height / 2, 1);
  const auto at = [&](int x, int y, int c) {
    return static_cast<double>(source[(static_cast<size_t>(y) * width + x) * channels + c]);
  };
  std::vector<T> result(static_cast<size_t>(outWidth) * outHeight * channels);
  for (int y = 0; y < outHeight; ++y) {
    const int y0 = std::min(y * 2, height - 1), y1 = std::min(y * 2 + 1, height - 1);
    for (int x = 0; x < outWidth; ++x) {
      const int x0 = std::min(x * 2, width - 1), x1 = std::min(x * 2 + 1, width - 1);
      for (int c = 0; c < channels; ++c) {
        double average = (at(x0, y0, c) + at(x1, y0, c) + at(x0, y1, c) + at(x1, y1, c)) / 4.0;
        if constexpr (std::is_integral_v<T>)
          average = std::round(average);
        result[(static_cast<size_t>(y) * outWidth + x) * channels + c] = static_cast<T>(average);
      }
    }
  }
  width = outWidth;
  height = outHeight;
  return result;
}
} // namespace

template <typename T> int shrinkToFit(std::vector<T> &pixels, int &width, int &height, int channels, int maxSize) {
  if (maxSize < 1 || channels < 1 || width < 1 || height < 1 ||
      pixels.size() < static_cast<size_t>(width) * height * channels)
    return 0;
  int halvings = 0;
  for (; width > maxSize || height > maxSize; ++halvings)
    pixels = halved(pixels.data(), width, height, channels);
  return halvings;
}

template <typename T> std::vector<T> shrunkToFit(const T *pixels, int &width, int &height, int channels, int maxSize) {
  if (!pixels || maxSize < 1 || channels < 1 || width < 1 || height < 1 || (width <= maxSize && height <= maxSize))
    return {};
  std::vector<T> result = halved(pixels, width, height, channels);
  shrinkToFit(result, width, height, channels, maxSize);
  return result;
}

template int shrinkToFit(std::vector<uint8_t> &, int &, int &, int, int);
template int shrinkToFit(std::vector<float> &, int &, int &, int, int);
template std::vector<uint8_t> shrunkToFit(const uint8_t *, int &, int &, int, int);
template std::vector<float> shrunkToFit(const float *, int &, int &, int, int);

bool loadCached(const std::string &key, const std::string &sourceFile, TextureKind kind, DecodedImage &image) {
  if (!readCached(cacheKey(key, kind), sourceFile, image))
    return false;
  image.kind = kind;
  return true;
}

DecodedImage load(const std::string &key, const std::string &sourceFile, TextureKind kind,
                  const std::function<DecodedImage()> &decode) {
  DecodedImage image;
  if (loadCached(key, sourceFile, kind, image))
    return image;

  image = decode();
  image.kind = kind;
  // Normals need three channels; a grayscale "normal map" is a height map, which would light as tilted garbage
  if (kind == TextureKind::Normal && !image.empty() && image.channels < 3) {
    LOG_W("[Texture] %s is grayscale, probably a height map; it is not used as a normal map", key.c_str());
    DecodedImage none;
    none.kind = kind;
    return none;
  }
  prepare(image);
  if (image.compressed())
    writeCached(cacheKey(key, kind), sourceFile, image);
  return image;
}

} // namespace TextureProcessing
