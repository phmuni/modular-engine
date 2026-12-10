#include "rendering/lightProbes.h"
#include "components/hidden.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/logger.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
constexpr char kMagic[4] = {'M', 'E', 'L', 'P'};
constexpr uint32_t kVersion = 1;
struct FileHeader {
  char magic[4];
  uint32_t version;
  int32_t counts[3];
  float lo[3], hi[3];
  uint32_t unused;
  uint64_t hash;
};
static_assert(sizeof(FileHeader) == 56, "the file's layout");
static_assert(sizeof(LightProbeData::Point) == 48, "the file's layout");

GLuint makeTexture(const glm::ivec3 &size, const void *texels) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_3D, texture);
  glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16F, size.x, size.y, size.z, 0, GL_RGBA, GL_FLOAT, texels);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
    glTexParameteri(GL_TEXTURE_3D, wrap, GL_CLAMP_TO_EDGE);
  return texture;
}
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
  out.write(reinterpret_cast<const char *>(&header), sizeof(header));
  out.write(reinterpret_cast<const char *>(data.points.data()),
            static_cast<std::streamsize>(data.points.size() * sizeof(LightProbeData::Point)));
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
  if (header.version != kVersion) {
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
      return;
    }
    if (slot.triedPath == volume.bakedPath)
      return;
    slot.triedPath = volume.bakedPath;
    slot.hasData = false;
    std::string why;
    bool missing = false;
    LightProbeData loaded;
    if (readLightProbeFile(EngineConfig::resolveAsset(volume.bakedPath), loaded, why, missing)) {
      slot.data = std::move(loaded);
      slot.hasData = true;
      slot.sourcePath = volume.bakedPath;
      slot.revision = m_nextRevision++;
    } else {
      LOG_W("[Lighting] Cannot use the baked lighting %s (%s)", volume.bakedPath.c_str(), why.c_str());
    }
  });
  for (auto it = m_slots.begin(); it != m_slots.end();)
    it = std::find(seen.begin(), seen.end(), it->first) == seen.end() ? m_slots.erase(it) : std::next(it);

  std::vector<std::pair<Entity, uint64_t>> active;
  for (const auto &[entity, slot] : m_slots)
    if (slot.hasData && !slot.hidden)
      active.emplace_back(entity, slot.revision);
  if (active != m_active) {
    m_active = std::move(active);
    rebuild();
  }
}

void LightProbes::setData(Entity entity, LightProbeData data, const std::string &source) {
  if (!data.valid())
    return;
  Slot &slot = m_slots[entity];
  slot.data = std::move(data);
  slot.hasData = true;
  slot.sourcePath = slot.triedPath = source;
  slot.revision = m_nextRevision++;
}

void LightProbes::reload(Entity entity) {
  const auto found = m_slots.find(entity);
  if (found == m_slots.end())
    return;
  found->second.hasData = false;
  found->second.sourcePath.clear();
  found->second.triedPath.clear();
}

const LightProbeData *LightProbes::data(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData ? &found->second.data : nullptr;
}

void LightProbes::rebuild() {
  if (m_texture)
    glDeleteTextures(1, &m_texture);
  m_texture = 0;
  if (m_active.empty())
    return;
  GLint deepest = 2048;
  glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &deepest);
  m_size = glm::ivec3(1, 1, 0);
  for (const auto &[entity, revision] : m_active) {
    Slot &slot = m_slots[entity];
    slot.firstLayer = -1;
    if (m_size.z + slot.data.counts.z * 3 > deepest) {
      LOG_W("[Lighting] Too many light probe volumes are open at once: entity %d's does nothing", entity);
      continue;
    }
    slot.firstLayer = m_size.z;
    m_size = glm::ivec3(std::max(m_size.x, slot.data.counts.x), std::max(m_size.y, slot.data.counts.y),
                        m_size.z + slot.data.counts.z * 3);
  }
  std::vector<glm::vec4> texels(static_cast<size_t>(m_size.x) * m_size.y * m_size.z, glm::vec4(0.0f));
  for (const auto &[entity, revision] : m_active) {
    const Slot &slot = m_slots[entity];
    if (slot.firstLayer < 0)
      continue;
    const LightProbeData &data = slot.data;
    for (size_t i = 0; i < data.points.size(); ++i) {
      const int index = static_cast<int>(i);
      const int x = index % data.counts.x, y = (index / data.counts.x) % data.counts.y,
                z = index / (data.counts.x * data.counts.y);
      for (int channel = 0; channel < 3; ++channel) {
        const size_t layer = static_cast<size_t>(slot.firstLayer + channel * data.counts.z + z);
        const LightProbeData::Point &point = data.points[i];
        texels[(layer * m_size.y + y) * m_size.x + x] =
            glm::vec4(point[0][channel], point[1][channel], point[2][channel], point[3][channel]);
      }
    }
  }
  GLint previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_3D, &previous);
  m_texture = makeTexture(m_size, texels.data());
  glBindTexture(GL_TEXTURE_3D, static_cast<GLuint>(previous));
}

GLuint LightProbes::texture() {
  if (m_texture)
    return m_texture;
  if (!m_empty) {
    const float black[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_3D, &previous);
    m_empty = makeTexture(glm::ivec3(1), black);
    glBindTexture(GL_TEXTURE_3D, static_cast<GLuint>(previous));
  }
  return m_empty;
}

void LightProbes::apply(const Shader &shader, const glm::vec3 &viewPos) const {
  std::vector<const Slot *> slots;
  for (const auto &[entity, revision] : m_active)
    if (const Slot &slot = m_slots.at(entity); slot.firstLayer >= 0)
      slots.push_back(&slot);
  auto distanceTo = [&](const Slot *slot) {
    const glm::vec3 to = glm::clamp(viewPos, slot->data.lo, slot->data.hi) - viewPos;
    return glm::dot(to, to);
  };
  if (slots.size() > static_cast<size_t>(kMaxVolumes)) {
    std::stable_sort(slots.begin(), slots.end(),
                     [&](const Slot *a, const Slot *b) { return distanceTo(a) < distanceTo(b); });
    slots.resize(kMaxVolumes);
  }
  // The smallest first: a room's own grid before the one around the whole house
  auto volumeOf = [](const Slot *slot) {
    const glm::vec3 size = slot->data.hi - slot->data.lo;
    return size.x * size.y * size.z;
  };
  std::stable_sort(slots.begin(), slots.end(),
                   [&](const Slot *a, const Slot *b) { return volumeOf(a) < volumeOf(b); });
  const int count = static_cast<int>(slots.size());
  shader.setInt("lightVolumeCount", count);
  if (count == 0)
    return;
  glm::vec4 low[kMaxVolumes], high[kMaxVolumes], grid[kMaxVolumes];
  for (int i = 0; i < count; ++i) {
    low[i] = glm::vec4(slots[i]->data.lo, slots[i]->blend);
    high[i] = glm::vec4(slots[i]->data.hi, slots[i]->intensity);
    grid[i] = glm::vec4(glm::vec3(slots[i]->data.counts), static_cast<float>(slots[i]->firstLayer));
  }
  shader.setVec4Array("lightVolumeMin", low, count);
  shader.setVec4Array("lightVolumeMax", high, count);
  shader.setVec4Array("lightVolumeGrid", grid, count);
  shader.setVec3("lightVolumeTexel", 1.0f / glm::vec3(m_size));
}

void LightProbes::shutdown() {
  if (m_texture)
    glDeleteTextures(1, &m_texture);
  if (m_empty)
    glDeleteTextures(1, &m_empty);
  *this = LightProbes();
}
