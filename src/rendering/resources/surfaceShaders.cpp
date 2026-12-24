#include "rendering/resources/surfaceShaders.h"

SurfaceShaders::SurfaceShaders(const std::string &path, const CustomShaderCode &code)
    : m_custom(CustomShaderText{path, code.vertexStage, code.fragmentStage}), m_defines(definesFor(code)),
      m_cutsHoles(code.cutsHoles) {}

std::string SurfaceShaders::definesFor(const CustomShaderCode &code) {
  std::string defines = "#define CUSTOM_SURFACE\n";
  if (code.paramsBytes > 0)
    defines += "#define CUSTOM_HAS_PARAMS\n";
  if (code.hasSurface)
    defines += "#define CUSTOM_HAS_SURFACE\n";
  if (code.hasVertex)
    defines += "#define CUSTOM_HAS_VERTEX\n";
  if (code.blend)
    defines += "#define CUSTOM_BLEND\n";
  if (code.refracts)
    defines += "#define CUSTOM_REFRACTS\n";
  return defines;
}

const Shader &SurfaceShaders::get(SurfacePass pass) {
  std::optional<Shader> &shader = m_shaders[static_cast<size_t>(pass)];
  if (shader)
    return *shader;
  const auto make = [&](const char *vertex, const char *fragment, const char *defines) {
    shader.emplace(vertex, fragment, m_defines + defines, m_custom ? &*m_custom : nullptr);
  };
  switch (pass) {
  case SurfacePass::Depth:
    if (m_cutsHoles)
      make("surface.vert", "shadow.frag", "");
    else
      make("surface.vert", "", "#define DEPTH_ONLY\n");
    break;
  case SurfacePass::Prepass:
    make("surface.vert", "surface.frag", "#define PREPASS\n");
    break;
  case SurfacePass::PrepassCutOut:
    make("surface.vert", "surface.frag", "#define PREPASS\n#define CUT_OUT\n");
    break;
  case SurfacePass::Lit:
    make("surface.vert", "surface.frag", "");
    break;
  case SurfacePass::LitCutOut:
    make("surface.vert", "surface.frag", "#define CUT_OUT\n");
    break;
  case SurfacePass::Transparent:
    make("surface.vert", "surface.frag", "#define TRANSPARENT\n");
    break;
  case SurfacePass::Motion:
  case SurfacePass::Count:
    make("motion.vert", "motion.frag", "");
    break;
  }
  return *shader;
}
