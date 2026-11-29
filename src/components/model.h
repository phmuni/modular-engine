#pragma once
// Model component referencing a mesh and its materials.

#include <cstdint>
#include <vector>

// Whether a model hides what is behind it from the occlusion culling (see RenderSystem::setOcclusionCulling)
enum class OccluderMode {
  Auto,   // large, opaque, static (no body or a static one) models on screen
  Always, // whenever it is opaque and drawn from its own triangles (not skinned, no custom shader): a moving platform
  Never,  // never, however large
};

struct Model {
  uint32_t meshHandle{0};
  std::vector<uint32_t> materialHandles{};
  float opacity{1.0f};
  // Drawn at a coarser level of detail when it is far enough that the difference is under a pixel (see Mesh::lodCount);
  // false keeps it at its full detail
  bool lod{true};
  // Occlusion culling: what this model hides (Occluder) and whether it is hidden when something in front covers it
  // (Occludable; off for things that must always be drawn, whose draw has an effect beyond their own pixels)
  OccluderMode occluder{OccluderMode::Auto};
  bool occludable{true};
  // The level it was drawn at in the last frame (0 is full detail). Set by the render system; not saved.
  int lodLevel{0};

  Model() = default;
  Model(uint32_t mesh, std::vector<uint32_t> materials, float modelOpacity = 1.0f)
      : meshHandle(mesh), materialHandles(std::move(materials)), opacity(modelOpacity) {}
};