#pragma once
// Compiled shaders (SPIR-V) kept on disk, so only the first run, or the first after an edit, compiles them. An entry
// is found by everything that went into it: the text of the shader and of what it includes, and its defines.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ShaderCache {

constexpr uint32_t kMagic = 0x53484243u; // "SHBC"
constexpr uint32_t kVersion = 3;         // raise it when the compiler or its options change

// --no-shader-cache and --deterministic turn it off
void setEnabled(bool enabled);
bool enabled();

// The texts a shader is made of, kept apart from each other
std::string makeKey(const std::vector<std::string_view> &texts);

// Maps a cache key to <cacheRoot>/shaders/<fnv1a-hash>.bin.
std::string entryPathForKey(const std::string &key);

// Reads and checks an entry; a damaged one, or another key's, is deleted. A good one is marked as just used.
bool readEntry(const std::string &path, std::string_view expectedKey, std::vector<uint32_t> &spirv);
// Whole or not at all, whoever else is writing it
bool writeEntry(const std::string &path, std::string_view key, const std::vector<uint32_t> &spirv);

// Deletes leftover *.tmp files, removes .bin entries older than maxAgeDays, and trims oldest .bin files above maxBytes.
void pruneCache(const std::string &dir = {}, int maxAgeDays = 30, uint64_t maxBytes = 64ull * 1024ull * 1024ull);

// Removes a cache entry from disk if present (ignores errors).
void removeEntry(const std::string &path);

} // namespace ShaderCache
