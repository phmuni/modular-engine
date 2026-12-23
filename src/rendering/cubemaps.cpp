// Cubemaps at run time: the baked files, the cube map array and the per-draw selection (see
// cubemaps.h).

#include "rendering/cubemaps.h"

#include "components/hidden.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include "rendering/resources/pixelUpload.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
constexpr char kMagic[4] = {'M', 'E', 'P', 'B'};
constexpr uint32_t kVersion = 1;

struct FileHeader {
  char magic[4];
  uint32_t version;
  uint32_t resolution;
  uint32_t baseSize;
  uint32_t levels;
  uint32_t reserved;
  uint64_t hash;
  float sh[27];
  uint32_t padding;
};
// Written as it is in memory: every field is 4 or 8 bytes, so there is no padding to differ between compilers
static_assert(sizeof(FileHeader) == 144, "no implicit padding");

uint64_t hashBytes(const void *data, size_t size, uint64_t hash) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }
  return hash;
}

double millisecondsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

int levelSize(int level) { return std::max(Ibl::kPrefilterSize >> level, 1); }
} // namespace

size_t ProbeData::texelCount() {
  size_t texels = 0;
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level)
    texels += static_cast<size_t>(levelSize(level)) * levelSize(level) * 6 * 3;
  return texels;
}

uint64_t probeHash(const glm::vec3 &position, const Cubemap &probe, const std::string &skyPath) {
  uint64_t hash = 1469598103934665603ull;
  const float values[6] = {position.x, position.y, position.z, probe.size.x, probe.size.y, probe.size.z};
  hash = hashBytes(values, sizeof(values), hash);
  const int resolution = Cubemap::clampResolution(probe.resolution);
  hash = hashBytes(&resolution, sizeof(resolution), hash);
  if (!skyPath.empty())
    hash = hashBytes(skyPath.data(), skyPath.size(), hash);
  return hash;
}

bool writeProbeFile(const std::string &path, const ProbeData &data) {
  if (!data.valid())
    return false;
  std::error_code error;
  const std::filesystem::path file(path);
  if (file.has_parent_path())
    std::filesystem::create_directories(file.parent_path(), error);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out)
    return false;
  FileHeader header{};
  std::memcpy(header.magic, kMagic, 4);
  header.version = kVersion;
  header.resolution = static_cast<uint32_t>(data.resolution);
  header.baseSize = static_cast<uint32_t>(Ibl::kPrefilterSize);
  header.levels = static_cast<uint32_t>(Ibl::kPrefilterLevels);
  header.hash = data.hash;
  for (int i = 0; i < 9; ++i) {
    header.sh[i * 3] = data.sh[i].x;
    header.sh[i * 3 + 1] = data.sh[i].y;
    header.sh[i * 3 + 2] = data.sh[i].z;
  }
  out.write(reinterpret_cast<const char *>(&header), sizeof(header));
  out.write(reinterpret_cast<const char *>(data.texels.data()),
            static_cast<std::streamsize>(data.texels.size() * sizeof(uint16_t)));
  return static_cast<bool>(out);
}

ProbeFileResult readProbeFile(const std::string &path, ProbeData &data, std::string &why) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return ProbeFileResult::Missing;
  FileHeader header{};
  in.read(reinterpret_cast<char *>(&header), sizeof(header));
  if (!in || std::memcmp(header.magic, kMagic, 4) != 0) {
    why = "not a probe file";
    return ProbeFileResult::Invalid;
  }
  if (header.version != kVersion) {
    why = "version " + std::to_string(header.version) + ", this engine reads " + std::to_string(kVersion);
    return ProbeFileResult::Invalid;
  }
  if (header.baseSize != static_cast<uint32_t>(Ibl::kPrefilterSize) ||
      header.levels != static_cast<uint32_t>(Ibl::kPrefilterLevels)) {
    why = "made for other cube map sizes";
    return ProbeFileResult::Invalid;
  }
  ProbeData loaded;
  loaded.resolution = static_cast<int>(header.resolution);
  loaded.hash = header.hash;
  for (int i = 0; i < 9; ++i)
    loaded.sh[i] = glm::vec3(header.sh[i * 3], header.sh[i * 3 + 1], header.sh[i * 3 + 2]);
  loaded.texels.resize(ProbeData::texelCount());
  in.read(reinterpret_cast<char *>(loaded.texels.data()),
          static_cast<std::streamsize>(loaded.texels.size() * sizeof(uint16_t)));
  if (!in || in.gcount() != static_cast<std::streamsize>(loaded.texels.size() * sizeof(uint16_t))) {
    why = "the file is cut short";
    return ProbeFileResult::Invalid;
  }
  data = std::move(loaded);
  return ProbeFileResult::Ok;
}

Cubemaps::FileRead Cubemaps::readFile(const std::string &path) {
  const auto start = std::chrono::steady_clock::now();
  FileRead read;
  read.result = readProbeFile(path, read.data, read.why);
  read.ms = millisecondsSince(start);
  return read;
}

std::vector<uint16_t> Cubemaps::readCube(GLuint cube) {
  std::vector<uint16_t> texels;
  texels.reserve(ProbeData::texelCount());
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previous);
  GLint alignment = 4;
  glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level) {
    const size_t faceHalves = static_cast<size_t>(levelSize(level)) * levelSize(level) * 3;
    for (int face = 0; face < 6; ++face) {
      const size_t at = texels.size();
      texels.resize(at + faceHalves);
      glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGB, GL_HALF_FLOAT, texels.data() + at);
    }
  }
  glPixelStorei(GL_PACK_ALIGNMENT, alignment);
  glBindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(previous));
  return texels;
}

void Cubemaps::update(ComponentManager &componentManager,
                      const std::function<std::string(const glm::vec3 &)> &areaSkyAt) {
  // Probes in the scene now; a slot whose probe is gone is dropped below
  m_reading = 0;
  std::vector<Entity> seen;
  componentManager.forEachComponent<Cubemap>([&](Entity entity, Cubemap &probe) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform)
      return;
    seen.push_back(entity);
    auto found = m_slots.find(entity);
    if (found == m_slots.end())
      found = m_slots.emplace(entity, Slot()).first;
    Slot &slot = found->second;
    slot.active = !componentManager.has<Hidden>(entity);
    slot.center = transform->position;
    slot.hi = probe.size * 0.5f;
    slot.lo = slot.center - slot.hi;
    slot.hi = slot.center + slot.hi;
    slot.blend = std::max(probe.blendDistance, 0.0f);
    slot.intensity = std::max(probe.intensity, 0.0f);
    slot.boxProjection = probe.boxProjection;
    const std::string areaSkyPath = areaSkyAt ? areaSkyAt(transform->position) : std::string();
    slot.currentHash = probeHash(transform->position, probe, areaSkyPath);

    // Its data: from the baked file when it names one that reads, else a capture is wanted. A path already tried and
    // failed (or a capture already asked for) is not tried again until bakedPath changes.
    if (slot.hasData && slot.sourcePath == probe.bakedPath)
      return;
    if (slot.reading && slot.reading->path != probe.bakedPath)
      slot.reading.reset(); // another file by now, or none
    if (!probe.bakedPath.empty() && slot.triedPath != probe.bakedPath) {
      if (!slot.reading) {
        slot.reading = std::make_shared<Reading>();
        slot.reading->path = probe.bakedPath;
        slot.reading->file = std::async(m_spread ? std::launch::async : std::launch::deferred, readFile,
                                        EngineConfig::resolveAsset(probe.bakedPath));
      }
      if (m_spread && slot.reading->file.wait_for(std::chrono::seconds(0)) == std::future_status::timeout) {
        ++m_reading;
        return;
      }
      FileRead read = slot.reading->file.get();
      slot.reading.reset();
      const ProbeFileResult result = read.result;
      const std::string &why = read.why;
      if (result == ProbeFileResult::Ok) {
        m_loadMs = read.ms;
        slot.data = std::move(read.data);
        slot.hasData = true;
        slot.sourcePath = probe.bakedPath;
        slot.triedPath = probe.bakedPath;
        ++slot.revision;
        ++m_fileLoads;
        LOG_I("[Probes] Read %s in %.2f ms", probe.bakedPath.c_str(), m_loadMs);
        return;
      }
      slot.triedPath = probe.bakedPath;
      if (result == ProbeFileResult::Missing)
        LOG_W("[Probes] The baked file %s is missing: capturing the probe when the scene loads instead",
              probe.bakedPath.c_str());
      else
        LOG_W("[Probes] Cannot use the baked file %s (%s): capturing the probe when the scene loads instead",
              probe.bakedPath.c_str(), why.c_str());
      slot.queued = false;
    }
    if (!slot.hasData && !slot.queued) {
      slot.queued = true;
      m_pending.push_back(entity);
      if (probe.bakedPath.empty())
        LOG_I("[Probes] Entity %d has a cubemap that was never baked: capturing it when the scene loads",
              static_cast<int>(entity));
    }
  });

  for (auto it = m_slots.begin(); it != m_slots.end();) {
    if (std::find(seen.begin(), seen.end(), it->first) == seen.end()) {
      it = m_slots.erase(it);
    } else {
      ++it;
    }
  }

  updateArray();
}

std::vector<Entity> Cubemaps::takePendingCaptures() {
  std::vector<Entity> pending;
  pending.swap(m_pending);
  // A probe removed since it was queued, or captured by other means meanwhile, is not captured
  pending.erase(std::remove_if(pending.begin(), pending.end(),
                               [&](Entity e) {
                                 const auto slot = m_slots.find(e);
                                 return slot == m_slots.end() || slot->second.hasData;
                               }),
                pending.end());
  return pending;
}

void Cubemaps::requeueCapture(Entity entity) {
  auto slot = m_slots.find(entity);
  if (slot == m_slots.end() || slot->second.hasData)
    return;
  slot->second.queued = true;
  m_pending.push_back(entity);
}

void Cubemaps::setData(Entity entity, ProbeData data, const std::string &source, bool captured) {
  auto found = m_slots.find(entity);
  if (found == m_slots.end())
    return;
  Slot &slot = found->second;
  slot.data = std::move(data);
  slot.hasData = true;
  slot.queued = false;
  slot.reading.reset();
  slot.sourcePath = source;
  slot.triedPath = source;
  ++slot.revision;
  if (captured)
    ++m_captures;
}

const ProbeData *Cubemaps::data(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData ? &found->second.data : nullptr;
}

bool Cubemaps::isStale(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData && found->second.data.hash != found->second.currentHash;
}

void Cubemaps::shutdown() {
  if (m_array)
    glDeleteTextures(1, &m_array);
  if (m_empty)
    glDeleteTextures(1, &m_empty);
  if (m_nextArray)
    glDeleteTextures(1, &m_nextArray);
  m_array = m_nextArray = m_empty = 0;
  m_sky = m_skyB = nullptr;
  m_skyReflections = m_skyBReflections = 0;
  m_skyRevision = m_skyBRevision = -1;
  m_uploadedSkyRevision = m_uploadedSkyBRevision = -1;
  m_slots.clear();
  m_active.clear();
  m_pending.clear();
  m_layers.clear();
  m_nextLayers.clear();
}

GLuint Cubemaps::texture() {
  if (m_array)
    return m_array;
  if (!m_empty) {
    glGenTextures(1, &m_empty);
    glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, m_empty);
    glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, 0, GL_RGBA16F, 1, 1, 6, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  }
  return m_empty;
}

namespace {
constexpr uint16_t kHalfOne = 0x3C00; // 1.0 as a half float: the alpha of the cubes sent as RGBA
} // namespace

void Cubemaps::uploadLayer(GLuint array, int layer, const ProbeData &data) {
  glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, array);
  GLint alignment = 4;
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  // Sent as RGBA through the upload buffer: a driver handed RGB widens it on the main thread, and a direct copy into
  // an array the GPU is drawing with waits for it (see pixelUpload.h)
  const size_t pixels = data.texels.size() / 3;
  std::vector<uint16_t> rgba(pixels * 4);
  for (size_t i = 0; i < pixels; ++i) {
    rgba[i * 4 + 0] = data.texels[i * 3 + 0];
    rgba[i * 4 + 1] = data.texels[i * 3 + 1];
    rgba[i * 4 + 2] = data.texels[i * 3 + 2];
    rgba[i * 4 + 3] = kHalfOne;
  }
  PixelUpload::stage(rgba.data(), rgba.size() * sizeof(uint16_t));
  size_t offset = 0; // bytes into the upload buffer
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level) {
    const int size = levelSize(level);
    const size_t faceBytes = static_cast<size_t>(size) * size * 4 * sizeof(uint16_t);
    for (int face = 0; face < 6; ++face) {
      glTexSubImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, level, 0, 0, layer * 6 + face, size, size, 1, GL_RGBA, GL_HALF_FLOAT,
                      reinterpret_cast<const void *>(static_cast<uintptr_t>(offset)));
      offset += faceBytes;
    }
  }
  PixelUpload::done();
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
}

void Cubemaps::setSky(const std::vector<uint16_t> *texels, GLuint prefiltered, int revision) {
  const bool had = m_sky != nullptr;
  if ((texels != nullptr) == had && (!texels || revision == m_skyRevision))
    return;
  m_sky = texels;
  m_skyReflections = prefiltered;
  m_skyRevision = revision;
  updateArray();
}

void Cubemaps::setSkyB(const std::vector<uint16_t> *texels, GLuint prefiltered, int revision) {
  const bool had = m_skyB != nullptr;
  if ((texels != nullptr) == had && (!texels || revision == m_skyBRevision))
    return;
  m_skyB = texels;
  m_skyBReflections = prefiltered;
  m_skyBRevision = revision;
  updateArray();
}

void Cubemaps::uploadSkySlot(GLuint array, int irrLayer, int refLayer, const std::vector<uint16_t> *texels,
                             GLuint reflections) {
  glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, array);
  GLint alignment = 4;
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  // As RGBA through the upload buffer, like the probes' cubes: the array may still have their copies queued, and a
  // direct copy into it would wait for them
  const size_t pixels = static_cast<size_t>(Ibl::kIrradianceSize) * Ibl::kIrradianceSize * 6;
  std::vector<uint16_t> rgba(pixels * 4);
  for (size_t i = 0; i < pixels; ++i) {
    rgba[i * 4 + 0] = (*texels)[i * 3 + 0];
    rgba[i * 4 + 1] = (*texels)[i * 3 + 1];
    rgba[i * 4 + 2] = (*texels)[i * 3 + 2];
    rgba[i * 4 + 3] = kHalfOne;
  }
  PixelUpload::stage(rgba.data(), rgba.size() * sizeof(uint16_t));
  const size_t faceBytes = static_cast<size_t>(Ibl::kIrradianceSize) * Ibl::kIrradianceSize * 4 * sizeof(uint16_t);
  for (int face = 0; face < 6; ++face)
    glTexSubImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, kSkyLevel, 0, 0, irrLayer * 6 + face, Ibl::kIrradianceSize,
                    Ibl::kIrradianceSize, 1, GL_RGBA, GL_HALF_FLOAT,
                    reinterpret_cast<const void *>(static_cast<uintptr_t>(face * faceBytes)));
  PixelUpload::done();
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
  // Its reflections, copied from the cube they were made in
  GLint previousRead = 0;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
  GLuint source = 0;
  glGenFramebuffers(1, &source);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level)
    for (int face = 0; face < 6; ++face) {
      glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
                             reflections, level);
      glCopyTexSubImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, level, 0, 0, refLayer * 6 + face, 0, 0, levelSize(level),
                          levelSize(level));
    }
  glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
  glDeleteFramebuffers(1, &source);
}

std::vector<Cubemaps::Layer>::iterator Cubemaps::findLayer(std::vector<Layer> &layers, Entity entity) {
  return std::find_if(layers.begin(), layers.end(), [&](const Layer &layer) { return layer.entity == entity; });
}

GLuint Cubemaps::makeArray(int cubes) {
  GLuint array = 0;
  glGenTextures(1, &array);
  glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY, array);
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level) {
    const int size = levelSize(level);
    glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY, level, GL_RGBA16F, size, size, cubes * 6, 0, GL_RGBA, GL_FLOAT, nullptr);
  }
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY, GL_TEXTURE_MAX_LEVEL, Ibl::kPrefilterLevels - 1);
  return array;
}

bool Cubemaps::usable(const std::vector<uint16_t> *sky) {
  return sky && sky->size() >= static_cast<size_t>(Ibl::kIrradianceSize) * Ibl::kIrradianceSize * 18;
}

void Cubemaps::uploadSkies(GLuint array, int &skyRevision, int &skyBRevision) {
  if (usable(m_sky) && skyRevision != m_skyRevision) {
    uploadSkySlot(array, kSkyLayer, kSkyReflectionLayer, m_sky, m_skyReflections);
    skyRevision = m_skyRevision;
  }
  if (usable(m_skyB) && skyBRevision != m_skyBRevision) {
    uploadSkySlot(array, kSkyBLayer, kSkyBReflectionLayer, m_skyB, m_skyBReflections);
    skyBRevision = m_skyBRevision;
  }
}

// Layers 0/1 are sky slot A, layers 2/3 sky slot B, layer kFirstProbeLayer + i is m_layers[i]
void Cubemaps::updateArray() {
  // How many probes need a cube, the ones still being read included, and whether every cube is as it should be
  size_t count = 0;
  bool settled = !m_nextArray && (!usable(m_sky) || m_uploadedSkyRevision == m_skyRevision) &&
                 (!usable(m_skyB) || m_uploadedSkyBRevision == m_skyBRevision);
  for (const auto &[entity, slot] : m_slots) {
    if (!slot.active || (!slot.hasData && !slot.reading))
      continue;
    ++count;
    if (slot.hasData) {
      const auto at = findLayer(m_layers, entity);
      settled = settled && at != m_layers.end() && at->revision == slot.revision;
    }
  }
  const bool needed = count > 0 || usable(m_sky) || usable(m_skyB);
  settled = settled && needed == (m_array != 0) && (m_spread ? m_layers.size() >= count : m_layers.size() == count);
  if (!settled)
    changeArray(count, needed);
  updateActive();
}

void Cubemaps::changeArray(size_t count, bool needed) {
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP_ARRAY, &previous);
  const auto wanted = [&](Entity entity) {
    const auto slot = m_slots.find(entity);
    return slot != m_slots.end() && slot->second.hasData && slot->second.active;
  };
  for (std::vector<Layer> *layers : {&m_layers, &m_nextLayers})
    for (Layer &layer : *layers)
      if (layer.entity != -1 && !wanted(layer.entity))
        layer = Layer();

  // Puts the probes `layers` lacks in its free cubes; true when that leaves none behind
  bool uploaded = false;
  const auto fill = [&](GLuint array, std::vector<Layer> &layers) {
    for (const auto &[entity, slot] : m_slots) {
      if (!slot.hasData || !slot.active)
        continue;
      auto at = findLayer(layers, entity);
      if (at != layers.end() && at->revision == slot.revision)
        continue;
      if (m_spread && uploaded)
        return false;
      if (at == layers.end())
        at = std::find_if(layers.begin(), layers.end(), [](const Layer &layer) { return layer.entity == -1; });
      if (at == layers.end())
        return false;
      uploadLayer(array, static_cast<int>(at - layers.begin()) + kFirstProbeLayer, slot.data);
      *at = {entity, slot.revision};
      uploaded = true;
      ++m_uploads;
    }
    return true;
  };
  // `skies`: the sky revisions the new array holds already
  const auto replaceArray = [&](GLuint array, std::vector<Layer> layers, std::pair<int, int> skies = {-1, -1}) {
    if (m_array)
      glDeleteTextures(1, &m_array);
    m_array = array;
    m_layers = std::move(layers);
    m_uploadedSkyRevision = skies.first;
    m_uploadedSkyBRevision = skies.second;
  };

  // More came meanwhile, or some went, or there is no more time to take
  if (m_nextArray && (!m_spread || m_nextLayers.size() < count || m_layers.size() >= count)) {
    glDeleteTextures(1, &m_nextArray);
    m_nextArray = 0;
    m_nextLayers.clear();
  }
  if (!needed) {
    replaceArray(0, {});
  } else if (!m_array || m_layers.size() < count) {
    if (!m_spread || !m_array) {
      replaceArray(makeArray(static_cast<int>(count) + kFirstProbeLayer), std::vector<Layer>(count));
    } else if (!m_nextArray) {
      m_nextArray = makeArray(static_cast<int>(count) + kFirstProbeLayer);
      m_nextSkyRevision = m_nextSkyBRevision = -1;
      uploadSkies(m_nextArray, m_nextSkyRevision, m_nextSkyBRevision); // now, while nothing is queued for it
      m_nextLayers.assign(count, Layer());
      uploaded = true; // making it is this update's share
    }
  } else if (!m_spread && m_layers.size() > count) {
    replaceArray(makeArray(static_cast<int>(count) + kFirstProbeLayer), std::vector<Layer>(count)); // no room kept
  }
  if (m_nextArray) {
    if (fill(m_nextArray, m_nextLayers)) {
      replaceArray(m_nextArray, std::move(m_nextLayers), {m_nextSkyRevision, m_nextSkyBRevision});
      m_nextArray = 0;
      m_nextLayers.clear();
    }
  } else if (m_array) {
    fill(m_array, m_layers);
  }
  if (m_array)
    uploadSkies(m_array, m_uploadedSkyRevision, m_uploadedSkyBRevision);
  // (the array that was bound may be the one that is gone)
  glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,
                glIsTexture(static_cast<GLuint>(previous)) ? static_cast<GLuint>(previous) : 0);
}

void Cubemaps::updateActive() {
  m_active.clear();
  m_missing = 0;
  for (const auto &[entity, slot] : m_slots) {
    if (!slot.hasData || !slot.active)
      continue;
    const auto at = findLayer(m_layers, entity);
    if (at == m_layers.end()) {
      ++m_missing;
      continue;
    }
    m_active.push_back({entity, static_cast<int>(at - m_layers.begin()), &slot,
                        (slot.hi.x - slot.lo.x) * (slot.hi.y - slot.lo.y) * (slot.hi.z - slot.lo.z)});
  }
}

uint32_t Cubemaps::select(const glm::vec3 &center, float radius) const {
  if (m_active.empty())
    return kNone;
  int picked[kMaxPerDraw];
  float volumes[kMaxPerDraw];
  int count = 0;
  for (size_t i = 0; i < m_active.size(); ++i) {
    const Slot &slot = *m_active[i].slot;
    // Sphere against box: the distance from the center to the box's nearest point
    const glm::vec3 nearest = glm::clamp(center, slot.lo, slot.hi) - center;
    if (glm::dot(nearest, nearest) > radius * radius)
      continue;
    const float volume = m_active[i].volume;
    // Keep the smallest kMaxPerDraw, in order
    int at = count;
    while (at > 0 && volumes[at - 1] > volume)
      --at;
    if (at >= kMaxPerDraw)
      continue;
    const int last = std::min(count, kMaxPerDraw - 1);
    for (int k = last; k > at; --k) {
      picked[k] = picked[k - 1];
      volumes[k] = volumes[k - 1];
    }
    picked[at] = static_cast<int>(i);
    volumes[at] = volume;
    count = std::min(count + 1, kMaxPerDraw);
  }
  uint32_t selection = kNone;
  for (int k = 0; k < count; ++k)
    selection = (selection & ~(0xFFu << (k * 8))) | (static_cast<uint32_t>(picked[k]) << (k * 8));
  return selection;
}

void Cubemaps::apply(const Shader &shader, uint32_t selection) const {
  glm::vec3 centers[kMaxPerDraw], lows[kMaxPerDraw], highs[kMaxPerDraw], harmonics[kMaxPerDraw * 9];
  glm::vec4 info[kMaxPerDraw];
  int count = 0;
  for (int k = 0; k < kMaxPerDraw; ++k) {
    const uint32_t index = (selection >> (k * 8)) & 0xFFu;
    if (index >= m_active.size())
      break;
    const Slot &slot = *m_active[index].slot;
    centers[count] = slot.center;
    lows[count] = slot.lo;
    highs[count] = slot.hi;
    info[count] = glm::vec4(slot.blend, slot.intensity, static_cast<float>(m_active[index].layer + kFirstProbeLayer),
                            slot.boxProjection ? 1.0f : 0.0f);
    for (int c = 0; c < 9; ++c)
      harmonics[count * 9 + c] = slot.data.sh[c];
    ++count;
  }
  shader.setInt("probeCount", count);
  if (count == 0)
    return;
  shader.setVec3Array("probeCenter", centers, count);
  shader.setVec3Array("probeMin", lows, count);
  shader.setVec3Array("probeMax", highs, count);
  shader.setVec4Array("probeInfo", info, count);
  shader.setVec3Array("probeSh", harmonics, count * 9);
}
