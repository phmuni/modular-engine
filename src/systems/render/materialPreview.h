#pragma once
// The editor's material previews: a sphere with the material, in a fixed studio light (materialPreview.frag), drawn
// into a texture of its own for the inspector and the Assets panel. A preview is drawn when first asked for and again
// when the material changes (its values or textures), a few a frame; those not asked for in a while are let go.
// A custom shader's surface() and vertex() run in it (a variant of the preview shader per file); one that does not
// compile there (it uses something only the lit shader has) shows the material's own values.

#include "gpu/owned.h"
#include "rendering/resources/shader.h"
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

class ResourceSystem;
struct CustomShader;

class MaterialPreview {
public:
  static constexpr int kSize = 256; // drawn at twice the size it is mostly shown, then mipmapped
  static constexpr uint64_t kForgetFrames = 600;
  static constexpr int kMaxEntries = 256;

  // The preview texture of a material (none until it is first drawn; the last one while a new one waits). Its rows go
  // up: show it with the texture coordinates flipped (uv0 0,1 and uv1 1,0).
  // `live`: drawn again every frame it is asked for (a shader that moves with time, in the shader graph window)
  gpu::Texture request(uint32_t materialHandle, bool live = false);
  // Draws up to `budget` asked-for previews whose material changed
  void update(ResourceSystem &resources, int budget = 2);
  // What the material looks like to the preview: a change to it draws the preview again
  static uint64_t materialHash(ResourceSystem &resources, uint32_t materialHandle);

  int drawCount() const { return m_drawCount; }
  // Whether a custom shader's own code ran in its last preview (false: not drawn yet, or the plain preview stood in)
  bool runsCustomShader(const std::string &path) const {
    auto it = m_custom.find(path);
    return it != m_custom.end() && it->second.ran;
  }
  size_t entryCount() const { return m_entries.size(); }

private:
  struct Entry {
    gpu::OwnedTexture texture;
    uint64_t hash = 0;
    uint64_t wantedFrame = 0;
    uint64_t liveFrame = 0; // the last frame it was asked for live (0: never)
  };
  struct CustomVariant {
    std::optional<Shader> shaders[2]; // opaque and blending; not valid when the source does not compile here
    std::string source;               // what they were made from
    bool ran = false;
  };
  CustomVariant &customVariant(const CustomShader &custom);
  const Shader &shaderFor(const CustomShader *custom, bool blending);
  void makeSphere();
  bool draw(ResourceSystem &resources, uint32_t materialHandle, Entry &entry); // false: not drawn
  void forgetOld();

  std::unordered_map<uint32_t, Entry> m_entries;
  std::unordered_map<std::string, CustomVariant> m_custom; // by shader path
  uint64_t m_frame = 0;
  int m_drawCount = 0;
  std::optional<Shader> m_shaders[2];     // of the materials without a shader of their own: opaque and blending
  gpu::OwnedBuffer m_vertices, m_indices; // a sphere's
  uint32_t m_indexCount = 0;
  gpu::OwnedTexture m_depth;
};
