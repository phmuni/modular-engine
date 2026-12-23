// Shader graphs: the node kinds, the file and the compiler to surface shader text (see shaderGraph.h).

#include "rendering/resources/shaderGraph.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

using json = nlohmann::json;

namespace {
const glm::vec4 kZero(0.0f);
const glm::vec4 kOne(1.0f);

std::vector<ShaderGraphSpec> makeSpecs() {
  std::vector<ShaderGraphSpec> s;
  // The output: what the graph changes
  s.push_back({"output",
               "Output",
               "",
               {{"Base Color", 3, kOne},
                {"Alpha", 1, kOne},
                {"Emission", 3, kZero},
                {"Metallic", 1, kZero},
                {"Roughness", 1, glm::vec4(0.5f)},
                {"Occlusion", 1, kOne},
                {"Normal", 3, glm::vec4(0, 1, 0, 0)},
                {"Refraction", 1, kZero},
                {"Alpha Clip", 1, glm::vec4(0.5f)},
                {"Vertex Offset", 3, kZero}},
               {},
               false,
               false,
               "What the graph changes; an input not connected keeps the material's value"});
  // Inputs
  s.push_back({"uv", "UV", "Input", {}, {{"UV", 2}}, false, false, "The mesh's texture coordinates"});
  s.push_back({"position", "World Position", "Input", {}, {{"Position", 3}}, false, false, "In world space"});
  s.push_back({"localPosition",
               "Local Position",
               "Input",
               {},
               {{"Position", 3}},
               false,
               true,
               "In the model's own space; only for Vertex Offset"});
  s.push_back({"normal",
               "Normal",
               "Input",
               {},
               {{"Normal", 3}},
               false,
               false,
               "World space; in the pixel stage, after the material's normal map"});
  s.push_back(
      {"viewDir", "View Direction", "Input", {}, {{"Direction", 3}}, true, false, "From the surface to the camera"});
  s.push_back({"time", "Time", "Input", {}, {{"Time", 1}}, false, false, "Seconds of game time (also while editing)"});
  s.push_back({"material",
               "Material",
               "Input",
               {},
               {{"Base Color", 3}, {"Alpha", 1}, {"Metallic", 1}, {"Roughness", 1}, {"Occlusion", 1}},
               true,
               false,
               "The material's own values (its color and textures)"});
  s.push_back({"float", "Float", "Input", {}, {{"Value", 1}}});
  s.push_back({"vector2", "Vector 2", "Input", {}, {{"Value", 2}}});
  s.push_back({"vector3", "Vector 3", "Input", {}, {{"Value", 3}}});
  s.push_back({"color", "Color", "Input", {}, {{"Color", 4}}, false, false, "RGBA; to a 3-wide input, the RGB"});
  s.push_back({"parameter",
               "Parameter",
               "Input",
               {},
               {{"Value", 0}},
               false,
               false,
               "A value each material sets (in the inspector), with a default"});
  s.push_back({"texture",
               "Texture",
               "Input",
               {{"UV", 2}},
               {{"RGBA", 4}, {"RGB", 3}, {"R", 1}, {"G", 1}, {"B", 1}, {"A", 1}},
               false,
               false,
               "A texture each material sets (white until it does); at most 4 per graph"});
  // Math: as wide as the widest input
  const auto unary = [&s](const char *kind, const char *title, const char *help = "") {
    s.push_back({kind, title, "Math", {{"In", 0}}, {{"Out", 0}}, false, false, help});
  };
  s.push_back({"add", "Add", "Math", {{"A", 0}, {"B", 0}}, {{"Out", 0}}});
  s.push_back({"subtract", "Subtract", "Math", {{"A", 0}, {"B", 0}}, {{"Out", 0}}});
  s.push_back({"multiply", "Multiply", "Math", {{"A", 0}, {"B", 0, kOne}}, {{"Out", 0}}});
  s.push_back({"divide", "Divide", "Math", {{"A", 0}, {"B", 0, kOne}}, {{"Out", 0}}});
  s.push_back({"power", "Power", "Math", {{"A", 0}, {"B", 0, glm::vec4(2.0f)}}, {{"Out", 0}}});
  s.push_back({"minimum", "Minimum", "Math", {{"A", 0}, {"B", 0}}, {{"Out", 0}}});
  s.push_back({"maximum", "Maximum", "Math", {{"A", 0}, {"B", 0}}, {{"Out", 0}}});
  s.push_back({"lerp",
               "Lerp",
               "Math",
               {{"A", 0}, {"B", 0, kOne}, {"T", 0, glm::vec4(0.5f)}},
               {{"Out", 0}},
               false,
               false,
               "A where T is 0, B where T is 1"});
  s.push_back({"clamp", "Clamp", "Math", {{"In", 0}, {"Min", 0}, {"Max", 0, kOne}}, {{"Out", 0}}});
  unary("saturate", "Saturate", "Clamped to 0..1");
  unary("oneMinus", "One Minus");
  unary("abs", "Absolute");
  unary("negate", "Negate");
  unary("sine", "Sine");
  unary("cosine", "Cosine");
  unary("fraction", "Fraction");
  unary("floor", "Floor");
  s.push_back({"step",
               "Step",
               "Math",
               {{"Edge", 0, glm::vec4(0.5f)}, {"In", 0}},
               {{"Out", 0}},
               false,
               false,
               "1 where In is at least Edge, else 0"});
  s.push_back({"smoothstep", "Smoothstep", "Math", {{"Edge 0", 0}, {"Edge 1", 0, kOne}, {"In", 0}}, {{"Out", 0}}});
  s.push_back({"remap",
               "Remap",
               "Math",
               {{"In", 0}, {"In Min", 0}, {"In Max", 0, kOne}, {"Out Min", 0}, {"Out Max", 0, kOne}},
               {{"Out", 0}}});
  // Vectors
  s.push_back({"dot", "Dot", "Vector", {{"A", 0}, {"B", 0}}, {{"Out", 1}}});
  s.push_back({"length", "Length", "Vector", {{"In", 0}}, {{"Out", 1}}});
  s.push_back({"distance", "Distance", "Vector", {{"A", 0}, {"B", 0}}, {{"Out", 1}}});
  s.push_back({"normalize", "Normalize", "Vector", {{"In", 0, kOne}}, {{"Out", 0}}});
  s.push_back(
      {"cross", "Cross", "Vector", {{"A", 3, glm::vec4(1, 0, 0, 0)}, {"B", 3, glm::vec4(0, 1, 0, 0)}}, {{"Out", 3}}});
  s.push_back({"split", "Split", "Vector", {{"In", 4}}, {{"X", 1}, {"Y", 1}, {"Z", 1}, {"W", 1}}});
  s.push_back({"combine",
               "Combine",
               "Vector",
               {{"X", 1}, {"Y", 1}, {"Z", 1}, {"W", 1, kOne}},
               {{"XYZW", 4}, {"XYZ", 3}, {"XY", 2}}});
  // UV
  s.push_back(
      {"tilingOffset", "Tiling And Offset", "UV", {{"UV", 2}, {"Tiling", 2, kOne}, {"Offset", 2}}, {{"UV", 2}}});
  s.push_back({"panner",
               "Panner",
               "UV",
               {{"UV", 2}, {"Speed", 2, glm::vec4(0.1f, 0.0f, 0.0f, 0.0f)}},
               {{"UV", 2}},
               false,
               false,
               "UV moving by Speed per second"});
  // Effects
  s.push_back({"fresnel",
               "Fresnel",
               "Effect",
               {{"Power", 1, glm::vec4(5.0f)}},
               {{"Out", 1}},
               true,
               false,
               "1 at the edges seen from the side, 0 facing the camera"});
  s.push_back({"noise",
               "Noise",
               "Effect",
               {{"UV", 2}, {"Scale", 1, glm::vec4(10.0f)}},
               {{"Out", 1}},
               false,
               false,
               "Smooth value noise, 0..1"});
  return s;
}

int paramSize(int option) {
  switch (static_cast<ShaderGraphParamType>(option)) {
  case ShaderGraphParamType::Float:
    return 1;
  case ShaderGraphParamType::Vector2:
    return 2;
  case ShaderGraphParamType::Vector3:
    return 3;
  case ShaderGraphParamType::Color:
    return 4;
  }
  return 1;
}

const char *typeName(int size) {
  switch (size) {
  case 2:
    return "vec2";
  case 3:
    return "vec3";
  case 4:
    return "vec4";
  default:
    return "float";
  }
}

std::string number(float value) {
  if (!std::isfinite(value))
    value = 0.0f;
  char text[48];
  std::snprintf(text, sizeof(text), "%.6g", value);
  std::string out = text;
  if (out.find_first_of(".e") == std::string::npos)
    out += ".0";
  return out;
}

std::string literal(const glm::vec4 &value, int size) {
  if (size <= 1)
    return number(value.x);
  std::string out = std::string(typeName(size)) + "(";
  for (int i = 0; i < size; ++i)
    out += (i ? ", " : "") + number(value[i]);
  return out + ")";
}

// `expr` of `from` components as `to` components: a float fills them all, a wider value is cut, a narrower one gets
// zeros (and an alpha of 1)
std::string convert(const std::string &expr, int from, int to) {
  if (from == to)
    return expr;
  if (from == 1)
    return std::string(typeName(to)) + "(" + expr + ")";
  if (from > to)
    return expr + (to == 1 ? ".x" : to == 2 ? ".xy" : ".xyz");
  if (from == 2 && to == 3)
    return "vec3(" + expr + ", 0.0)";
  if (from == 2 && to == 4)
    return "vec4(" + expr + ", 0.0, 1.0)";
  return "vec4(" + expr + ", 1.0)"; // 3 to 4
}

bool validName(const std::string &name) {
  if (name.empty() || name.size() > 48 || !(std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_'))
    return false;
  for (char c : name)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_'))
      return false;
  if (name.rfind("gl_", 0) == 0 || name.rfind("sg_", 0) == 0 || name.find("__") != std::string::npos)
    return false;
  static const std::set<std::string> reserved = {
      "time", "s", "v", "surface", "vertex", "cutBelow", "Surface", "VertexData", "uniform", "float", "int", "bool",
      "vec2", "vec3", "vec4", "mat3", "mat4", "sampler2D", "if", "else", "for", "while", "return", "discard", "in",
      "out", "inout", "const", "true", "false", "void", "struct", "texture", "textureLod", "main", "uv", "normal",
      // GLSL words and the built-in functions the nodes call
      "layout", "flat", "smooth", "noperspective", "centroid", "highp", "mediump", "lowp", "precision", "break",
      "continue", "do", "switch", "case", "default", "uint", "double", "ivec2", "ivec3", "ivec4", "bvec2", "bvec3",
      "bvec4", "mat2", "samplerCube", "sampler2DArray", "abs", "sign", "floor", "ceil", "fract", "mod", "min", "max",
      "clamp", "mix", "step", "smoothstep", "pow", "exp", "exp2", "log", "log2", "sqrt", "sin", "cos", "tan", "asin",
      "acos", "atan", "dot", "cross", "length", "distance", "normalize", "reflect", "refract", "fwidth", "dFdx", "dFdy",
      // what the lit, shadow and preview shaders declare around the injected code
      "model", "view", "projection", "viewProjection", "viewPos", "FragPos", "Normal", "TexCoords", "Tangent",
      "FragColor", "diffuseMap", "normalMap", "metallicRoughnessMap", "occlusionMap", "emissionMap", "heightMap",
      "alphaToCoverage", "cutCoverage", "toLinear", "PI"};
  return !reserved.count(name);
}

enum class Stage { Pixel, Vertex };

struct Compiler {
  const ShaderGraph &graph;
  std::string error;
  int errorNode = 0;
  bool usesNoise = false;
  bool usesTime = false;

  struct Uniform {
    std::string kind; // "parameter" or "texture"
    int size = 0;
    glm::vec4 value{0.0f};
  };
  std::map<std::string, Uniform> uniforms; // by name, in name order
  std::vector<std::string> uniformOrder;

  std::map<int, int> sizeMemo;

  explicit Compiler(const ShaderGraph &g) : graph(g) {}

  bool fail(const std::string &text, int node) {
    if (error.empty()) {
      error = text;
      errorNode = node;
    }
    return false;
  }

  // The size of a node's sized-0 ports: the widest of its sized-0 inputs (a connected one by its source, else 1)
  int dynamicSize(const ShaderGraphNode &node, std::set<int> &visiting) {
    if (auto it = sizeMemo.find(node.id); it != sizeMemo.end())
      return it->second;
    if (visiting.count(node.id))
      return 1;
    visiting.insert(node.id);
    int size = 1;
    if (node.kind == "parameter")
      size = paramSize(node.option);
    else if (const ShaderGraphSpec *spec = shaderGraphSpec(node.kind))
      for (size_t i = 0; i < spec->inputs.size(); ++i)
        if (spec->inputs[i].size == 0)
          if (const ShaderGraphLink *link = graph.linkInto(node.id, static_cast<int>(i)))
            if (const ShaderGraphNode *from = graph.find(link->fromNode))
              size = std::max(size, outputSize(*from, link->fromPort, visiting));
    visiting.erase(node.id);
    sizeMemo[node.id] = size;
    return size;
  }

  int outputSize(const ShaderGraphNode &node, int port, std::set<int> &visiting) {
    const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
    if (!spec || port < 0 || port >= static_cast<int>(spec->outputs.size()))
      return 1;
    const int size = spec->outputs[port].size;
    return size == 0 ? dynamicSize(node, visiting) : size;
  }

  int outputSize(const ShaderGraphNode &node, int port) {
    std::set<int> visiting;
    return outputSize(node, port, visiting);
  }

  bool addUniform(const ShaderGraphNode &node, const std::string &kind, int size) {
    if (!validName(node.name))
      return fail("\"" + node.name + "\" cannot be a " + kind +
                      " name: use letters, digits and _, starting with a letter (not a GLSL word or time)",
                  node.id);
    auto [it, added] = uniforms.try_emplace(node.name, Uniform{kind, size, node.value});
    if (added) {
      uniformOrder.push_back(node.name);
      return true;
    }
    if (it->second.kind != kind || it->second.size != size)
      return fail("Two nodes use the name \"" + node.name + "\" for different things", node.id);
    return true;
  }

  // Per stage: the temporaries of the nodes emitted so far and their output expressions
  struct StageCode {
    Stage stage;
    std::string body;
    std::map<int, std::vector<std::string>> outputs;
    std::set<int> visiting;
  };

  std::string uvOf(const StageCode &code) const { return code.stage == Stage::Pixel ? "s.uv" : "v.uv"; }

  // The expression for input `port` of `node`, as `size` components; false on an error
  bool input(StageCode &code, const ShaderGraphNode &node, int port, int size, std::string &out) {
    const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
    if (const ShaderGraphLink *link = graph.linkInto(node.id, port)) {
      const ShaderGraphNode *from = graph.find(link->fromNode);
      if (!from)
        return fail("A link comes from a node that is gone", node.id);
      if (!emit(code, *from))
        return false;
      const std::vector<std::string> &outs = code.outputs[from->id];
      if (link->fromPort < 0 || link->fromPort >= static_cast<int>(outs.size()))
        return fail("A link comes from an output the node does not have", node.id);
      out = convert(outs[link->fromPort], outputSize(*from, link->fromPort), size);
      return true;
    }
    if (spec && std::string(spec->inputs[port].name) == "UV") {
      out = convert(uvOf(code), 2, size);
      return true;
    }
    const glm::vec4 value = port < static_cast<int>(node.inputs.size()) ? node.inputs[port] : spec->inputs[port].value;
    out = literal(value, size);
    return true;
  }

  // Emits a node's temporaries (once per stage) after those of the nodes it reads
  bool emit(StageCode &code, const ShaderGraphNode &node) {
    if (code.outputs.count(node.id))
      return true;
    const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
    if (!spec)
      return fail("Unknown node \"" + node.kind + "\"", node.id);
    if (code.visiting.count(node.id))
      return fail("The graph loops back into this node", node.id);
    if (code.stage == Stage::Vertex && spec->pixelOnly)
      return fail(std::string(spec->title) + " only exists per pixel: it cannot feed Vertex Offset", node.id);
    if (code.stage == Stage::Pixel && spec->vertexOnly)
      return fail(std::string(spec->title) + " only exists per vertex: it can feed Vertex Offset alone", node.id);
    code.visiting.insert(node.id);

    const int n = dynamicSizeOf(node);
    std::vector<std::string> in(spec->inputs.size());
    for (size_t i = 0; i < spec->inputs.size(); ++i) {
      const int size = spec->inputs[i].size == 0 ? n : spec->inputs[i].size;
      if (!input(code, node, static_cast<int>(i), size, in[i]))
        return false;
    }
    code.visiting.erase(node.id);

    const std::string t = "sg_" + std::to_string(node.id);
    const bool pixel = code.stage == Stage::Pixel;
    std::vector<std::string> outs;
    std::string line;
    const auto define = [&](int size, const std::string &expr) {
      line = std::string("    ") + typeName(size) + " " + t + " = " + expr + ";\n";
      outs = {t};
    };
    const std::string &k = node.kind;
    if (k == "uv")
      outs = {uvOf(code)};
    else if (k == "position")
      outs = {pixel ? "s.worldPos" : "v.position"};
    else if (k == "localPosition")
      outs = {"v.localPosition"};
    else if (k == "normal") {
      // Copied: the Normal output is written before Refraction and Alpha Clip, which may read this
      if (pixel)
        define(3, "s.normal");
      else
        outs = {"v.normal"};
    } else if (k == "viewDir")
      outs = {"s.viewDir"};
    else if (k == "time") {
      usesTime = true;
      outs = {"time"};
    } else if (k == "material") {
      // Read before the graph writes to the surface: the assignments come after every temporary
      line = "    vec3 " + t + "_c = s.albedo; float " + t + "_a = s.alpha; float " + t + "_m = s.metallic; float " +
             t + "_r = s.roughness; float " + t + "_o = s.occlusion;\n";
      outs = {t + "_c", t + "_a", t + "_m", t + "_r", t + "_o"};
    } else if (k == "float")
      outs = {literal(node.value, 1)};
    else if (k == "vector2")
      outs = {literal(node.value, 2)};
    else if (k == "vector3")
      outs = {literal(node.value, 3)};
    else if (k == "color")
      outs = {literal(node.value, 4)};
    else if (k == "parameter") {
      if (!addUniform(node, "parameter", paramSize(node.option)))
        return false;
      outs = {node.name};
    } else if (k == "texture") {
      if (!addUniform(node, "texture", 0))
        return false;
      define(4,
             pixel ? "texture(" + node.name + ", " + in[0] + ")" : "textureLod(" + node.name + ", " + in[0] + ", 0.0)");
      outs = {t, t + ".rgb", t + ".r", t + ".g", t + ".b", t + ".a"};
    } else if (k == "add")
      define(n, "(" + in[0] + " + " + in[1] + ")");
    else if (k == "subtract")
      define(n, "(" + in[0] + " - " + in[1] + ")");
    else if (k == "multiply")
      define(n, "(" + in[0] + " * " + in[1] + ")");
    else if (k == "divide")
      define(n, "(" + in[0] + " / " + in[1] + ")");
    else if (k == "power")
      define(n, "pow(max(" + in[0] + ", " + literal(kZero, n) + "), " + in[1] + ")");
    else if (k == "minimum")
      define(n, "min(" + in[0] + ", " + in[1] + ")");
    else if (k == "maximum")
      define(n, "max(" + in[0] + ", " + in[1] + ")");
    else if (k == "lerp")
      define(n, "mix(" + in[0] + ", " + in[1] + ", " + in[2] + ")");
    else if (k == "clamp")
      define(n, "clamp(" + in[0] + ", " + in[1] + ", " + in[2] + ")");
    else if (k == "saturate")
      define(n, "clamp(" + in[0] + ", 0.0, 1.0)");
    else if (k == "oneMinus")
      define(n, "(1.0 - " + in[0] + ")");
    else if (k == "abs")
      define(n, "abs(" + in[0] + ")");
    else if (k == "negate")
      define(n, "(-(" + in[0] + "))"); // a negative literal would otherwise read as a decrement
    else if (k == "sine")
      define(n, "sin(" + in[0] + ")");
    else if (k == "cosine")
      define(n, "cos(" + in[0] + ")");
    else if (k == "fraction")
      define(n, "fract(" + in[0] + ")");
    else if (k == "floor")
      define(n, "floor(" + in[0] + ")");
    else if (k == "step")
      define(n, "step(" + in[0] + ", " + in[1] + ")");
    else if (k == "smoothstep")
      define(n, "smoothstep(" + in[0] + ", " + in[1] + ", " + in[2] + ")");
    else if (k == "remap")
      define(n, "(" + in[3] + " + (" + in[0] + " - " + in[1] + ") * (" + in[4] + " - " + in[3] + ") / (" + in[2] +
                    " - " + in[1] + "))");
    else if (k == "dot")
      define(1, "dot(" + in[0] + ", " + in[1] + ")");
    else if (k == "length")
      define(1, "length(" + in[0] + ")");
    else if (k == "distance")
      define(1, "distance(" + in[0] + ", " + in[1] + ")");
    else if (k == "normalize")
      define(n, n == 1 ? "sign(" + in[0] + ")" : "normalize(" + in[0] + ")");
    else if (k == "cross")
      define(3, "cross(" + in[0] + ", " + in[1] + ")");
    else if (k == "split") {
      define(4, in[0]);
      outs = {t + ".x", t + ".y", t + ".z", t + ".w"};
    } else if (k == "combine") {
      define(4, "vec4(" + in[0] + ", " + in[1] + ", " + in[2] + ", " + in[3] + ")");
      outs = {t, t + ".xyz", t + ".xy"};
    } else if (k == "tilingOffset")
      define(2, "(" + in[0] + " * " + in[1] + " + " + in[2] + ")");
    else if (k == "panner") {
      usesTime = true;
      define(2, "(" + in[0] + " + " + in[1] + " * time)");
    } else if (k == "fresnel")
      define(1, "pow(1.0 - clamp(dot(normalize(s.normal), normalize(s.viewDir)), 0.0, 1.0), max(" + in[0] + ", 0.0))");
    else if (k == "noise") {
      usesNoise = true;
      define(1, "sg_noise(" + in[0] + " * " + in[1] + ")");
    } else
      return fail("The node \"" + k + "\" cannot be compiled", node.id);

    code.body += line;
    code.outputs[node.id] = outs;
    return true;
  }

  int dynamicSizeOf(const ShaderGraphNode &node) {
    std::set<int> visiting;
    return dynamicSize(node, visiting);
  }
};
} // namespace

// --- ShaderGraph ---

ShaderGraphNode *ShaderGraph::find(int id) {
  for (ShaderGraphNode &node : nodes)
    if (node.id == id)
      return &node;
  return nullptr;
}

const ShaderGraphNode *ShaderGraph::find(int id) const {
  for (const ShaderGraphNode &node : nodes)
    if (node.id == id)
      return &node;
  return nullptr;
}

const ShaderGraphLink *ShaderGraph::linkInto(int node, int port) const {
  for (const ShaderGraphLink &link : links)
    if (link.toNode == node && link.toPort == port)
      return &link;
  return nullptr;
}

int ShaderGraph::add(const std::string &kind, glm::vec2 position) {
  const ShaderGraphSpec *spec = shaderGraphSpec(kind);
  if (!spec)
    return 0;
  ShaderGraphNode node;
  node.id = nextId++;
  node.kind = kind;
  node.position = position;
  for (const ShaderGraphPort &port : spec->inputs)
    node.inputs.push_back(port.value);
  if (kind == "color")
    node.value = kOne;
  else if (kind == "parameter") {
    node.value = kOne;
    node.option = static_cast<int>(ShaderGraphParamType::Float);
  }
  if (kind == "parameter" || kind == "texture") {
    // A name not used yet: "value", "value2"... / "map", "map2"...
    const std::string stem = kind == "parameter" ? "value" : "map";
    for (int n = 1;; ++n) {
      const std::string name = n == 1 ? stem : stem + std::to_string(n);
      if (std::none_of(nodes.begin(), nodes.end(),
                       [&name](const ShaderGraphNode &other) { return other.name == name; })) {
        node.name = name;
        break;
      }
    }
  }
  nodes.push_back(node);
  return node.id;
}

void ShaderGraph::remove(int id) {
  const ShaderGraphNode *node = find(id);
  if (!node || node->kind == "output")
    return;
  links.erase(std::remove_if(links.begin(), links.end(),
                             [id](const ShaderGraphLink &link) { return link.fromNode == id || link.toNode == id; }),
              links.end());
  nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [id](const ShaderGraphNode &n) { return n.id == id; }),
              nodes.end());
}

bool ShaderGraph::dependsOn(int from, int on) const {
  if (from == on)
    return true;
  std::set<int> seen;
  std::vector<int> stack{from};
  while (!stack.empty()) {
    const int id = stack.back();
    stack.pop_back();
    if (!seen.insert(id).second)
      continue;
    for (const ShaderGraphLink &link : links)
      if (link.toNode == id) {
        if (link.fromNode == on)
          return true;
        stack.push_back(link.fromNode);
      }
  }
  return false;
}

bool ShaderGraph::connect(int fromNode, int fromPort, int toNode, int toPort) {
  const ShaderGraphNode *from = find(fromNode);
  const ShaderGraphNode *to = find(toNode);
  if (!from || !to || fromNode == toNode)
    return false;
  const ShaderGraphSpec *fromSpec = shaderGraphSpec(from->kind);
  const ShaderGraphSpec *toSpec = shaderGraphSpec(to->kind);
  if (!fromSpec || !toSpec || fromPort < 0 || fromPort >= static_cast<int>(fromSpec->outputs.size()) || toPort < 0 ||
      toPort >= static_cast<int>(toSpec->inputs.size()))
    return false;
  if (dependsOn(fromNode, toNode)) // `from` already reads `to`: the link would close a loop
    return false;
  disconnect(toNode, toPort);
  links.push_back({fromNode, fromPort, toNode, toPort});
  return true;
}

void ShaderGraph::disconnect(int toNode, int toPort) {
  links.erase(
      std::remove_if(links.begin(), links.end(),
                     [&](const ShaderGraphLink &link) { return link.toNode == toNode && link.toPort == toPort; }),
      links.end());
}

// --- specs ---

const std::vector<ShaderGraphSpec> &shaderGraphSpecs() {
  static const std::vector<ShaderGraphSpec> specs = makeSpecs();
  return specs;
}

const ShaderGraphSpec *shaderGraphSpec(const std::string &kind) {
  for (const ShaderGraphSpec &spec : shaderGraphSpecs())
    if (kind == spec.kind)
      return &spec;
  return nullptr;
}

int shaderGraphOutputSize(const ShaderGraph &graph, const ShaderGraphNode &node, int port) {
  Compiler compiler(graph);
  return compiler.outputSize(node, port);
}

ShaderGraph defaultShaderGraph() {
  ShaderGraph graph;
  graph.add("output", glm::vec2(300.0f, 0.0f));
  return graph;
}

// --- file ---

namespace {
json vec4Json(const glm::vec4 &v) { return json::array({v.x, v.y, v.z, v.w}); }

glm::vec4 vec4From(const json &value, const glm::vec4 &fallback) {
  if (value.is_number())
    return glm::vec4(value.get<float>());
  if (!value.is_array())
    return fallback;
  glm::vec4 out = fallback;
  for (size_t i = 0; i < 4 && i < value.size(); ++i)
    if (value[i].is_number())
      out[static_cast<int>(i)] = value[i].get<float>();
  return out;
}
} // namespace

std::string shaderGraphToJson(const ShaderGraph &graph) {
  json nodes = json::array();
  for (const ShaderGraphNode &node : graph.nodes) {
    json item = {{"id", node.id}, {"kind", node.kind}, {"x", node.position.x}, {"y", node.position.y}};
    json inputs = json::array();
    for (const glm::vec4 &value : node.inputs)
      inputs.push_back(vec4Json(value));
    if (!inputs.empty())
      item["inputs"] = inputs;
    if (node.kind == "float" || node.kind == "vector2" || node.kind == "vector3" || node.kind == "color" ||
        node.kind == "parameter")
      item["value"] = vec4Json(node.value);
    if (!node.name.empty())
      item["name"] = node.name;
    if (node.kind == "parameter")
      item["type"] = node.option;
    nodes.push_back(item);
  }
  json links = json::array();
  for (const ShaderGraphLink &link : graph.links)
    links.push_back({{"from", {link.fromNode, link.fromPort}}, {"to", {link.toNode, link.toPort}}});
  const json file = {
      {"version", 1}, {"blend", graph.blend}, {"castShadows", graph.castShadows}, {"nodes", nodes}, {"links", links}};
  return file.dump(1) + "\n";
}

bool shaderGraphFromJson(const std::string &text, ShaderGraph &graph, std::string &error) {
  const json file = json::parse(text, nullptr, false);
  if (file.is_discarded() || !file.is_object()) {
    error = "not a JSON object";
    return false;
  }
  ShaderGraph out;
  out.blend = file.value("blend", false) == true;
  if (file.contains("castShadows") && file["castShadows"].is_boolean())
    out.castShadows = file["castShadows"].get<bool>();
  int maxId = 0;
  bool hasOutput = false;
  if (file.contains("nodes") && file["nodes"].is_array())
    for (const json &item : file["nodes"]) {
      if (!item.is_object() || !item.contains("id") || !item["id"].is_number_integer() || !item.contains("kind") ||
          !item["kind"].is_string())
        continue;
      ShaderGraphNode node;
      node.id = item["id"].get<int>();
      node.kind = item["kind"].get<std::string>();
      const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
      if (!spec || node.id <= 0 || out.find(node.id) || (node.kind == "output" && hasOutput))
        continue;
      hasOutput = hasOutput || node.kind == "output";
      if (item.contains("x") && item["x"].is_number())
        node.position.x = item["x"].get<float>();
      if (item.contains("y") && item["y"].is_number())
        node.position.y = item["y"].get<float>();
      const json inputs = item.contains("inputs") && item["inputs"].is_array() ? item["inputs"] : json::array();
      for (size_t i = 0; i < spec->inputs.size(); ++i)
        node.inputs.push_back(i < inputs.size() ? vec4From(inputs[i], spec->inputs[i].value) : spec->inputs[i].value);
      if (item.contains("value"))
        node.value = vec4From(item["value"], kZero);
      if (item.contains("name") && item["name"].is_string())
        node.name = item["name"].get<std::string>();
      if (item.contains("type") && item["type"].is_number_integer())
        node.option = std::clamp(item["type"].get<int>(), 0, 3);
      maxId = std::max(maxId, node.id);
      out.nodes.push_back(node);
    }
  if (!hasOutput) {
    out.nextId = maxId + 1;
    out.add("output", glm::vec2(300.0f, 0.0f));
    maxId = out.nextId - 1;
  }
  out.nextId = std::max(out.nextId, maxId + 1);
  if (file.contains("links") && file["links"].is_array())
    for (const json &item : file["links"]) {
      if (!item.is_object() || !item.contains("from") || !item.contains("to") || !item["from"].is_array() ||
          !item["to"].is_array() || item["from"].size() != 2 || item["to"].size() != 2)
        continue;
      const auto integer = [](const json &v) { return v.is_number_integer() ? v.get<int>() : -1; };
      out.connect(integer(item["from"][0]), integer(item["from"][1]), integer(item["to"][0]), integer(item["to"][1]));
    }
  graph = std::move(out);
  return true;
}

// --- compiler ---

ShaderGraphCompile compileShaderGraph(const ShaderGraph &graph, const std::string &label) {
  ShaderGraphCompile result;
  Compiler compiler(graph);
  const ShaderGraphNode *output = nullptr;
  for (const ShaderGraphNode &node : graph.nodes)
    if (node.kind == "output")
      output = &node;
  if (!output) {
    result.error = "The graph has no Output node";
    return result;
  }

  // The pixel stage: every output input but Vertex Offset (9)
  static const char *const kTargets[] = {"s.albedo",    "s.alpha",     "s.emission", "s.metallic",
                                         "s.roughness", "s.occlusion", "s.normal",   "s.refraction"};
  static const int kTargetSizes[] = {3, 1, 3, 1, 1, 1, 3, 1};
  constexpr int kAlphaClip = 8;
  constexpr int kVertexOffset = 9;

  Compiler::StageCode pixel{Stage::Pixel, {}, {}, {}};
  std::string assignments;
  std::string clip;
  for (int port = 0; port < 8; ++port) {
    if (!graph.linkInto(output->id, port))
      continue;
    std::string expr;
    if (!compiler.input(pixel, *output, port, kTargetSizes[port], expr))
      break;
    assignments +=
        std::string("    ") + kTargets[port] + " = " + (port == 6 ? "normalize(" + expr + ")" : expr) + ";\n";
  }
  if (compiler.error.empty() && graph.linkInto(output->id, kAlphaClip)) {
    std::string expr;
    if (compiler.input(pixel, *output, kAlphaClip, 1, expr))
      clip = "    cutBelow(s.alpha, " + expr + ");\n";
  }
  Compiler::StageCode vertex{Stage::Vertex, {}, {}, {}};
  std::string offset;
  if (compiler.error.empty() && graph.linkInto(output->id, kVertexOffset)) {
    std::string expr;
    if (compiler.input(vertex, *output, kVertexOffset, 3, expr))
      offset = "    v.position += " + expr + ";\n";
  }
  if (compiler.error.empty()) {
    int textures = 0;
    for (const auto &[name, uniform] : compiler.uniforms)
      textures += uniform.kind == "texture";
    if (textures > 4)
      compiler.fail("The graph uses " + std::to_string(textures) + " textures; at most 4", 0);
  }
  if (!compiler.error.empty()) {
    result.error = compiler.error;
    result.errorNode = compiler.errorNode;
    return result;
  }

  std::string safeLabel;
  for (char c : label) // in a // comment: no line break may end it early
    safeLabel += static_cast<unsigned char>(c) < 32 ? '_' : c;
  std::string code = "// Generated from " + (safeLabel.empty() ? std::string("a shader graph") : safeLabel) +
                     " by the shader graph editor: edit the graph, not this text.\n";
  if (graph.blend)
    code += "#pragma blend\n";
  if (!graph.castShadows)
    code += "#pragma noshadow\n";
  for (const std::string &name : compiler.uniformOrder) {
    const Compiler::Uniform &uniform = compiler.uniforms[name];
    if (uniform.kind == "texture")
      code += "uniform sampler2D " + name + ";\n";
    else
      code += std::string("uniform ") + typeName(uniform.size) + " " + name + " = " +
              literal(uniform.value, uniform.size) + ";\n";
  }
  if (compiler.usesNoise)
    code += "float sg_hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
            "float sg_noise(vec2 p) {\n"
            "    vec2 i = floor(p);\n"
            "    vec2 f = fract(p);\n"
            "    vec2 u = f * f * (3.0 - 2.0 * f);\n"
            "    return mix(mix(sg_hash(i), sg_hash(i + vec2(1.0, 0.0)), u.x),\n"
            "               mix(sg_hash(i + vec2(0.0, 1.0)), sg_hash(i + vec2(1.0, 1.0)), u.x), u.y);\n"
            "}\n";
  code += "void surface(inout Surface s) {\n" + pixel.body + assignments + clip + "}\n";
  if (!offset.empty())
    code += "void vertex(inout VertexData v) {\n" + vertex.body + offset + "}\n";
  result.code = code;
  result.usesTime = compiler.usesTime;
  return result;
}

bool isShaderGraphPath(const std::string &path) {
  static const std::string suffix = ".shadergraph.json";
  if (path.size() < suffix.size())
    return false;
  std::string tail = path.substr(path.size() - suffix.size());
  std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return std::tolower(c); });
  return tail == suffix;
}
