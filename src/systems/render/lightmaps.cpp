#include "systems/render/lightmaps.h"
#include "components/hidden.h"
#include "components/lightPlacement.h"
#include "components/model.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/pixelUpload.h"
#include "systems/render/lightSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
constexpr char kMagic[4] = {'M', 'E', 'L', 'M'};
constexpr uint32_t kVersion = 2;
// Nothing in a real file is longer than this: a broken one does not get to ask for more

struct Writer {
  std::ofstream out;
  template <typename T> void value(const T &v) { out.write(reinterpret_cast<const char *>(&v), sizeof(T)); }
  template <typename T> void array(const std::vector<T> &v) {
    value(static_cast<uint64_t>(v.size()));
    out.write(reinterpret_cast<const char *>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(T)));
  }
};
struct Reader {
  std::ifstream in;
  uint64_t size = 0;
  template <typename T> bool value(T &v) { return static_cast<bool>(in.read(reinterpret_cast<char *>(&v), sizeof(T))); }
  template <typename T> bool array(std::vector<T> &v) {
    uint64_t count = 0;
    if (!value(count) || count > size / sizeof(T))
      return false;
    v.resize(static_cast<size_t>(count));
    return count == 0 || static_cast<bool>(in.read(reinterpret_cast<char *>(v.data()),
                                                   static_cast<std::streamsize>(count * sizeof(T))));
  }
};

bool isFinite(const glm::vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// The same place, to about what a scene file or a parent's transform can blur it
bool samePlace(const Transform &a, const Transform &b) {
  if (a == b)
    return true;
  const glm::vec3 moved = glm::abs(a.position - b.position);
  if (moved.x > 2e-3f || moved.y > 2e-3f || moved.z > 2e-3f)
    return false;
  const glm::mat4 x = TransformSystem::calculateModelMatrix(a), y = TransformSystem::calculateModelMatrix(b);
  for (int column = 0; column < 3; ++column) {
    const glm::vec3 p(x[column]), q(y[column]);
    if (glm::length(p - q) > 2e-3f * std::max(1.0f, glm::length(p)))
      return false;
  }
  return true;
}

GLuint makeArray(int size, int layers) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
  glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA16F, size, size, layers, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return texture;
}
} // namespace

bool LightmapData::valid() const {
  if (pageSize < 1 || pageSize > kMaxPageSize || pages < 1 || pages > kMaxPages || layersPerPage < 2 ||
      layersPerPage > 7 || flickerLayers < 0 || flickerLayers > 4 ||
      (layersPerPage - flickerLayers != 2 && layersPerPage - flickerLayers != 3) ||
      texels.size() != layerTexels() * static_cast<size_t>(pages) * layersPerPage)
    return false;
  for (const Surface &surface : surfaces)
    if (surface.mesh >= meshes.size() || surface.page < 0 || surface.page >= pages || !std::isfinite(surface.scale) ||
        !std::isfinite(surface.offset.x) || !std::isfinite(surface.offset.y))
      return false;
  for (const BakedLight &light : lights)
    if (light.channel < -1 || light.channel > 3 || light.flicker < -1 || light.flicker >= kMaxFlickers)
      return false;
  for (const MeshUvs &mesh : meshes) {
    if (!mesh.uvs || mesh.uvs->vertices.size() != mesh.uvs->uvs.size())
      return false;
    for (uint32_t index : mesh.uvs->indices)
      if (index >= mesh.uvs->vertices.size())
        return false;
  }
  return true;
}

bool writeLightmapFile(const std::string &path, const LightmapData &data) {
  if (!data.valid())
    return false;
  std::error_code error;
  const std::filesystem::path file(path);
  if (file.has_parent_path())
    std::filesystem::create_directories(file.parent_path(), error);
  Writer w;
  w.out.open(path, std::ios::binary | std::ios::trunc);
  if (!w.out)
    return false;
  w.out.write(kMagic, 4);
  w.value(kVersion);
  w.value(data.hash);
  w.value(static_cast<int32_t>(data.pageSize));
  w.value(static_cast<int32_t>(data.pages));
  w.value(static_cast<int32_t>(data.layersPerPage));
  w.value(static_cast<int32_t>(data.flickerLayers));
  w.value(static_cast<uint32_t>(data.meshes.size()));
  for (const LightmapData::MeshUvs &mesh : data.meshes) {
    w.array(std::vector<char>(mesh.path.begin(), mesh.path.end()));
    w.value(mesh.uvs->meshHash);
    w.array(mesh.uvs->vertices);
    w.array(mesh.uvs->uvs);
    w.array(mesh.uvs->indices);
  }
  w.value(static_cast<uint32_t>(data.surfaces.size()));
  for (const LightmapData::Surface &surface : data.surfaces) {
    w.value(surface.mesh);
    w.value(surface.place.position);
    w.value(surface.place.rotation);
    w.value(surface.place.scale);
    w.value(static_cast<int32_t>(surface.page));
    w.value(surface.offset);
    w.value(surface.scale);
  }
  w.value(static_cast<uint32_t>(data.lights.size()));
  for (const LightmapData::BakedLight &light : data.lights) {
    w.value(static_cast<int32_t>(light.type));
    w.value(light.position);
    w.value(light.direction);
    w.value(static_cast<int32_t>(light.baked ? 1 : 0));
    w.value(static_cast<int32_t>(light.channel));
    w.value(static_cast<int32_t>(light.flicker));
  }
  w.array(data.texels);
  return static_cast<bool>(w.out);
}

bool readLightmapFile(const std::string &path, LightmapData &data, std::string &why) {
  Reader r;
  std::error_code error;
  r.size = std::filesystem::file_size(path, error);
  r.in.open(path, std::ios::binary);
  if (error || !r.in) {
    why = "missing";
    return false;
  }
  char magic[4];
  uint32_t version = 0;
  if (!r.in.read(magic, 4) || std::memcmp(magic, kMagic, 4) != 0) {
    why = "not a lightmap file";
    return false;
  }
  if (!r.value(version) || (version != kVersion && version != 1)) { // 1: before the flickers
    why = "version " + std::to_string(version) + ", this engine reads " + std::to_string(kVersion);
    return false;
  }
  LightmapData loaded;
  int32_t pageSize = 0, pages = 0, layers = 0, flickerLayers = 0;
  uint32_t count = 0;
  bool ok = r.value(loaded.hash) && r.value(pageSize) && r.value(pages) && r.value(layers) &&
            (version == 1 || r.value(flickerLayers)) && r.value(count);
  loaded.pageSize = pageSize;
  loaded.pages = pages;
  loaded.layersPerPage = layers;
  loaded.flickerLayers = flickerLayers;
  for (uint32_t i = 0; ok && i < count; ++i) {
    std::vector<char> name;
    auto uvs = std::make_shared<LightmapUvs>();
    ok =
        r.array(name) && r.value(uvs->meshHash) && r.array(uvs->vertices) && r.array(uvs->uvs) && r.array(uvs->indices);
    loaded.meshes.push_back({std::string(name.begin(), name.end()), std::move(uvs)});
  }
  ok = ok && r.value(count);
  for (uint32_t i = 0; ok && i < count; ++i) {
    LightmapData::Surface surface;
    int32_t page = 0;
    ok = r.value(surface.mesh) && r.value(surface.place.position) && r.value(surface.place.rotation) &&
         r.value(surface.place.scale) && r.value(page) && r.value(surface.offset) && r.value(surface.scale) &&
         isFinite(surface.place.position) && isFinite(surface.place.rotation) && isFinite(surface.place.scale);
    surface.page = page;
    loaded.surfaces.push_back(surface);
  }
  ok = ok && r.value(count);
  for (uint32_t i = 0; ok && i < count; ++i) {
    LightmapData::BakedLight light;
    int32_t type = 0, baked = 0, channel = -1, flicker = -1;
    ok = r.value(type) && r.value(light.position) && r.value(light.direction) && r.value(baked) && r.value(channel) &&
         (version == 1 || r.value(flicker));
    light.type = static_cast<LightType>(type);
    light.baked = baked != 0;
    light.channel = channel;
    light.flicker = flicker;
    loaded.lights.push_back(light);
  }
  ok = ok && r.array(loaded.texels);
  if (!ok) {
    why = "the file is cut short";
    return false;
  }
  if (!loaded.valid()) {
    why = "what it holds does not add up";
    return false;
  }
  data = std::move(loaded);
  return true;
}

void Lightmaps::update(ComponentManager &componentManager, ResourceSystem &resources) {
  std::vector<Entity> seen;
  componentManager.forEachComponent<Lightmap>([&](Entity entity, Lightmap &lightmap) {
    seen.push_back(entity);
    Slot &slot = m_slots[entity];
    slot.hidden = componentManager.has<Hidden>(entity);
    slot.intensity = std::max(lightmap.intensity, 0.0f);
    if (slot.hasData && slot.sourcePath == lightmap.bakedPath)
      return;
    if (lightmap.bakedPath.empty()) { // cleared
      freeLayers(slot.firstLayer, slot.data);
      slot.firstLayer = -1;
      slot.hasData = false;
      slot.triedPath.clear();
      slot.data = {};
      return;
    }
    if (slot.triedPath == lightmap.bakedPath)
      return;
    Ahead ahead;
    if (const auto found = m_ahead.find(lightmap.bakedPath); found != m_ahead.end()) {
      ahead = std::move(found->second);
      m_ahead.erase(found);
    }
    if (ahead.read.valid())
      ahead.file = ahead.read.get();                   // waits only if the read has not finished yet
    else if (!ahead.file.ok && ahead.file.why.empty()) // not preloaded
      ahead.file = readFile(lightmap.bakedPath);
    if (ahead.file.ok) {
      if (ahead.firstLayer >= 0)
        sendRows(ahead.file.data, ahead.firstLayer, ahead.sentRows, SIZE_MAX);
      setData(entity, std::move(ahead.file.data), lightmap.bakedPath);
      slot.firstLayer = ahead.firstLayer;
    } else {
      freeLayers(slot.firstLayer, slot.data);
      slot.firstLayer = -1;
      slot.hasData = false;
      LOG_W("[Lighting] Cannot use the lightmap %s (%s)", lightmap.bakedPath.c_str(), ahead.file.why.c_str());
    }
    slot.triedPath = lightmap.bakedPath;
  });
  for (auto it = m_slots.begin(); it != m_slots.end();) {
    if (std::find(seen.begin(), seen.end(), it->first) != seen.end()) {
      ++it;
      continue;
    }
    freeLayers(it->second.firstLayer, it->second.data);
    it = m_slots.erase(it);
  }
  for (auto it = m_ahead.begin(); it != m_ahead.end();) {
    Ahead &ahead = it->second;
    if (!ahead.dropped ||
        (ahead.read.valid() && ahead.read.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) {
      ++it; // (one still being read goes when it is done: letting go of it sooner would wait for it)
      continue;
    }
    freeLayers(ahead.firstLayer, ahead.file.data);
    it = m_ahead.erase(it);
  }

  std::vector<std::pair<Entity, uint64_t>> active;
  for (const auto &[entity, slot] : m_slots)
    if (slot.hasData && !slot.hidden && active.size() < static_cast<size_t>(kMaxLightmaps))
      active.emplace_back(entity, slot.revision);
  if (active != m_active) {
    m_active = std::move(active);
    m_surfaces.clear();
    for (const auto &[entity, revision] : m_active) {
      Slot &slot = m_slots[entity];
      if (slot.firstLayer >= 0)
        continue;
      slot.firstLayer = takeLayers(slot.data);
      if (slot.firstLayer >= 0)
        sendRows(slot.data, slot.firstLayer, 0, SIZE_MAX);
      else if (!slot.noRoom)
        LOG_W("[Lighting] Too many lightmaps are open at once: entity %d's does nothing", entity);
      slot.noRoom = slot.firstLayer < 0;
    }
  }
  if (m_texture && std::find(m_layerUsed.begin(), m_layerUsed.end(), 1) == m_layerUsed.end()) {
    glDeleteTextures(1, &m_texture);
    m_texture = 0;
    m_size = 1;
    m_layerUsed.clear();
  }
  if (m_active.empty())
    return;

  // Each model's surface, when it is where one was baked: looked up again when it moves or its mesh changes
  ++m_pass;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    if (model.staticMode == StaticMode::No)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform)
      return;
    Mesh &mesh = resources.getMesh(model.meshHandle);
    const auto [known, fresh] = m_surfaces.try_emplace(entity);
    Found &now = known->second;
    now.pass = m_pass;
    if (!fresh && now.mesh == model.meshHandle && now.transform == *transform && now.meshRevision == mesh.revision())
      return;
    now.place = kNone;
    now.transform = *transform;
    now.mesh = model.meshHandle;
    if (mesh.isLoaded() && !mesh.isSkinned()) {
      // Things that move come here every frame: their path is made relative once
      const std::string full = resources.getMeshPath(model.meshHandle);
      auto [path, added] = m_meshPaths.try_emplace(full);
      if (added)
        path->second = EngineConfig::relativePath(full);
      now.place = find(*transform, path->second, mesh);
    }
    now.meshRevision = mesh.revision(); // (find may have changed the mesh)
  });
  for (auto it = m_surfaces.begin(); it != m_surfaces.end();)
    it = it->second.pass != m_pass ? m_surfaces.erase(it) : std::next(it);
}

glm::vec4 Lightmaps::find(const Transform &transform, const std::string &path, Mesh &mesh) {
  for (size_t which = 0; which < m_active.size(); ++which) {
    Slot &slot = m_slots[m_active[which].first];
    if (slot.firstLayer < 0)
      continue;
    const auto candidates = slot.surfacesOf.find(path);
    if (candidates == slot.surfacesOf.end())
      continue;
    for (uint32_t index : candidates->second) {
      const LightmapData::Surface &surface = slot.data.surfaces[index];
      if (slot.meshRefused[surface.mesh] || !samePlace(surface.place, transform))
        continue;
      const auto &uvs = slot.data.meshes[surface.mesh].uvs;
      if (!mesh.applyLightmapUvs(uvs)) {
        slot.meshRefused[surface.mesh] = 1;
        LOG_W("[Lighting] %s is not the model the lightmap was baked with: bake again", path.c_str());
        continue;
      }
      const float share = static_cast<float>(slot.data.pageSize) / static_cast<float>(m_size);
      return glm::vec4(surface.offset * share, surface.scale * share,
                       static_cast<float>(static_cast<int>(which) * kLayersPerLightmap + slot.firstLayer +
                                          surface.page * slot.data.layersPerPage));
    }
  }
  return kNone;
}

void Lightmaps::setData(Entity entity, LightmapData data, const std::string &source) {
  if (!data.valid())
    return;
  Slot &slot = m_slots[entity];
  freeLayers(slot.firstLayer, slot.data);
  slot.firstLayer = -1;
  slot.noRoom = false;
  slot.data = std::move(data);
  slot.hasData = true;
  slot.sourcePath = slot.triedPath = source;
  slot.revision = m_nextRevision++;
  slot.meshRefused.assign(slot.data.meshes.size(), 0);
  slot.surfacesOf.clear();
  for (size_t i = 0; i < slot.data.surfaces.size(); ++i)
    slot.surfacesOf[slot.data.meshes[slot.data.surfaces[i].mesh].path].push_back(static_cast<uint32_t>(i));
}

const LightmapData *Lightmaps::data(Entity entity) const {
  const auto found = m_slots.find(entity);
  return found != m_slots.end() && found->second.hasData ? &found->second.data : nullptr;
}

int Lightmaps::surfaceCount() const {
  return static_cast<int>(std::count_if(m_surfaces.begin(), m_surfaces.end(),
                                        [](const auto &each) { return each.second.place.w >= 0.0f; }));
}

Lightmaps::LightState Lightmaps::lightState(const Light &light, const glm::vec3 &position,
                                            const glm::vec3 &direction) const {
  LightState state;
  if (light.mode == LightMode::Realtime)
    return state;
  for (size_t which = 0; which < m_active.size(); ++which) {
    const Slot &slot = m_slots.at(m_active[which].first);
    if (slot.firstLayer < 0)
      continue;
    for (const LightmapData::BakedLight &known : slot.data.lights) {
      if (known.baked != (light.mode == LightMode::Baked) || !known.matches(light.type, position, direction))
        continue;
      state.baked = known.baked;
      if (known.channel >= 0)
        state.mask = static_cast<float>(static_cast<int>(which) * 4 + known.channel);
      return state;
    }
  }
  return state;
}

void Lightmaps::updateFlickers(ComponentManager &componentManager, float time) {
  int used = 0;
  for (const auto &[entity, revision] : m_active) {
    Slot &slot = m_slots[entity];
    int count = 0;
    for (const LightmapData::BakedLight &light : slot.data.lights)
      count = std::max(count, light.flicker + 1);
    const bool fits = used + count < kMostFlickers;
    slot.firstFlicker = fits ? used : kMostFlickers;
    used += fits ? count : 0;
    static bool warned = false;
    if (!fits && !warned) {
      warned = true;
      LOG_W("[Lighting] More than %d lights flicker in the open lightmaps: those of entity %d's stay steady",
            kMostFlickers - 1, entity);
    }
  }
  std::fill(std::begin(m_flickers), std::end(m_flickers), 0.0f);
  m_flickers[kMostFlickers - 1] = 1.0f;
  if (used == 0)
    return;
  componentManager.forEachComponent<Light>([&](Entity entity, Light &light) {
    if (light.mode == LightMode::Realtime)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    const glm::vec3 position = lightWorldPosition(light, transform);
    const glm::vec3 direction = lightWorldDirection(light, transform);
    for (const auto &[map, revision] : m_active) {
      const Slot &slot = m_slots[map];
      if (slot.firstFlicker >= kMostFlickers)
        continue;
      for (const LightmapData::BakedLight &known : slot.data.lights)
        if (known.flicker >= 0 && (!known.baked || light.mode == LightMode::Baked) &&
            known.matches(light.type, position, direction))
          m_flickers[slot.firstFlicker + known.flicker] = lightBrightness(light, static_cast<uint32_t>(entity), time);
    }
  });
}

// ---- The array ----

bool Lightmaps::growArray(int size, int layers) {
  GLint most = 256, previous = 0;
  glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &most);
  if (layers > std::min<int>(most, kLayersPerLightmap))
    return false;
  glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous);
  const GLuint bigger = makeArray(size, layers);
  if (m_texture) {
    // What is there is copied on the GPU, layer by layer (OpenGL 4.1 has no glCopyImageSubData)
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
    for (size_t layer = 0; layer < m_layerUsed.size(); ++layer) {
      if (!m_layerUsed[layer])
        continue;
      glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, m_texture, 0, static_cast<GLint>(layer));
      glReadBuffer(GL_COLOR_ATTACHMENT0);
      glCopyTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, static_cast<GLint>(layer), 0, 0, m_size, m_size);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &m_texture);
  }
  glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(previous));
  m_texture = bigger;
  if (size != m_size)
    m_surfaces.clear(); // where they are is a share of the array's size
  m_size = size;
  m_layerUsed.resize(static_cast<size_t>(layers), 0);
  return true;
}

int Lightmaps::takeLayers(const LightmapData &data) {
  const int needed = data.pages * data.layersPerPage, has = static_cast<int>(m_layerUsed.size());
  int first = 0, run = 0; // the first run of free layers long enough, or the free ones at the end
  for (int layer = 0; layer < has && run < needed; ++layer) {
    run = m_layerUsed[layer] ? 0 : run + 1;
    first = layer + 1 - run;
  }
  if (run == 0)
    first = has;
  if ((first + needed > has || data.pageSize > m_size || !m_texture) &&
      !growArray(m_texture ? std::max(m_size, data.pageSize) : data.pageSize, std::max(has, first + needed)))
    return -1;
  std::fill_n(m_layerUsed.begin() + first, needed, 1);
  return first;
}

void Lightmaps::freeLayers(int first, const LightmapData &data) {
  if (first >= 0)
    std::fill_n(m_layerUsed.begin() + first, data.pages * data.layersPerPage, 0);
}

size_t Lightmaps::sendRows(const LightmapData &data, int firstLayer, size_t from, size_t budgetBytes) {
  GLint previous = 0, alignment = 4;
  glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous);
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_texture);
  const size_t side = static_cast<size_t>(data.pageSize), rowValues = side * 4;
  size_t left = std::max<size_t>(budgetBytes / (rowValues * sizeof(uint16_t)), 1);
  for (const size_t total = rowsOf(data); from < total && left > 0;) {
    const size_t row = from % side, rows = std::min(left, side - row);
    // Through the upload buffer: the array is drawn with every frame, and a direct copy into it waits for the GPU
    const void *pixels = PixelUpload::stage(data.texels.data() + from * rowValues, rows * rowValues * sizeof(uint16_t));
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, static_cast<GLint>(row), firstLayer + static_cast<GLint>(from / side),
                    data.pageSize, static_cast<GLsizei>(rows), 1, GL_RGBA, GL_HALF_FLOAT, pixels);
    PixelUpload::done();
    from += rows;
    left -= rows;
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
  glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(previous));
  return from;
}

// ---- Files read ahead ----

Lightmaps::FileRead Lightmaps::readFile(const std::string &path) {
  FileRead file;
  file.ok = readLightmapFile(EngineConfig::resolveAsset(path), file.data, file.why);
  return file;
}

void Lightmaps::preload(const std::string &path) {
  if (path.empty())
    return;
  const auto [ahead, fresh] = m_ahead.try_emplace(path);
  ahead->second.dropped = false;
  if (fresh)
    ahead->second.read = std::async(std::launch::async, [path] { return readFile(path); });
}

bool Lightmaps::isPreloading(const std::string &path) const {
  const auto ahead = m_ahead.find(path);
  return ahead != m_ahead.end() && !ahead->second.ready();
}

bool Lightmaps::pumpPreloads(size_t budgetBytes) {
  for (auto &[path, ahead] : m_ahead) {
    if (ahead.read.valid()) {
      if (ahead.read.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        continue;
      ahead.file = ahead.read.get();
    }
    if (ahead.ready() || ahead.dropped)
      continue;
    if (ahead.firstLayer < 0) { // making room is this frame's work
      ahead.firstLayer = takeLayers(ahead.file.data);
      ahead.noRoom = ahead.firstLayer < 0; // (tried again, and said, when its Lightmap comes)
      return true;
    }
    ahead.sentRows = sendRows(ahead.file.data, ahead.firstLayer, ahead.sentRows, budgetBytes);
    return true; // one at a time
  }
  return false;
}

void Lightmaps::dropPreloads() {
  for (auto &[path, ahead] : m_ahead)
    ahead.dropped = true;
}

GLuint Lightmaps::texture() {
  if (m_texture)
    return m_texture;
  if (!m_empty) {
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous);
    m_empty = makeArray(1, 1);
    glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(previous));
  }
  return m_empty;
}

void Lightmaps::apply(const Shader &shader) const {
  if (m_active.empty())
    return; // nothing is drawn with one
  glm::vec4 info[kMaxLightmaps];
  for (size_t i = 0; i < m_active.size(); ++i) {
    const Slot &slot = m_slots.at(m_active[i].first);
    info[i] = glm::vec4(slot.intensity, slot.firstFlicker, slot.data.layersPerPage - slot.data.flickerLayers,
                        slot.data.flickerLayers);
  }
  glm::vec4 flickers[kMostFlickers / 4];
  for (int i = 0; i < kMostFlickers; ++i)
    flickers[i / 4][i % 4] = m_flickers[i];
  shader.setVec4Array("lightFlickers", flickers, kMostFlickers / 4);
  shader.setVec4Array("lightmapInfo", info, static_cast<int>(m_active.size()));
}

void Lightmaps::shutdown() {
  if (m_texture)
    glDeleteTextures(1, &m_texture);
  if (m_empty)
    glDeleteTextures(1, &m_empty);
  *this = Lightmaps();
}
