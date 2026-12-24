#include "rendering/lightProbes.h"
#include "components/hidden.h"
#include "components/lightPlacement.h"
#include "components/transform.h"
#include "foundation/config.h"
#include "foundation/guarded.h"
#include "foundation/logger.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/packing.hpp>

namespace {
constexpr char kMagic[4] = {'M', 'E', 'L', 'P'};
constexpr uint32_t kVersion = 2; // 1: before the flickers
struct FileHeader {
  char magic[4];
  uint32_t version;
  int32_t counts[3];
  float lo[3], hi[3];
  uint32_t flickers; // 0 in version 1
  uint64_t hash;
};
static_assert(sizeof(FileHeader) == 56, "the file's layout");
struct FlickerHeader {
  int32_t type;
  glm::vec3 position, direction, color;
};
static_assert(sizeof(FlickerHeader) == 40, "the file's layout");
static_assert(sizeof(LightProbeData::Point) == 48, "the file's layout");
} // namespace

bool writeLightProbeFile(const std::string &path, const LightProbeData &data) {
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
  for (int i = 0; i < 3; ++i) {
    header.counts[i] = data.counts[i];
    header.lo[i] = data.lo[i];
    header.hi[i] = data.hi[i];
  }
  header.hash = data.hash;
  header.flickers = static_cast<uint32_t>(data.flickers.size());
  out.write(reinterpret_cast<const char *>(&header), sizeof(header));
  out.write(reinterpret_cast<const char *>(data.points.data()),
            static_cast<std::streamsize>(data.points.size() * sizeof(LightProbeData::Point)));
  for (const LightProbeData::Flicker &flicker : data.flickers) {
    const FlickerHeader own{static_cast<int32_t>(flicker.light.type), flicker.light.position, flicker.light.direction,
                            flicker.color};
    out.write(reinterpret_cast<const char *>(&own), sizeof(own));
    out.write(reinterpret_cast<const char *>(flicker.values.data()),
              static_cast<std::streamsize>(flicker.values.size() * sizeof(glm::vec4)));
  }
  return static_cast<bool>(out);
}

bool readLightProbeFile(const std::string &path, LightProbeData &data, std::string &why, bool &missing) {
  std::ifstream in(path, std::ios::binary);
  missing = !in;
  if (!in) {
    why = "missing";
    return false;
  }
  FileHeader header{};
  in.read(reinterpret_cast<char *>(&header), sizeof(header));
  if (!in || std::memcmp(header.magic, kMagic, 4) != 0) {
    why = "not a light probe file";
    return false;
  }
  if (header.version != kVersion && header.version != 1) {
    why = "version " + std::to_string(header.version) + ", this engine reads " + std::to_string(kVersion);
    return false;
  }
  LightProbeData loaded;
  bool sane = true;
  for (int i = 0; i < 3; ++i) {
    loaded.counts[i] = header.counts[i];
    loaded.lo[i] = header.lo[i];
    loaded.hi[i] = header.hi[i];
    sane = sane && header.counts[i] >= 2 && header.counts[i] <= LightProbeVolume::kMaxPerAxis &&
           std::isfinite(header.lo[i]) && std::isfinite(header.hi[i]) && header.hi[i] > header.lo[i];
  }
  // Checked before anything is allocated
  if (!sane || loaded.counts.x * loaded.counts.y * loaded.counts.z > LightProbeVolume::kMaxPoints) {
    why = "its grid is not a valid one";
    return false;
  }
  loaded.hash = header.hash;
  loaded.points.resize(static_cast<size_t>(loaded.counts.x) * loaded.counts.y * loaded.counts.z);
  in.read(reinterpret_cast<char *>(loaded.points.data()),
          static_cast<std::streamsize>(loaded.points.size() * sizeof(LightProbeData::Point)));
  if (header.version > 1 && header.flickers > LightProbeData::kMaxFlickers) {
    why = "what it holds does not add up";
    return false;
  }
  for (uint32_t i = 0; in && header.version > 1 && i < header.flickers; ++i) {
    FlickerHeader own{};
    in.read(reinterpret_cast<char *>(&own), sizeof(own));
    LightProbeData::Flicker flicker;
    flicker.light.type = static_cast<LightType>(own.type);
    flicker.light.position = own.position;
    flicker.light.direction = own.direction;
    flicker.color = own.color;
    flicker.values.resize(loaded.points.size());
    in.read(reinterpret_cast<char *>(flicker.values.data()),
            static_cast<std::streamsize>(flicker.values.size() * sizeof(glm::vec4)));
    for (int c = 0; c < 3; ++c)
      if (!std::isfinite(flicker.color[c]))
        flicker.color[c] = 0.0f;
    for (glm::vec4 &value : flicker.values)
      for (int c = 0; c < 4; ++c)
        if (!std::isfinite(value[c]))
          value[c] = 0.0f;
    loaded.flickers.push_back(std::move(flicker));
  }
  if (!in) {
    why = "the file is cut short";
    return false;
  }
  for (LightProbeData::Point &point : loaded.points)
    for (glm::vec3 &coefficient : point)
      for (int i = 0; i < 3; ++i)
        if (!std::isfinite(coefficient[i]))
          coefficient[i] = 0.0f;
  data = std::move(loaded);
  return true;
}

void LightProbes::update(ComponentManager &componentManager) {
  std::vector<Entity> seen;
  m_reading = 0;
  componentManager.forEachComponent<LightProbeVolume>([&](Entity entity, LightProbeVolume &volume) {
    if (!componentManager.has<Transform>(entity))
      return;
    seen.push_back(entity);
    Slot &slot = m_slots[entity];
    slot.hidden = componentManager.has<Hidden>(entity);
    slot.blend = std::max(volume.blendDistance, 0.0f);
    slot.intensity = std::max(volume.intensity, 0.0f);
    if (slot.hasData && slot.sourcePath == volume.bakedPath)
      return;
    if (volume.bakedPath.empty()) { // cleared
      slot.hasData = false;
      slot.triedPath.clear();
      slot.reading = {};
      return;
    }
    if (slot.triedPath != volume.bakedPath) {
      slot.triedPath = volume.bakedPath;
      slot.hasData = false;
      slot.reading = std::async(m_spread ? std::launch::async : std::launch::deferred,
                                [path = EngineConfig::resolveAsset(volume.bakedPath)] {
                                  FileRead failed;
                                  failed.why = "it could not be read";
                                  return Guarded::read(
                                      "the baked light " + path,
                                      [&] {
                                        FileRead read;
                                        bool missing = false;
                                        read.ok = readLightProbeFile(path, read.data, read.why, missing);
                                        return read;
                                      },
                                      failed);
                                });
    }
    if (!slot.reading.valid())
      return;
    if (m_spread && slot.reading.wait_for(std::chrono::seconds(0)) == std::future_status::timeout) {
      ++m_reading;
      return;
    }
    FileRead read = slot.reading.get();
    if (read.ok) {
      slot.data = std::move(read.data);
      slot.hasData = true;
      slot.sourcePath = volume.bakedPath;
      slot.texture.reset();
    } else {
      LOG_W("[Lighting] Cannot use the baked lighting %s (%s)", volume.bakedPath.c_str(), read.why.c_str());
    }
  });
  for (auto it = m_slots.begin(); it != m_slots.end();)
    it = std::find(seen.begin(), seen.end(), it->first) == seen.end() ? m_slots.erase(it) : std::next(it);

  m_active.clear();
  for (auto &[entity, slot] : m_slots) {
    if (!slot.hasData || slot.hidden)
      continue;
    if (!slot.texture)
      upload(slot);
    m_active.push_back(&slot);
  }
}

void LightProbes::setData(Entity entity, LightProbeData data, const std::string &source) {
  if (!data.valid())
    return;
  Slot &slot = m_slots[entity];
  slot.data = std::move(data);
  slot.hasData = true;
  slot.reading = {};
  slot.sourcePath = slot.triedPath = source;
  slot.texture.reset();
}

const LightProbeData *LightProbes::data(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData ? &found->second.data : nullptr;
}

void LightProbes::upload(Slot &slot) {
  const LightProbeData &data = slot.data;
  gpu::TextureDesc desc;
  desc.name = "light probes";
  desc.kind = gpu::TextureKind::Volume;
  desc.format = gpu::Format::RGBA16F;
  desc.width = data.counts.x;
  desc.height = data.counts.y;
  desc.layers = data.counts.z * (3 + static_cast<int>(data.flickers.size()));
  desc.sampling.wrap = gpu::Wrap::Clamp;
  slot.texture = gpu::createTexture(desc);
  if (!slot.texture)
    return;
  const size_t points = static_cast<size_t>(data.counts.x) * data.counts.y; // of a slice
  std::vector<glm::u16vec4> texels(points);
  for (int layer = 0; layer < desc.layers; ++layer) {
    const int block = layer / data.counts.z;
    const size_t first = static_cast<size_t>(layer % data.counts.z) * points;
    for (size_t i = 0; i < points; ++i) {
      const LightProbeData::Point &point = data.points[first + i];
      const glm::vec4 value = block < 3 ? glm::vec4(point[0][block], point[1][block], point[2][block], point[3][block])
                                        : data.flickers[static_cast<size_t>(block) - 3].values[first + i];
      texels[i] = glm::packHalf(glm::clamp(value, -65000.0f, 65000.0f));
    }
    gpu::upload(slot.texture, texels.data(), texels.size() * sizeof(texels[0]), 0, layer);
  }
}

void LightProbes::updateFlickers(ComponentManager &componentManager, float time) {
  bool any = false;
  for (Slot *slot : m_active) {
    std::fill(std::begin(slot->brightness), std::end(slot->brightness), 0.0f);
    any = any || !slot->data.flickers.empty();
  }
  if (!any)
    return;
  componentManager.forEachComponent<Light>([&](Entity id, Light &light) {
    if (light.mode == LightMode::Realtime)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(id);
    const glm::vec3 position = lightWorldPosition(light, transform);
    const glm::vec3 direction = lightWorldDirection(light, transform);
    for (Slot *slot : m_active)
      for (size_t k = 0; k < slot->data.flickers.size(); ++k)
        if (slot->data.flickers[k].light.matches(light.type, position, direction))
          slot->brightness[k] = lightBrightness(light, static_cast<uint32_t>(id), time);
  });
}

void LightProbes::fill(shaders::FrameData &frame) const {
  std::vector<const Slot *> slots;
  for (const Slot *slot : m_active)
    if (slot->texture)
      slots.push_back(slot);
  const auto distanceTo = [&](const Slot *slot) {
    const glm::vec3 to = glm::clamp(frame.eye, slot->data.lo, slot->data.hi) - frame.eye;
    return glm::dot(to, to);
  };
  if (slots.size() > static_cast<size_t>(shaders::kMaxLightVolumes)) {
    std::stable_sort(slots.begin(), slots.end(),
                     [&](const Slot *a, const Slot *b) { return distanceTo(a) < distanceTo(b); });
    slots.resize(shaders::kMaxLightVolumes);
  }
  // The smallest first: a room's own grid before the one around the whole house
  const auto volumeOf = [](const Slot *slot) {
    const glm::vec3 size = slot->data.hi - slot->data.lo;
    return size.x * size.y * size.z;
  };
  std::stable_sort(slots.begin(), slots.end(), [&](const Slot *a, const Slot *b) { return volumeOf(a) < volumeOf(b); });
  frame.lightVolumeCount = static_cast<int>(slots.size());
  for (size_t i = 0; i < slots.size(); ++i) {
    const Slot &slot = *slots[i];
    shaders::LightVolumeData volume;
    volume.low = slot.data.lo;
    volume.blend = slot.blend;
    volume.high = slot.data.hi;
    volume.intensity = slot.intensity;
    volume.points = glm::vec3(slot.data.counts);
    volume.light = slot.texture;
    for (size_t k = 0; k < slot.data.flickers.size(); ++k)
      volume.flickers[k] = glm::vec4(slot.data.flickers[k].color * slot.brightness[k], 1.0f);
    frame.volumes[i] = volume;
  }
}

void LightProbes::shutdown() { *this = LightProbes(); }
