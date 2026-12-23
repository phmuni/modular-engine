#pragma once
// The shaders a surface is drawn with: one for each way a frame draws it, compiled when first asked for. There is one
// set for the standard surface and one for each material's own shader (customShader.h).

#include "rendering/resources/customShader.h"
#include "rendering/resources/shader.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>

enum class SurfacePass : uint8_t {
  Depth,         // only where it is: shadows, and the depth prepass
  Prepass,       // its depth and what the screen-space effects want to know of it
  PrepassCutOut, // the same of one with holes
  Lit,
  LitCutOut,
  Transparent, // lit, over what is behind it
  Motion,      // how far it moved since the last frame, for the temporal antialiasing
  Count
};

class SurfaceShaders {
public:
  SurfaceShaders() = default; // the standard surface's
  // Those of the file `path`, read as `code`
  SurfaceShaders(const std::string &path, const CustomShaderCode &code);

  // Not valid when it does not compile (the log says why)
  const Shader &get(SurfacePass pass);
  // What the engine's files are compiled with when they include that code
  static std::string definesFor(const CustomShaderCode &code);
  bool isCompiled(SurfacePass pass) const { return m_shaders[static_cast<size_t>(pass)].has_value(); }

private:
  std::array<std::optional<Shader>, static_cast<size_t>(SurfacePass::Count)> m_shaders;
  std::optional<CustomShaderText> m_custom;
  std::string m_defines;
  bool m_cutsHoles = false;
};
