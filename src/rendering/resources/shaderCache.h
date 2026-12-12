#pragma once
// On-disk OpenGL program binary cache (where GL_NUM_PROGRAM_BINARY_FORMATS > 0).
// Keyed by the final preprocessed source text of both stages plus GL vendor/renderer/version and cache format version.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ShaderCache {

constexpr uint32_t kMagic = 0x53484243u; // "SHBC"
constexpr uint32_t kVersion = 2;

struct Entry {
  uint32_t binaryFormat = 0;
  std::vector<uint8_t> binary;
};

// Queries GL_NUM_PROGRAM_BINARY_FORMATS and driver strings on the active GL context.
// Returns the number of supported binary formats (0 on macOS / drivers without binary support).
int detectSupport();
int binaryFormatCount();

// Enables or disables the disk cache (--no-shader-cache and --deterministic set this to false).
void setEnabled(bool enabled);
bool enabled();

// True when the cache is enabled AND the active GL context supports at least one program binary format.
bool active();

// Driver strings captured during detectSupport() (empty before detection).
const std::string &glVendor();
const std::string &glRenderer();
const std::string &glVersion();

// Builds the full cache key from the final source text of both stages plus GL identity and cache format version.
std::string makeKey(std::string_view vertexSource, std::string_view fragmentSource, std::string_view vendor,
                    std::string_view renderer, std::string_view version);

// Maps a cache key to <cacheRoot>/shaders/<fnv1a-hash>.bin.
std::string entryPathForKey(const std::string &key);

// Reads and validates a binary cache file (magic, version, key hash, format, payload hash, length, payload).
// Touches the file mtime on a valid hit; deletes the entry on corruption/mismatch and returns false.
bool readEntry(const std::string &path, std::string_view expectedKey, Entry &out);

// Atomically writes a binary cache file via a process+thread unique temp file and rename.
bool writeEntry(const std::string &path, std::string_view key, uint32_t binaryFormat,
                const std::vector<uint8_t> &binary);

// Deletes leftover *.tmp files, removes .bin entries older than maxAgeDays, and trims oldest .bin files above maxBytes.
void pruneCache(const std::string &dir = {}, int maxAgeDays = 30, uint64_t maxBytes = 64ull * 1024ull * 1024ull);

// Removes a cache entry from disk if present (ignores errors).
void removeEntry(const std::string &path);

} // namespace ShaderCache
