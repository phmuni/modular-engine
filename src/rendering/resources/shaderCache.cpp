// On-disk OpenGL program binary cache implementation (see shaderCache.h).

#include "rendering/resources/shaderCache.h"
#include "foundation/core/fileCache.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <glad/glad.h>

namespace ShaderCache {
namespace {
bool g_enabled = true;
int g_binaryFormats = 0;
bool g_detected = false;
std::string g_vendor;
std::string g_renderer;
std::string g_version;

std::string safeGlString(GLenum name) {
  const GLubyte *str = glGetString(name);
  return str ? reinterpret_cast<const char *>(str) : std::string();
}

uint64_t hashBytes(const void *data, size_t size) {
  const auto *bytes = static_cast<const uint8_t *>(data);
  uint64_t hash = 1469598103934665603ull; // 64-bit FNV-1a
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  return hash;
}

uint64_t hashKey(std::string_view key) { return hashBytes(key.data(), key.size()); }
} // namespace

int detectSupport() {
  GLint formats = 0;
  glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
  if (formats < 0 || !glProgramBinary || !glGetProgramBinary)
    formats = 0;
  g_binaryFormats = static_cast<int>(formats);
  g_vendor = safeGlString(GL_VENDOR);
  g_renderer = safeGlString(GL_RENDERER);
  g_version = safeGlString(GL_VERSION);
  g_detected = true;
  if (g_enabled)
    pruneCache();
  LOG_D("[Shaders] GL_NUM_PROGRAM_BINARY_FORMATS = %d (cache %s)", g_binaryFormats,
        active() ? "active" : (g_binaryFormats == 0 ? "unsupported" : "disabled"));
  return g_binaryFormats;
}

int binaryFormatCount() { return g_binaryFormats; }

void setEnabled(bool enabled) { g_enabled = enabled; }

bool enabled() { return g_enabled; }

bool active() { return g_enabled && g_detected && g_binaryFormats > 0; }

const std::string &glVendor() { return g_vendor; }
const std::string &glRenderer() { return g_renderer; }
const std::string &glVersion() { return g_version; }

std::string makeKey(std::string_view vertexSource, std::string_view fragmentSource, std::string_view vendor,
                    std::string_view renderer, std::string_view version) {
  std::string key;
  key.reserve(64 + vendor.size() + renderer.size() + version.size() + vertexSource.size() + fragmentSource.size());
  auto appendField = [&](std::string_view field) {
    key += std::to_string(field.size());
    key.push_back(':');
    key.append(field);
    key.push_back('\n');
  };
  key += "v";
  key += std::to_string(kVersion);
  key.push_back('\n');
  appendField(vendor);
  appendField(renderer);
  appendField(version);
  appendField(vertexSource);
  appendField(fragmentSource);
  return key;
}

std::string entryPathForKey(const std::string &key) { return FileCache::entryPath("shaders", key, ".bin"); }

bool readEntry(const std::string &path, std::string_view expectedKey, Entry &out) {
  out = {};
  bool bad = false;
  {
    FileCache::Reader reader(path);
    if (!reader)
      return false;
    uint32_t magic = 0;
    uint32_t version = 0;
    uint64_t keyHash = 0;
    uint32_t format = 0;
    uint64_t payloadHash = 0;
    std::vector<uint8_t> binary;
    uint8_t extra = 0;
    const bool ok = reader.value(magic) && magic == kMagic && reader.value(version) && version == kVersion &&
                    reader.value(keyHash) && keyHash == hashKey(expectedKey) && reader.value(format) &&
                    reader.value(payloadHash) && reader.array(binary) && !binary.empty() && !reader.value(extra) &&
                    payloadHash == hashBytes(binary.data(), binary.size());
    if (ok) {
      out.binaryFormat = format;
      out.binary = std::move(binary);
    }
    bad = !ok;
  }
  // Removed once the reader has closed it: Windows does not delete a file that is still open
  if (bad) {
    removeEntry(path);
    return false;
  }
  std::error_code ec;
  std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
  return true;
}

bool writeEntry(const std::string &path, std::string_view key, uint32_t binaryFormat,
                const std::vector<uint8_t> &binary) {
  if (binary.empty())
    return false;
  FileCache::Writer writer(path);
  writer.value(kMagic);
  writer.value(kVersion);
  writer.value(hashKey(key));
  writer.value(binaryFormat);
  writer.value(hashBytes(binary.data(), binary.size()));
  writer.array(binary);
  return writer.commit();
}

void pruneCache(const std::string &dir, int maxAgeDays, uint64_t maxBytes) {
  const std::filesystem::path folder = dir.empty() ? std::filesystem::path(FileCache::cacheRoot() + "shaders")
                                                   : std::filesystem::path(dir);
  std::error_code ec;
  if (!std::filesystem::exists(folder, ec) || !std::filesystem::is_directory(folder, ec))
    return;

  struct KeptEntry {
    std::filesystem::path path;
    std::filesystem::file_time_type mtime;
    uint64_t size = 0;
  };
  std::vector<KeptEntry> kept;
  uint64_t totalBytes = 0;
  const auto now = std::filesystem::file_time_type::clock::now();
  const auto maxAge = std::chrono::hours(24 * std::max(maxAgeDays, 0));

  for (const auto &entry : std::filesystem::directory_iterator(folder, ec)) {
    if (ec)
      break;
    std::error_code fileEc;
    if (!entry.is_regular_file(fileEc) || fileEc)
      continue;
    const std::filesystem::path path = entry.path();
    const std::string ext = path.extension().string();
    if (ext != ".bin" && ext != ".tmp")
      continue;
    const auto mtime = entry.last_write_time(fileEc);
    if (fileEc)
      continue;
    if (ext == ".tmp") {
      // Left by a crash between write and rename; a younger one may be another running engine's write in progress
      if (now > mtime && (now - mtime) > std::chrono::hours(1))
        std::filesystem::remove(path, fileEc);
      continue;
    }
    if (maxAgeDays >= 0 && now > mtime && (now - mtime) > maxAge) {
      std::filesystem::remove(path, fileEc);
      continue;
    }
    const uint64_t size = entry.file_size(fileEc);
    if (fileEc)
      continue;
    totalBytes += size;
    kept.push_back({path, mtime, size});
  }

  if (totalBytes > maxBytes) {
    std::sort(kept.begin(), kept.end(), [](const KeptEntry &a, const KeptEntry &b) { return a.mtime < b.mtime; });
    for (const KeptEntry &item : kept) {
      if (totalBytes <= maxBytes)
        break;
      std::error_code rmEc;
      std::filesystem::remove(item.path, rmEc);
      if (!rmEc)
        totalBytes = totalBytes > item.size ? totalBytes - item.size : 0;
    }
  }
}

void removeEntry(const std::string &path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

} // namespace ShaderCache
