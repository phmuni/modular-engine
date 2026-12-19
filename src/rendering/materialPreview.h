#pragma once
// The editor's material previews: a sphere with the material, in a fixed studio light (materialPreview.frag), drawn
// into a texture of its own for the inspector and the Assets panel. A preview is drawn when first asked for and again
// when the material changes (its values or textures), a few a frame; those not asked for in a while are let go.
// A custom shader's surface() does not run in it: the material's own values show.

#include <glad/glad.h>

#include <cstdint>
#include <memory>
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
  GLuint request(uint32_t materialHandle);
  // Draws up to `budget` asked-for previews whose material changed, leaving the GL state as it found it; how many
  void update(ResourceSystem &resources, int budget = 2);
  // What the material looks like to the preview: a change to it draws the preview again
  static uint64_t materialHash(ResourceSystem &resources, uint32_t materialHandle);

  int drawCount() const { return m_drawCount; }
  size_t entryCount() const { return m_entries.size(); }

private:
  struct Entry {
    GLuint texture = 0;
    uint64_t hash = 0;
    uint64_t wantedFrame = 0;
  };
  bool ensureResources();
  bool draw(ResourceSystem &resources, uint32_t materialHandle, Entry &entry); // false: not drawn
  void forgetOld();

  std::unordered_map<uint32_t, Entry> m_entries;
  uint64_t m_frame = 0;
  int m_drawCount = 0;
  bool m_failed = false;
  std::unique_ptr<Shader> m_shader;
  GLuint m_vao = 0, m_vbo = 0, m_ebo = 0, m_fbo = 0, m_depth = 0, m_white = 0;
  GLsizei m_indexCount = 0;
};
