#include "rendering/resources/textureUploader.h"

#include "foundation/logger.h"
#include "gpu/gpu.h"
#include "rendering/resources/textureProcessing.h"

#include <algorithm>
#include <deque>

namespace {

// Levels up to this many bytes in total are sent when the texture is created (a 256x256 RGBA chain is ~350 KB)
constexpr size_t kImmediateBytes = 512 * 1024;

struct Level {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> data;
};

struct Job {
  gpu::Texture texture;
  gpu::Format format = gpu::Format::RGBA8;
  std::vector<Level> levels; // level 0 first
  int level = 0;             // the level being sent; the smaller ones after it are complete
  int row = 0;               // next pixel row of that level (a multiple of 4 when compressed)
};

std::deque<Job> g_jobs;

// Sends rows of the current level until the level is done or `budget` runs out; returns the bytes sent
size_t sendRows(Job &job, size_t budget) {
  Level &level = job.levels[static_cast<size_t>(job.level)];
  // One band: a pixel row, or a row of 4x4 blocks when compressed
  const int bandRows = gpu::isCompressed(job.format) ? 4 : 1;
  const size_t bandBytes = gpu::bytesOf(job.format, level.width, bandRows);
  const int bandsLeft = (level.height - job.row + bandRows - 1) / bandRows;
  const int bands = std::clamp(static_cast<int>(budget / bandBytes), 1, bandsLeft);
  const int rows = std::min(bands * bandRows, level.height - job.row);
  const size_t bytes = static_cast<size_t>(bands) * bandBytes;
  gpu::upload(job.texture, level.data.data() + static_cast<size_t>(job.row / bandRows) * bandBytes, bytes, job.level, 0,
              job.row, rows);
  job.row += rows;
  return bytes;
}

// Moves to the next (larger) level once one is complete; returns true when all are sent
bool nextLevel(Job &job) {
  Level &level = job.levels[static_cast<size_t>(job.level)];
  if (job.row < level.height)
    return false;
  std::vector<uint8_t>().swap(level.data); // sent; free the memory now
  --job.level;
  job.row = 0;
  return job.level < 0;
}

gpu::Texture magentaTexture() {
  gpu::TextureDesc desc;
  desc.name = "missing texture";
  const gpu::Texture texture = gpu::createTexture(desc);
  const uint8_t color[4] = {255, 0, 255, 255};
  gpu::upload(texture, color, sizeof(color));
  return texture;
}

} // namespace

namespace TextureUploader {

gpu::Texture upload(DecodedImage image) {
  if (!image.compressed() && image.mipmaps.empty())
    TextureProcessing::prepare(image);
  if (image.empty() || image.width <= 0 || image.height <= 0 || (!image.compressed() && image.channels != 4))
    return magentaTexture();

  Job job;
  job.format = image.compressed() ? image.compressedFormat : gpu::Format::RGBA8;
  int width = image.width, height = image.height;
  auto addLevel = [&](std::vector<uint8_t> &&data) {
    job.levels.push_back(Level{width, height, std::move(data)});
    width = std::max(width / 2, 1);
    height = std::max(height / 2, 1);
  };
  if (image.compressed()) {
    for (auto &level : image.compressedLevels)
      addLevel(std::move(level));
  } else {
    addLevel(std::move(image.pixels));
    for (auto &level : image.mipmaps)
      addLevel(std::move(level));
  }

  // Every level must hold the bytes its size needs (a damaged cache entry may not)
  for (size_t i = 0; i < job.levels.size(); ++i) {
    const Level &level = job.levels[i];
    if (level.data.size() < gpu::bytesOf(job.format, level.width, level.height)) {
      LOG_W("[Texture] Level %zu of a %dx%d image has %zu bytes, fewer than its size needs; not uploaded", i,
            image.width, image.height, level.data.size());
      return magentaTexture();
    }
  }

  // Larger than the GPU takes: from the first level that fits
  const int maxSize = gpu::limits().maxTextureSize;
  const auto fits = [maxSize](const Level &level) { return level.width <= maxSize && level.height <= maxSize; };
  const auto first = std::find_if(job.levels.begin(), job.levels.end(), fits);
  if (first == job.levels.end()) {
    LOG_W("[Texture] A %dx%d image is over the GPU's %d limit and has no smaller level; not uploaded", image.width,
          image.height, maxSize);
    return magentaTexture();
  }
  if (first != job.levels.begin())
    LOG_W("[Texture] A %dx%d image is over the GPU's %d limit; uploaded at %dx%d", image.width, image.height, maxSize,
          first->width, first->height);
  job.levels.erase(job.levels.begin(), first);

  gpu::TextureDesc desc;
  desc.format = job.format;
  desc.width = job.levels[0].width;
  desc.height = job.levels[0].height;
  desc.levels = static_cast<int>(job.levels.size());
  desc.name = "image";
  job.texture = gpu::createTexture(desc);
  if (!job.texture)
    return magentaTexture();
  job.level = desc.levels - 1;

  // The small levels now, so the texture can be drawn this frame; the larger ones follow
  size_t sent = 0;
  while (job.level >= 0 && sent + job.levels[static_cast<size_t>(job.level)].data.size() <= kImmediateBytes) {
    sent += sendRows(job, job.levels[static_cast<size_t>(job.level)].data.size());
    nextLevel(job);
  }
  gpu::setFirstLevel(job.texture, job.level + 1);
  const gpu::Texture texture = job.texture;
  if (job.level >= 0)
    g_jobs.push_back(std::move(job));
  return texture;
}

void pump(size_t budgetBytes) {
  size_t sent = 0;
  // One texture at a time, oldest first, so each sharpens as soon as possible
  while (!g_jobs.empty() && sent < budgetBytes) {
    Job &job = g_jobs.front();
    const int level = job.level;
    sent += sendRows(job, budgetBytes - sent);
    const bool complete = nextLevel(job);
    if (job.level != level)
      gpu::setFirstLevel(job.texture, level);
    if (complete)
      g_jobs.pop_front();
  }
}

void cancel(gpu::Texture texture) {
  g_jobs.erase(
      std::remove_if(g_jobs.begin(), g_jobs.end(), [texture](const Job &job) { return job.texture == texture; }),
      g_jobs.end());
}

size_t pendingCount() { return g_jobs.size(); }

} // namespace TextureUploader
