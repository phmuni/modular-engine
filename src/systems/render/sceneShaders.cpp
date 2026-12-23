#include "systems/render/sceneShaders.h"

namespace {
struct Source {
  const char *vertex;
  const char *fragment;
  const char *defines;
};

// In the enum's order
constexpr Source kSources[] = {
    {"skybox.vert", "skybox.frag", ""},
    {"editorGrid.vert", "editorGrid.frag", ""},
    {"terrain.vert", "surface.frag", "#define TERRAIN\n"},
    {"terrain.vert", "surface.frag", "#define TERRAIN\n#define PREPASS\n"},
    {"terrain.vert", "", "#define DEPTH_ONLY\n"},
    {"decal.vert", "surface.frag", "#define DECAL\n"},
    {"decal.vert", "surface.frag", "#define DECAL\n#define MULTIPLY\n"},
    {"impostor.vert", "surface.frag", "#define IMPOSTOR\n#define CUT_OUT\n"},
    {"impostor.vert", "surface.frag", "#define IMPOSTOR\n#define CUT_OUT\n#define PREPASS\n"},
    {"surface.vert", "surface.frag", "#define IMPOSTOR_CAPTURE\n#define CUT_OUT\n"},
};
static_assert(std::size(kSources) == static_cast<size_t>(SceneShader::Count));
} // namespace

const Shader &SceneShaders::get(SceneShader which) {
  std::optional<Shader> &shader = m_shaders[static_cast<size_t>(which)];
  if (!shader) {
    const Source &source = kSources[static_cast<size_t>(which)];
    shader.emplace(source.vertex, source.fragment, source.defines);
  }
  return *shader;
}
