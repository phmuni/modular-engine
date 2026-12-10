#pragma once
// Baked light probes at run time (see components/lightProbeVolume.h): the grids of the open scenes, read from their
// files, in one 3D texture that the lit shader samples per pixel.
//
// A point holds its diffuse light as order-1 spherical harmonics (the first 4 coefficients of sphericalHarmonics.h per
// color channel). In the texture a volume is three blocks of counts.x * counts.y * counts.z RGBA texels, one per color
// channel with that channel's 4 coefficients, stacked along z; volumes follow one another along z. The hardware's
// filtering blends the 8 points around a pixel.

#include "components/lightProbeVolume.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "rendering/resources/shader.h"
#include <array>
#include <cstdint>
#include <glad/glad.h>
#include <map>
#include <string>
#include <vector>

struct LightProbeData {
  using Point = std::array<glm::vec3, 4>; // the first coefficients of Sh9
  glm::ivec3 counts{0};
  glm::vec3 lo{0.0f}, hi{0.0f}; // the box when it was baked: where the points are
  uint64_t hash = 0;            // of what the bake depended on (Engine::isLightingStale)
  std::vector<Point> points;    // x fastest, then y, then z

  bool valid() const {
    return counts.x >= 2 && counts.y >= 2 && counts.z >= 2 && counts.x <= LightProbeVolume::kMaxPerAxis &&
           counts.y <= LightProbeVolume::kMaxPerAxis && counts.z <= LightProbeVolume::kMaxPerAxis &&
           counts.x * counts.y * counts.z <= LightProbeVolume::kMaxPoints &&
           points.size() == static_cast<size_t>(counts.x) * counts.y * counts.z;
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
  static constexpr int kMaxVolumes = 8; // used at once: those nearest the camera

  // Follows the scene's LightProbeVolume components: reads new files, forgets gone ones. Needs the GL context.
  void update(ComponentManager &componentManager);
  // Replaces a volume's data (a bake's result); `source` is the bakedPath it stands for
  void setData(Entity entity, LightProbeData data, const std::string &source);
  // Back to what the volume's file holds
  void reload(Entity entity);
  const LightProbeData *data(Entity entity) const;
  // Volumes with data that are not hidden
  int volumeCount() const { return static_cast<int>(m_active.size()); }
  // Always a 3D texture, so the sampler is never left with another kind
  GLuint texture();
  // The lit shader's volume uniforms, for a view
  void apply(const Shader &shader, const glm::vec3 &viewPos) const;
  void shutdown();

private:
  struct Slot {
    LightProbeData data;
    bool hasData = false;
    bool hidden = false;
    std::string sourcePath, triedPath;
    uint64_t revision = 0;
    float blend = 1.0f, intensity = 1.0f;
    int firstLayer = 0; // in the texture
  };
  std::map<Entity, Slot> m_slots;
  std::vector<std::pair<Entity, uint64_t>> m_active; // what the texture holds: the volume and its data's revision
  GLuint m_texture = 0;
  GLuint m_empty = 0;
  glm::ivec3 m_size{1};
  uint64_t m_nextRevision = 1;

  void rebuild();
};
