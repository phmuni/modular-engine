#pragma once
// GLSL to the SPIR-V that gpu::createShader takes. From any thread.

#include "gpu/types.h"
#include <functional>
#include <string>
#include <vector>

namespace gpu {

struct ShaderSource {
  Stage stage = Stage::Vertex;
  std::string name; // of its file, in errors and for the paths of its #includes
  std::string text;
  std::string defines; // lines put before its own: "#define SKINNED\n"
};

struct CompiledShader {
  std::vector<uint32_t> spirv; // empty: it has errors
  std::string errors;          // one per line, as file:line: message
};

// Gives the text of a file a shader includes, by the name it wrote; false when there is none. A file goes
// into a shader once: including it again adds nothing.
using IncludeReader = std::function<bool(const std::string &name, std::string &text)>;

// The extensions the engine's shaders use are on for all of them, and HALF_FLOATS is defined when `halfFloats`
// What the result depends on besides its arguments, for whoever keeps it: the compiler's version, and what is put
// before every shader
const std::string &shaderCompilerVersion();
CompiledShader compileShader(const ShaderSource &source, const IncludeReader &include, bool halfFloats);

} // namespace gpu
