#pragma once
// The editor's material previews: a sphere with the material, in a fixed studio light (materialPreview.frag), drawn
// into a texture of its own for the inspector and the Assets panel. A preview is drawn when first asked for and again
// when the material changes (its values or textures), a few a frame; those not asked for in a while are let go.
// A custom shader's surface() and vertex() run in it (a variant of the preview shader per file); one that does not
// compile there (it uses something only the lit shader has) shows the material's own values.

#include <glad/glad.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

class ResourceSystem;
class Shader;

class MaterialPreview {
public:
  static constexpr int kSize = 256; // drawn at twice the size it is mostly shown, then mipmapped
  static constexpr uint64_t kForgetFrames = 600;
  static constexpr int kMaxEntries = 256;

  MaterialPreview();
  ~MaterialPreview();
  MaterialPreview(const MaterialPreview &) = delete;
  MaterialPreview &operator=(const MaterialPreview &) = delete;

  // The preview texture of a material (0 until it is first drawn; the last one while a new one waits). Stored bottom
  // row first, as GL draws: show it with the texture coordinates flipped (uv0 0,1 and uv1 1,0).
  // `live`: drawn again every frame it is asked for (a shader that moves with time, in the shader graph window)
  GLuint request(uint32_t materialHandle, bool live = false);
  // Draws up to `budget` asked-for previews whose material changed, leaving the GL state as it found it; how many
  void update(ResourceSystem &resources, int budget = 2);
  // What the material looks like to the preview: a change to it draws the preview again
  static uint64_t materialHash(ResourceSystem &resources, uint32_t materialHandle);

  int drawCount() const { return m_drawCount; }
  // Whether a custom shader's own code ran in its last preview (false: not drawn yet, or the plain preview stood in)
  bool runsCustomShader(const std::string &path) const {
    auto it = m_custom.find(path);
    return it != m_custom.end() && it->second.shader != nullptr;
  }
  size_t entryCount() const { return m_entries.size(); }

private:
  struct Entry {
    GLuint texture = 0;
    uint64_t hash = 0;
    uint64_t wantedFrame = 0;
    uint64_t liveFrame = 0; // the last frame it was asked for live (0: never)
  };
  struct CustomVariant {
    std::unique_ptr<Shader> shader; // null when this source did not compile here
    std::string source;             // what it was made from
  };
  Shader *customVariant(ResourceSystem &resources, const std::string &path);
  bool ensureResources();
  bool draw(ResourceSystem &resources, uint32_t materialHandle, Entry &entry); // false: not drawn
  void forgetOld();

  std::unordered_map<uint32_t, Entry> m_entries;
  std::unordered_map<std::string, CustomVariant> m_custom; // by shader path
  uint64_t m_frame = 0;
  int m_drawCount = 0;
  bool m_failed = false;
  std::unique_ptr<Shader> m_shader;
  GLuint m_vao = 0, m_vbo = 0, m_ebo = 0, m_fbo = 0, m_depth = 0, m_white = 0;
  GLsizei m_indexCount = 0;
};
