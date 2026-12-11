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

// Auto: static when nothing can be seen to move it (Engine::isStaticModel)
enum class StaticMode { Auto, Yes, No };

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
  // Whether baked lighting (Engine::bakeLighting) sees this model, so light bounces off it and it blocks light: only
  // what never moves should. It can still be moved; the bake just does not follow.
  StaticMode staticMode{StaticMode::Auto};
  // Static models, in a scene with a Lightmap: its resolution for this one, times the Lightmap's (0: no lightmap; the
  // light probes light it, which is enough for something small)
  float lightmapScale{1.0f};
  // The level it was drawn at in the last frame (0 is full detail). Set by the render system; not saved.
  int lodLevel{0};
  // Parts hidden on this entity (indexed by submesh, 1 = hidden); empty when every part is shown
  std::vector<uint8_t> hiddenParts{};

  bool isPartVisible(size_t part) const { return part >= hiddenParts.size() || hiddenParts[part] == 0; }
  bool hasHiddenParts() const {
    for (uint8_t hidden : hiddenParts)
      if (hidden)
        return true;
    return false;
  }
  void setPartVisible(size_t part, bool visible) {
    if (visible) {
      if (part < hiddenParts.size())
        hiddenParts[part] = 0;
      while (!hiddenParts.empty() && hiddenParts.back() == 0)
        hiddenParts.pop_back();
    } else {
      if (part >= hiddenParts.size())
        hiddenParts.resize(part + 1, 0);
      hiddenParts[part] = 1;
    }
  }

  Model() = default;
  Model(uint32_t mesh, std::vector<uint32_t> materials, float modelOpacity = 1.0f)
      : meshHandle(mesh), materialHandles(std::move(materials)), opacity(modelOpacity) {}
};