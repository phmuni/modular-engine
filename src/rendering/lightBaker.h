#pragma once
// The lighting bake's calculation (see Engine::bakeLighting): a path tracer on the CPU, over a copy of the scene's
// static triangles and lights, on as many threads as the machine has. It knows nothing of the GPU or of entities.
//
// It fills two kinds of thing: lightmaps (for each texel of a surface: the light reaching it, the direction most of it
// comes from, and which lights its shadows leave) and grids of light probes (for each point: the light reaching it from
// every direction). Light is in the lit shader's units: a number here times a surface's albedo is what it shows.

#include "rendering/lightProbes.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <thread>
#include <vector>

struct LightBakeScene {
  static constexpr int kMaxFlickers = 32;
  struct Material {
    glm::vec3 albedo{0.8f};   // linear
    glm::vec3 emission{0.0f}; // linear
    bool doubleSided = false;
  };
  struct Triangle {
    glm::vec3 position[3];
    glm::vec3 normal[3];
    uint32_t material = 0;
    int owner = -1; // whose it is: a light does not shine through any owner but its own (see Light::owner)
  };
  struct Light {
    int type = 1; // as LightType: 0 directional, 1 point, 2 spot
    glm::vec3 position{0.0f};
    glm::vec3 direction{0.0f, -1.0f, 0.0f}; // unit length
    glm::vec3 color{1.0f};                  // linear, times the intensity
    float range = 25.0f;
    float cutOff = 0.0f, outerCutOff = 0.0f; // cosines
    bool baked = false;                      // its direct light goes into the result too, not just what it bounces
    int channel = -1;                        // 0-3: where its shadows go in the lightmaps' masks (-1: nowhere)
    int flicker = -1; // below kMaxFlickers: its light is kept apart from the rest, numbered so (Light::flicker)
    int flickerSlot =
        0;          // 0-3: which of a texel's LightBakeFlickers it goes to; of those in one, the strongest there does
    int owner = -1; // triangles of this owner do not block it: the lamp it is in
  };
  // The sky's light: one color from everywhere, or six cube faces (+X -X +Y -Y +Z -Z) of skySize squared, as a cube map
  // is read, times that color
  glm::vec3 skyColor{0.0f};
  std::array<std::vector<glm::vec3>, 6> skyFaces;
  int skySize = 0;
  float skyRotation = 0.0f; // radians around +Y

  std::vector<Material> materials;
  std::vector<Triangle> triangles;
  std::vector<Light> lights;
};

struct LightBakeSettings {
  int samples = 256; // paths per texel (a probe takes twice as many)
  int bounces = 3;
};

// Something that gets a lightmap: triangles of the scene, with their places in a rectangle of texels
struct LightBakeSurface {
  size_t firstTriangle = 0, triangleCount = 0;
  std::vector<glm::vec2> uvs; // three per triangle, in texels
  int width = 0, height = 0;
};

struct LightBakeTexel {
  glm::vec3 light{0.0f};
  glm::vec3 direction{
      0.0f};            // the average direction of the light, by luminance: shorter the more it comes from all over
  glm::vec4 mask{1.0f}; // per channel, how much of the light's direct light arrives
};

// The light of the lights that flicker, on a texel (LightBakeTexel::light does not have it)
struct LightBakeFlickers {
  glm::vec3 light[4] = {};
  uint8_t which[4] = {}; // LightBakeScene::Light::flicker + 1; 0: none
};
// The same on a grid's points: one of the lights
struct LightBakeGridFlicker {
  size_t light = 0; // in LightBakeScene::lights
  glm::vec3 color{0.0f};
  std::vector<glm::vec4> values; // LightProbeData::Flicker
};

struct LightBakeGrid {
  glm::ivec3 counts{2};
  glm::vec3 lo{0.0f}, hi{1.0f};
};

// Runs in the background from its construction to its destruction (which stops it)
class LightBaker {
public:
  LightBaker(LightBakeScene scene, LightBakeSettings settings, std::vector<LightBakeSurface> surfaces,
             std::vector<LightBakeGrid> grids);
  ~LightBaker();
  LightBaker(const LightBaker &) = delete;
  LightBaker &operator=(const LightBaker &) = delete;

  bool done() const { return m_running.load() == 0; }
  float progress() const; // 0 to 1
  // Until it is done; call it before reading the results, which it puts the last touches to
  void wait();

  // Once wait() is through:
  // Every texel of a surface, row by row; those no triangle covers are filled from the ones around them
  const std::vector<LightBakeTexel> &texels(size_t surface) const { return m_texels[surface]; }
  // As `texels`; empty when no light flickers
  const std::vector<LightBakeFlickers> &flickers(size_t surface) const { return m_flickers[surface]; }
  int width(size_t surface) const; // of its rectangle: a row
  const std::vector<LightProbeData::Point> &points(size_t grid) const { return m_points[grid]; }
  const std::vector<LightBakeGridFlicker> &gridFlickers(size_t grid) const { return m_gridFlickers[grid]; }

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
  std::vector<std::vector<LightBakeTexel>> m_texels;
  std::vector<std::vector<LightBakeFlickers>> m_flickers;
  std::vector<std::vector<LightProbeData::Point>> m_points;
  std::vector<std::vector<LightBakeGridFlicker>> m_gridFlickers;
  std::vector<std::thread> m_threads;
  std::atomic<size_t> m_next{0}, m_finished{0};
  std::atomic<int> m_running{0};
  std::atomic<bool> m_stop{false};
  size_t m_jobs = 0;
  void work();
};
