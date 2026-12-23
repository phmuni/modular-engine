#pragma once
// Terrain: ground made of a grid of heights, painted with up to four layers. The entity's Transform places its middle
// (it is never turned or scaled). Drawn by TerrainRenderer, solid through PhysicsSystem; the editor sculpts and paints
// it (Properties > Terrain).

#include "components/terrainData.h"
#include <array>
#include <glm/glm.hpp>
#include <memory>
#include <string>

// What one of the paints looks like
struct TerrainLayer {
  std::string texture;   // relative to assets/; none: just the color
  std::string normalMap; // likewise
  glm::vec3 color{1.0f}; // times the texture
  float tile = 4.0f;     // world units the texture covers before it repeats
  float roughness = 0.9f;

  bool operator==(const TerrainLayer &other) const {
    return texture == other.texture && normalMap == other.normalMap && color == other.color && tile == other.tile &&
           roughness == other.roughness;
  }
};

struct Terrain {
  static constexpr int kLayers = 4;

  std::string path;     // the file with the heights and the paint, relative to assets/
  float size = 256.0f;  // world units along each side
  float height = 80.0f; // from the lowest the ground can go to the highest; new ground is in the middle
  std::array<TerrainLayer, kLayers> layers = defaultLayers();
  // The heights and the paint. Shared by the copies an undo step or Play keeps: edit() before changing it.
  std::shared_ptr<TerrainData> data;

  // The data to change: a copy of its own when something else (an undo step) holds it too
  TerrainData &edit() {
    if (!data)
      data = std::make_shared<TerrainData>();
    else if (data.use_count() > 1) {
      data->busy = false; // the brush goes on with the copy
      data = std::make_shared<TerrainData>(*data);
    }
    return *data;
  }

  float spacing() const { return data ? size / static_cast<float>(data->samples - 1) : 1.0f; }

  static std::array<TerrainLayer, kLayers> defaultLayers() {
    std::array<TerrainLayer, kLayers> layers;
    layers[0].color = glm::vec3(0.30f, 0.43f, 0.17f); // grass
    layers[1].color = glm::vec3(0.42f, 0.31f, 0.20f); // dirt
    layers[2].color = glm::vec3(0.43f, 0.42f, 0.40f); // rock
    layers[3].color = glm::vec3(0.74f, 0.66f, 0.47f); // sand
    return layers;
  }
};
