#pragma once
// Model component referencing a mesh and its materials.

#include <cstdint>
#include <vector>

struct Model {
  uint32_t meshHandle{0};
  std::vector<uint32_t> materialHandles{};
  float opacity{1.0f};
  // Drawn at a coarser level of detail when it is far enough that the difference is under a pixel (see Mesh::lodCount);
  // false keeps it at its full detail
  bool lod{true};
  // The level it was drawn at in the last frame (0 is full detail). Set by the render system; not saved.
  int lodLevel{0};

  Model() = default;
  Model(uint32_t mesh, std::vector<uint32_t> materials, float modelOpacity = 1.0f)
      : meshHandle(mesh), materialHandles(std::move(materials)), opacity(modelOpacity) {}
};