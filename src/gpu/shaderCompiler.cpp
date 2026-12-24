#include "gpu/shaderCompiler.h"
#include <SPIRV/GlslangToSpv.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <memory>
#include <regex>
#include <set>
#include <sstream>

namespace gpu {
namespace {

// The language every shader is written in: what it would otherwise repeat in its first lines
constexpr const char *kPreamble = "#extension GL_GOOGLE_include_directive : require\n"
                                  "#extension GL_EXT_buffer_reference : require\n"
                                  "#extension GL_EXT_buffer_reference_uvec2 : require\n"
                                  "#extension GL_EXT_scalar_block_layout : require\n"
                                  "#extension GL_EXT_nonuniform_qualifier : require\n"
                                  "#extension GL_EXT_samplerless_texture_functions : require\n"
                                  "#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require\n"
                                  "#extension GL_EXT_shader_image_load_formatted : require\n"
                                  "#extension GL_EXT_texture_shadow_lod : require\n";

class Includer : public glslang::TShader::Includer {
public:
  explicit Includer(const IncludeReader &reader) : m_reader(reader) {}

  IncludeResult *includeLocal(const char *name, const char *, size_t) override {
    auto text = std::make_unique<std::string>();
    if (m_seen.count(name) == 0) {
      if (!m_reader || !m_reader(name, *text))
        return nullptr; // and glslang asks once more, as includeSystem
      m_seen.insert(name);
    }
    const std::string &kept = *text;
    return new IncludeResult(name, kept.data(), kept.size(), text.release());
  }
  IncludeResult *includeSystem(const char *name, const char *from, size_t depth) override {
    return includeLocal(name, from, depth);
  }
  void releaseInclude(IncludeResult *result) override {
    if (!result)
      return;
    delete static_cast<std::string *>(result->userData);
    delete result;
  }

private:
  const IncludeReader &m_reader;
  std::set<std::string> m_seen; // each file goes in once, whoever asks for it again
};

EShLanguage languageOf(Stage stage) {
  return stage == Stage::Vertex ? EShLangVertex : stage == Stage::Fragment ? EShLangFragment : EShLangCompute;
}

// glslang's "ERROR: file:12: 'x' : undeclared identifier" as "file:12: 'x' : undeclared identifier", without its totals
std::string readable(const std::string &log) {
  static const std::regex kTotal("^\\d+ compilation errors?\\..*");
  std::string result, line;
  for (std::istringstream lines(log); std::getline(lines, line);) {
    if (line.rfind("ERROR: ", 0) != 0)
      continue;
    line.erase(0, 7);
    if (!std::regex_match(line, kTotal))
      result += (result.empty() ? "" : "\n") + line;
  }
  return result.empty() ? log : result;
}

} // namespace

const std::string &shaderCompilerVersion() {
  static const std::string version = [] {
    const glslang::Version v = glslang::GetVersion();
    return "glslang " + std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch) + "\n" +
           kPreamble;
  }();
  return version;
}

CompiledShader compileShader(const ShaderSource &source, const IncludeReader &include, bool halfFloats) {
  static const bool started = glslang::InitializeProcess(); // for the life of the program
  CompiledShader result;
  if (!started) {
    result.errors = source.name + ": the shader compiler did not start";
    return result;
  }
  const EShLanguage language = languageOf(source.stage);
  glslang::TShader shader(language);
  const char *text = source.text.c_str();
  const int length = static_cast<int>(source.text.size());
  const char *name = source.name.c_str();
  shader.setStringsWithLengthsAndNames(&text, &length, &name, 1);
  const std::string preamble = kPreamble + std::string(halfFloats ? "#define HALF_FLOATS\n" : "") + source.defines;
  shader.setPreamble(preamble.c_str());
  shader.setEnvInput(glslang::EShSourceGlsl, language, glslang::EShClientVulkan, 100);
  shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_3);
  shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_6);
  const auto messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
  Includer includer(include);
  if (!shader.parse(GetDefaultResources(), 460, false, messages, includer)) {
    result.errors = readable(shader.getInfoLog());
    return result;
  }
  glslang::TProgram program;
  program.addShader(&shader);
  if (!program.link(messages)) {
    result.errors = source.name + ": " + readable(program.getInfoLog());
    return result;
  }
  glslang::SpvOptions options;
  options.disableOptimizer = true; // the driver optimizes
  glslang::GlslangToSpv(*program.getIntermediate(language), result.spirv, &options);
  return result;
}

} // namespace gpu
