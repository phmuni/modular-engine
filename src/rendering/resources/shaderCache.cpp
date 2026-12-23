#include "rendering/resources/shaderCache.h"
#include "foundation/fileCache.h"
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace ShaderCache {
namespace {
bool g_enabled = true;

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

void setEnabled(bool enabled) { g_enabled = enabled; }

bool enabled() { return g_enabled; }

std::string makeKey(const std::vector<std::string_view> &texts) {
  std::string key = "v" + std::to_string(kVersion) + "\n";
  for (std::string_view text : texts) {
    key += std::to_string(text.size());
    key += ':';
    key += text;
    key += '\n';
  }
  return key;
}

std::string entryPathForKey(const std::string &key) { return FileCache::entryPath("shaders", key, ".bin"); }

bool readEntry(const std::string &path, std::string_view expectedKey, std::vector<uint32_t> &spirv) {
  spirv.clear();
  {
    FileCache::Reader reader(path);
    if (!reader)
      return false;
    uint32_t magic = 0, version = 0;
    uint64_t keyHash = 0, contentHash = 0;
    std::vector<uint32_t> content;
    uint8_t extra = 0;
    if (reader.value(magic) && magic == kMagic && reader.value(version) && version == kVersion &&
        reader.value(keyHash) && keyHash == hashKey(expectedKey) && reader.value(contentHash) &&
        reader.array(content) && !content.empty() && !reader.value(extra) &&
        contentHash == hashBytes(content.data(), content.size() * sizeof(uint32_t)))
      spirv = std::move(content);
  }
  // Removed once the reader has closed it: Windows does not delete a file that is still open
  if (spirv.empty()) {
    removeEntry(path);
    return false;
  }
  std::error_code ec;
  std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
  return true;
}

bool writeEntry(const std::string &path, std::string_view key, const std::vector<uint32_t> &spirv) {
  if (spirv.empty())
    return false;
  FileCache::Writer writer(path);
  writer.value(kMagic);
  writer.value(kVersion);
  writer.value(hashKey(key));
  writer.value(hashBytes(spirv.data(), spirv.size() * sizeof(uint32_t)));
  writer.array(spirv);
  return writer.commit();
}

void pruneCache(const std::string &dir, int maxAgeDays, uint64_t maxBytes) {
  const std::filesystem::path folder =
      dir.empty() ? std::filesystem::path(FileCache::cacheRoot() + "shaders") : std::filesystem::path(dir);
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
