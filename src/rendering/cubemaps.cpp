// Cubemaps at run time: the baked files, their cube maps and the choice of them (see cubemaps.h).

#include "rendering/cubemaps.h"
#include "foundation/guarded.h"

#include "components/hidden.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "foundation/logger.h"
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
  FileRead failed;
  failed.result = ProbeFileResult::Invalid;
  failed.why = "it could not be read";
  FileRead read = Guarded::read(
      "the baked probe " + path,
      [&] {
        FileRead file;
        file.result = readProbeFile(path, file.data, file.why);
        return file;
      },
      failed);
  read.ms = millisecondsSince(start);
  return read;
}

std::vector<uint16_t> Cubemaps::readCube(gpu::Texture cube) {
  std::vector<gpu::Reading> readings; // all of it asked for first, to wait for the GPU once
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level)
    for (int face = 0; face < 6; ++face)
      readings.push_back(gpu::startReading(cube, level, face));
  std::vector<uint16_t> texels;
  texels.reserve(ProbeData::texelCount());
  for (gpu::Reading &reading : readings) {
    const std::vector<uint8_t> bytes = gpu::finishReading(reading);
    const auto *rgba = reinterpret_cast<const uint16_t *>(bytes.data());
    for (size_t i = 0; i + 3 < bytes.size() / sizeof(uint16_t); i += 4)
      texels.insert(texels.end(), rgba + i, rgba + i + 3);
  }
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
        slot.reading = std::make_unique<Reading>();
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
        slot.uploaded = false;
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

  uploadNew();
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
  slot.uploaded = false;
  if (captured)
    ++m_captures;
}

const ProbeData *Cubemaps::data(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData ? &found->second.data : nullptr;
}

gpu::Texture Cubemaps::reflections(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() ? found->second.reflections.get() : gpu::Texture();
}

bool Cubemaps::isStale(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData && found->second.data.hash != found->second.currentHash;
}

void Cubemaps::shutdown() {
  m_slots.clear();
  m_active.clear();
  m_pending.clear();
}

void Cubemaps::uploadCube(Slot &slot) {
  if (!slot.reflections) {
    gpu::TextureDesc desc;
    desc.name = "cubemap reflections";
    desc.kind = gpu::TextureKind::Cube;
    desc.format = gpu::Format::RGBA16F;
    desc.width = desc.height = Ibl::kPrefilterSize;
    desc.levels = Ibl::kPrefilterLevels;
    desc.sampling.wrap = gpu::Wrap::Clamp;
    slot.reflections = gpu::createTexture(desc);
  }
  constexpr uint16_t kHalfOne = 0x3C00;
  const uint16_t *rgb = slot.data.texels.data();
  std::vector<glm::u16vec4> pixels;
  for (int level = 0; level < Ibl::kPrefilterLevels; ++level)
    for (int face = 0; face < 6; ++face) {
      pixels.resize(static_cast<size_t>(levelSize(level)) * levelSize(level));
      for (glm::u16vec4 &pixel : pixels) {
        pixel = glm::u16vec4(rgb[0], rgb[1], rgb[2], kHalfOne);
        rgb += 3;
      }
      gpu::upload(slot.reflections, pixels.data(), pixels.size() * sizeof(pixels[0]), level, face);
    }
  slot.uploaded = true;
}

void Cubemaps::uploadNew() {
  m_active.clear();
  m_missing = 0;
  bool sent = false;
  for (auto &[entity, slot] : m_slots) {
    if (!slot.hasData || !slot.active)
      continue;
    if (!slot.uploaded && !(m_spread && sent)) {
      uploadCube(slot);
      sent = true;
      ++m_uploads;
    }
    m_missing += slot.uploaded ? 0 : 1;
    if (slot.reflections)
      m_active.push_back({&slot, (slot.hi.x - slot.lo.x) * (slot.hi.y - slot.lo.y) * (slot.hi.z - slot.lo.z)});
  }
}

uint32_t Cubemaps::select(const glm::vec3 &center, float radius) const {
  if (m_active.empty())
    return kNone;
  int picked[kMaxPerDraw];
  float volumes[kMaxPerDraw];
  int count = 0;
  for (size_t i = 0; i < std::min<size_t>(m_active.size(), 255); ++i) { // 255 is none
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

uint64_t Cubemaps::list() const {
  if (m_active.empty())
    return 0;
  const gpu::Slice slice = gpu::allocate(m_active.size() * sizeof(shaders::ProbeData));
  auto *probes = static_cast<shaders::ProbeData *>(slice.data);
  for (const Active &each : m_active) {
    const Slot &slot = *each.slot;
    shaders::ProbeData probe;
    probe.center = slot.center;
    probe.blend = slot.blend;
    probe.low = slot.lo;
    probe.intensity = slot.intensity;
    probe.high = slot.hi;
    probe.reflections = slot.reflections;
    std::copy(slot.data.sh.begin(), slot.data.sh.end(), probe.irradiance);
    probe.followsBox = slot.boxProjection ? 1 : 0;
    *probes++ = probe;
  }
  return slice.address;
}
