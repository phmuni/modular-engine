#include "rendering/resources/shader.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/profiler.h"
#include "gpu/shaderCompiler.h"
#include "rendering/resources/shaderCache.h"
#include "rendering/shaderTypes.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <vector>

namespace {

Shader::CompileStats g_compileStats;

constexpr const char *kCustomInclude = "the material's shader"; // what the files of assets/shaders include it as

bool readShaderFile(const std::string &name, std::string &text) {
  std::ifstream file(EngineConfig::resolvePath("../assets/shaders/" + name));
  if (!file)
    return false;
  text.assign(std::istreambuf_iterator<char>(file), {});
  return true;
}

// Everything `text` includes, and what that includes, by name
void gatherIncludes(const std::string &text, const std::string *custom, std::map<std::string, std::string> &found) {
  static const std::string kInclude = "#include \"";
  for (size_t at = text.find(kInclude); at != std::string::npos; at = text.find(kInclude, at)) {
    at += kInclude.size();
    const std::string name = text.substr(at, text.find('"', at) - at);
    if (found.count(name) != 0)
      continue;
    std::string included;
    if (name == kCustomInclude && custom)
      included = *custom;
    else if (!readShaderFile(name, included))
      continue; // the compiler says so, if it gets there
    gatherIncludes(found.emplace(name, std::move(included)).first->second, custom, found);
  }
}

// A stage's text with all it depends on
struct StageText {
  gpu::ShaderSource source;
  std::map<std::string, std::string> includes;
  std::string key; // of the cache: another whenever any of it changes

  bool read(gpu::Stage stage, const std::string &file, const std::string &defines, const std::string *custom) {
    static const std::string constants = shaders::constants();
    source.stage = stage;
    source.name = file;
    source.defines = constants + defines;
    if (!readShaderFile(file, source.text)) {
      LOG_E("[Shader] Cannot open assets/shaders/%s", file.c_str());
      return false;
    }
    gatherIncludes(source.text, custom, includes);
    std::vector<std::string_view> texts{gpu::shaderCompilerVersion(), file, gpu::limits().halfFloats ? "16" : "32",
                                        source.defines, source.text};
    for (const auto &[name, text] : includes)
      texts.insert(texts.end(), {name, text});
    key = ShaderCache::makeKey(texts);
    return true;
  }
};

gpu::Shader compileStage(const StageText &stage, const CustomShaderText *custom) {
  const char *name = stage.source.name.c_str();
  std::string path;
  std::vector<uint32_t> spirv;
  if (ShaderCache::enabled()) {
    path = ShaderCache::entryPathForKey(stage.key);
    if (ShaderCache::readEntry(path, stage.key, spirv)) {
      ++g_compileStats.fromCache;
      return gpu::createShader(stage.source.stage, spirv, name);
    }
  }

  const auto include = [&stage](const std::string &file, std::string &text) {
    const auto found = stage.includes.find(file);
    if (found != stage.includes.end())
      text = found->second;
    return found != stage.includes.end();
  };
  gpu::CompiledShader compiled = gpu::compileShader(stage.source, include, gpu::limits().halfFloats);
  if (compiled.spirv.empty()) {
    const std::string shown = custom ? custom->path : std::string();
    for (size_t at = compiled.errors.find(kCustomInclude); at != std::string::npos;
         at = compiled.errors.find(kCustomInclude, at + shown.size()))
      compiled.errors.replace(at, std::char_traits<char>::length(kCustomInclude), shown);
    LOG_E("[Shader] %s does not compile:\n%s", custom ? shown.c_str() : name, compiled.errors.c_str());
    return {};
  }
  if (!path.empty())
    ShaderCache::writeEntry(path, stage.key, compiled.spirv);
  return gpu::createShader(stage.source.stage, compiled.spirv, name);
}

} // namespace

Shader::CompileStats Shader::takeCompileStats() { return std::exchange(g_compileStats, {}); }

void Shader::resetCompileStats() { g_compileStats = {}; }

// What a shader is made of, to make it again when its files change
struct Shader::Program {
  std::string vertexFile, fragmentFile, defines;
  std::optional<CustomShaderText> custom;
  std::string key; // of the texts it was last compiled from, or tried to
  gpu::OwnedShader vertex, fragment;

  Program() { all().push_back(this); }
  gpu::Stage firstStage() const {
    return std::filesystem::path(vertexFile).extension() == ".comp" ? gpu::Stage::Compute : gpu::Stage::Vertex;
  }
  ~Program() {
    std::vector<Program *> &programs = all();
    programs.erase(std::find(programs.begin(), programs.end(), this));
  }
  Program(const Program &) = delete;
  Program &operator=(const Program &) = delete;

  static std::vector<Program *> &all() {
    static std::vector<Program *> programs;
    return programs;
  }

  // False when nothing changed, or it does not compile: it stays as it was then
  bool compile() {
    PROFILE_SCOPE("shader compile");
    const uint64_t start = SDL_GetTicksNS();
    StageText vertexText, fragmentText;
    if (!vertexText.read(firstStage(), vertexFile, defines, custom ? &custom->vertex : nullptr))
      return false;
    if (!fragmentFile.empty() &&
        !fragmentText.read(gpu::Stage::Fragment, fragmentFile, defines, custom ? &custom->fragment : nullptr))
      return false;
    if (std::string texts = vertexText.key + fragmentText.key; texts == key)
      return false;
    else
      key = std::move(texts);
    const CustomShaderText *customText = custom ? &*custom : nullptr;
    gpu::OwnedShader newVertex = compileStage(vertexText, customText), newFragment;
    bool compiled = static_cast<bool>(newVertex);
    if (compiled && !fragmentFile.empty()) {
      newFragment = compileStage(fragmentText, customText);
      compiled = static_cast<bool>(newFragment);
    }
    if (compiled) {
      vertex = std::move(newVertex);
      fragment = std::move(newFragment);
      g_compileStats.shaders += fragmentFile.empty() ? 1 : 2;
    }
    g_compileStats.compileMs += static_cast<double>(SDL_GetTicksNS() - start) / 1e6;
    return compiled;
  }
};

Shader::Shader() = default;
Shader::Shader(Shader &&other) noexcept = default;
Shader &Shader::operator=(Shader &&other) noexcept = default;
Shader::~Shader() = default;

Shader::Shader(std::string_view vertexFile, std::string_view fragmentFile, std::string_view defines,
               const CustomShaderText *custom)
    : m_program(std::make_unique<Program>()) {
  m_program->vertexFile = vertexFile;
  m_program->fragmentFile = fragmentFile;
  m_program->defines = defines;
  if (custom)
    m_program->custom = *custom;
  m_program->compile();
}

bool Shader::isValid() const { return m_program && m_program->vertex; }

gpu::Shader Shader::first() const { return m_program ? gpu::Shader(m_program->vertex) : gpu::Shader(); }

void Shader::prepareCompute() const {
  if (isValid())
    gpu::prepareComputePipeline(first());
}

int Shader::reloadChanged() {
  int changed = 0;
  for (Program *program : Program::all())
    changed += program->compile() ? 1 : 0;
  return changed;
}

void Shader::use(gpu::Blend blend, bool alphaToCoverage, gpu::Topology topology) const {
  gpu::PipelineDesc desc = gpu::passFormats();
  desc.blends.fill(blend);
  desc.alphaToCoverage = alphaToCoverage;
  desc.topology = topology;
  use(desc);
}

void Shader::use(gpu::PipelineDesc desc) const {
  if (!isValid())
    return;
  desc.vertex = m_program->vertex;
  desc.fragment = m_program->fragment;
  gpu::setPipeline(gpu::pipeline(desc));
}

void Shader::prepare(gpu::PipelineDesc desc) const {
  if (!isValid())
    return;
  desc.vertex = m_program->vertex;
  desc.fragment = m_program->fragment;
  gpu::preparePipeline(desc);
}
