// On-disk OpenGL program binary cache implementation (see shaderCache.h).

#include "rendering/resources/shaderCache.h"
#include "foundation/core/fileCache.h"
#include "foundation/core/logger.h"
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

bool readEntry(const std::string &path, Entry &out) {
  out = {};
  FileCache::Reader reader(path);
  if (!reader)
    return false;
  uint32_t magic = 0;
  uint32_t version = 0;
  uint32_t format = 0;
  std::vector<uint8_t> binary;
  if (!reader.value(magic) || magic != kMagic)
    return false;
  if (!reader.value(version) || version != kVersion)
    return false;
  if (!reader.value(format))
    return false;
  if (!reader.array(binary) || binary.empty())
    return false;
  // Reject files with unexpected trailing bytes
  uint8_t extra = 0;
  if (reader.value(extra))
    return false;
  out.binaryFormat = format;
  out.binary = std::move(binary);
  return true;
}

bool writeEntry(const std::string &path, uint32_t binaryFormat, const std::vector<uint8_t> &binary) {
  if (binary.empty())
    return false;
  FileCache::Writer writer(path);
  writer.value(kMagic);
  writer.value(kVersion);
  writer.value(binaryFormat);
  writer.array(binary);
  return writer.commit();
}

void removeEntry(const std::string &path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

} // namespace ShaderCache
