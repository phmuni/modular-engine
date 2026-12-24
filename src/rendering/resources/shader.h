#pragma once
// A vertex and a fragment shader that draw together, or a compute shader, from the GLSL files of assets/shaders. What
// they are given is in rendering/shaderTypes.h.

#include "gpu/owned.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A material's own shader (customShader.h) for the two stages, included where their files say "the material's shader".
// `path` names its file in errors.
struct CustomShaderText {
  std::string path;
  std::string vertex;
  std::string fragment;
};

class Shader {
public:
  Shader();
  // Files of assets/shaders; without a fragment one it writes depth alone. `defines` ("#define CUT_OUT\n") choose what
  // the files compile to. Its errors go to the log, and it is not valid then.
  explicit Shader(std::string_view vertexFile, std::string_view fragmentFile = {}, std::string_view defines = {},
                  const CustomShaderText *custom = nullptr);
  Shader(Shader &&other) noexcept;
  Shader &operator=(Shader &&other) noexcept;
  ~Shader();

  bool isValid() const;

  // Draws with it from now on, in the pass that is open
  void use(gpu::Blend blend = gpu::Blend::None, bool alphaToCoverage = false,
           gpu::Topology topology = gpu::Topology::Triangles) const;
  // The same with a blend for each target of the pass. `desc` has the formats of the pass and how to draw in it.
  void use(gpu::PipelineDesc desc) const;
  // Has the pipeline for this made on another thread, so that its first draw does not wait for it
  void prepare(gpu::PipelineDesc desc) const;

  // One made of a compute shader's file (.comp) alone: runs it, outside a pass, with these constants (gpu::dispatch)
  template <typename Push>
  void dispatch(const Push &constants, glm::uvec3 groups, const std::vector<gpu::Texture> &writes = {}) const {
    if (isValid())
      gpu::dispatch(gpu::computePipeline(first()), constants, groups, writes);
  }
  void prepareCompute() const; // as prepare()

  // Compiles again every shader there is whose files, or what they include, changed. One that no longer compiles stays
  // as it was. How many changed.
  static int reloadChanged();

  // What compiling has taken since it was last asked for
  struct CompileStats {
    int shaders = 0;
    double compileMs = 0.0;
    int fromCache = 0;
  };
  static CompileStats takeCompileStats();
  static void resetCompileStats();

private:
  struct Program;
  gpu::Shader first() const;          // the vertex or the compute one
  std::unique_ptr<Program> m_program; // none: made without files
};
