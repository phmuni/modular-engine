#pragma once
// Baked light probes at run time (see components/lightProbeVolume.h): the grids of the open scenes, read from their
// files, each in a 3D texture that the lit shader samples per pixel.
//
// A point holds its diffuse light as order-1 spherical harmonics (the first 4 coefficients of sphericalHarmonics.h per
// color channel). The texture is blocks of counts.x * counts.y * counts.z RGBA texels stacked along z: one per color
// channel with that channel's 4 coefficients, then one per light that flickers. The hardware's filtering blends the 8
// points around a pixel.

#include "components/lightProbeVolume.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "gpu/owned.h"
#include "rendering/lightFlicker.h"
#include "rendering/shaderTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <future>
#include <map>
#include <string>
#include <vector>

struct LightProbeData {
  using Point = std::array<glm::vec3, 4>; // the first coefficients of Sh9
  glm::ivec3 counts{0};
  glm::vec3 lo{0.0f}, hi{0.0f}; // the box when it was baked: where the points are
  uint64_t hash = 0;            // of what the bake depended on (Engine::isLightingStale)
  std::vector<Point> points;    // x fastest, then y, then z
  // The light of those that flicker (Light::flicker), which `points` do not have: up to 4, those that light the volume
  // most
  struct Flicker {
    BakedLightId light;
    glm::vec3 color{0.0f};         // of all it gives here: one of brightness 1
    std::vector<glm::vec4> values; // a point each: the coefficients of the brightness
  };
  static constexpr size_t kMaxFlickers = 4;
  std::vector<Flicker> flickers;

  bool valid() const {
    return counts.x >= 2 && counts.y >= 2 && counts.z >= 2 && counts.x <= LightProbeVolume::kMaxPerAxis &&
           counts.y <= LightProbeVolume::kMaxPerAxis && counts.z <= LightProbeVolume::kMaxPerAxis &&
           counts.x * counts.y * counts.z <= LightProbeVolume::kMaxPoints &&
           points.size() == static_cast<size_t>(counts.x) * counts.y * counts.z && flickers.size() <= kMaxFlickers &&
           std::all_of(flickers.begin(), flickers.end(),
                       [&](const Flicker &flicker) { return flicker.values.size() == points.size(); });
  }
  glm::vec3 pointPosition(int index) const {
    const glm::ivec3 at(index % counts.x, (index / counts.x) % counts.y, index / (counts.x * counts.y));
    return lo + (hi - lo) * glm::vec3(at) / glm::vec3(counts - 1);
  }
};

bool writeLightProbeFile(const std::string &path, const LightProbeData &data);
// `why` says what was wrong; `missing` whether the file is simply not there
bool readLightProbeFile(const std::string &path, LightProbeData &data, std::string &why, bool &missing);

class LightProbes {
public:
  // Follows the scene's LightProbeVolume components: reads new files, forgets gone ones.
  void update(ComponentManager &componentManager);
  // Whether a new volume's file is read on another thread, the volume lighting nothing until it is in (as
  // Cubemaps::setSpread)
  void setSpread(bool spread) { m_spread = spread; }
  // Volumes whose file is being read
  int waitingCount() const { return m_reading; }
  // Replaces a volume's data (a bake's result); `source` is the bakedPath it stands for
  void setData(Entity entity, LightProbeData data, const std::string &source);
  const LightProbeData *data(Entity entity) const;
  // Volumes with data that are not hidden
  int volumeCount() const { return static_cast<int>(m_active.size()); }
  // How bright the lights that flicker are at a moment; one that is not there any more, or is elsewhere, is off
  void updateFlickers(ComponentManager &componentManager, float time);
  // Gives a view those nearest the camera, up to shaders::kMaxLightVolumes
  void fill(shaders::FrameData &frame) const;
  void shutdown();

private:
  struct FileRead {
    LightProbeData data;
    std::string why;
    bool ok = false;
  };
  struct Slot {
    LightProbeData data;
    bool hasData = false;
    bool hidden = false;
    std::string sourcePath, triedPath;
    std::future<FileRead> reading; // of triedPath
    gpu::OwnedTexture texture;     // none: `data` is not on the GPU yet
    float blend = 1.0f, intensity = 1.0f;
    float brightness[LightProbeData::kMaxFlickers] = {};
  };
  std::map<Entity, Slot> m_slots;
  std::vector<Slot *> m_active; // with data and not hidden
  bool m_spread = false;
  int m_reading = 0;

  static void upload(Slot &slot);
};
