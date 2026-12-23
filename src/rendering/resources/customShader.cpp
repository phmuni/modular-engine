// Reading custom surface shader files: parameters, the two hook functions and the render mode pragma.

#include "rendering/resources/customShader.h"
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {
// The text with comments blanked out (newlines kept), so positions match the original and searches skip comments
std::string withoutComments(const std::string &text) {
  std::string out = text;
  for (size_t i = 0; i < out.size(); ++i) {
    if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '/') {
      while (i < out.size() && out[i] != '\n')
        out[i++] = ' ';
    } else if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '*') {
      const size_t end = out.find("*/", i + 2);
      const size_t stop = end == std::string::npos ? out.size() : end + 2;
      for (; i < stop; ++i)
        if (out[i] != '\n')
          out[i] = ' ';
      --i;
    }
  }
  return out;
}

// Hand-written scanners instead of std::regex: libstdc++'s regex recurses once per character matched, so a long
// initializer or function overflowed the stack (a file is the user's, of any size)
bool isWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// Whether `word` stands alone at `pos` (no word character right before or after it)
bool wordAt(const std::string &code, size_t pos, const char *word) {
  const size_t length = std::strlen(word);
  return code.compare(pos, length, word) == 0 && (pos == 0 || !isWordChar(code[pos - 1])) &&
         (pos + length >= code.size() || !isWordChar(code[pos + length]));
}

size_t skipSpaces(const std::string &code, size_t pos) {
  while (pos < code.size() && isSpace(code[pos]))
    ++pos;
  return pos;
}

// The end of the identifier starting at `pos` (== pos when there is none)
size_t identifierEnd(const std::string &code, size_t pos) {
  while (pos < code.size() && isWordChar(code[pos]))
    ++pos;
  return pos;
}

// The first `name` standing alone in `code` followed by optional whitespace and `(`, or npos
size_t findCall(const std::string &code, const char *name) {
  for (size_t pos = code.find(name); pos != std::string::npos; pos = code.find(name, pos + 1))
    if (wordAt(code, pos, name)) {
      const size_t after = skipSpaces(code, pos + std::strlen(name));
      if (after < code.size() && code[after] == '(')
        return pos;
    }
  return std::string::npos;
}

// Whether a line of `code` reads `#pragma <name>` (spaces and tabs allowed around `#` and between the words)
bool hasPragma(const std::string &code, const char *name) {
  for (size_t line = 0; line < code.size();) {
    size_t pos = line;
    while (pos < code.size() && (code[pos] == ' ' || code[pos] == '\t'))
      ++pos;
    if (pos < code.size() && code[pos] == '#') {
      ++pos;
      while (pos < code.size() && (code[pos] == ' ' || code[pos] == '\t'))
        ++pos;
      if (code.compare(pos, 6, "pragma") == 0) {
        size_t word = pos + 6;
        while (word < code.size() && (code[word] == ' ' || code[word] == '\t'))
          ++word;
        if (word > pos + 6 && wordAt(code, word, name))
          return true;
      }
    }
    const size_t next = code.find('\n', line);
    if (next == std::string::npos)
      break;
    line = next + 1;
  }
  return false;
}

// The span of `void name(...) { ... }` in `code` (comments already blanked), or false
bool findFunction(const std::string &code, const char *name, size_t &begin, size_t &end) {
  bool found = false;
  for (size_t pos = code.find("void"); pos != std::string::npos && !found; pos = code.find("void", pos + 1)) {
    if (!wordAt(code, pos, "void"))
      continue;
    const size_t nameAt = skipSpaces(code, pos + 4);
    if (nameAt == pos + 4 || !wordAt(code, nameAt, name))
      continue;
    const size_t paren = skipSpaces(code, nameAt + std::strlen(name));
    if (paren < code.size() && code[paren] == '(') {
      begin = pos;
      found = true;
    }
  }
  if (!found)
    return false;
  const size_t open = code.find('{', begin);
  if (open == std::string::npos)
    return false;
  int depth = 0;
  for (size_t i = open; i < code.size(); ++i) {
    if (code[i] == '{')
      ++depth;
    else if (code[i] == '}' && --depth == 0) {
      end = i + 1;
      return true;
    }
  }
  return false;
}

// `text` with [begin, end) removed but its newlines kept, so line numbers in compile errors still match the file
std::string eraseKeepingLines(std::string text, size_t begin, size_t end) {
  std::string kept;
  for (size_t i = begin; i < end; ++i)
    if (text[i] == '\n')
      kept += '\n';
  text.replace(begin, end - begin, kept);
  return text;
}

std::vector<float> numbersIn(const std::string &text) {
  std::vector<float> numbers;
  const char *p = text.c_str();
  while (*p) {
    char *stop = nullptr;
    const float value = std::strtof(p, &stop);
    if (stop != p) {
      numbers.push_back(value);
      p = stop;
    } else {
      ++p;
    }
  }
  return numbers;
}

glm::vec4 parseDefault(ShaderParamType type, std::string initializer) {
  glm::vec4 value(0.0f);
  const size_t open = initializer.find('(');
  if (type != ShaderParamType::Float && open != std::string::npos)
    initializer = initializer.substr(open + 1);
  const std::vector<float> numbers = numbersIn(initializer);
  if (numbers.empty())
    return value;
  const int count = type == ShaderParamType::Float  ? 1
                    : type == ShaderParamType::Vec2 ? 2
                    : type == ShaderParamType::Vec3 ? 3
                                                    : 4;
  for (int i = 0; i < count; ++i)
    value[i] = numbers.size() == 1 ? numbers[0] : (i < static_cast<int>(numbers.size()) ? numbers[i] : 0.0f);
  return value;
}
} // namespace

CustomShaderCode parseCustomShader(const std::string &text) {
  CustomShaderCode code;
  const std::string bare = withoutComments(text);

  // uniform <float|vec2|vec3|vec4|sampler2D> <name> [= <initializer>];
  for (size_t pos = bare.find("uniform"); pos != std::string::npos; pos = bare.find("uniform", pos + 1)) {
    if (!wordAt(bare, pos, "uniform"))
      continue;
    const size_t typeAt = skipSpaces(bare, pos + 7);
    const size_t typeEnd = identifierEnd(bare, typeAt);
    const std::string type = bare.substr(typeAt, typeEnd - typeAt);
    if (typeAt == pos + 7 ||
        (type != "float" && type != "vec2" && type != "vec3" && type != "vec4" && type != "sampler2D"))
      continue;
    const size_t nameAt = skipSpaces(bare, typeEnd);
    const size_t nameEnd = identifierEnd(bare, nameAt);
    if (nameAt == typeEnd || nameEnd == nameAt)
      continue;
    size_t after = skipSpaces(bare, nameEnd);
    bool hasInitializer = false;
    std::string initializer;
    if (after < bare.size() && bare[after] == '=') {
      const size_t semicolon = bare.find(';', after + 1);
      if (semicolon == std::string::npos)
        continue;
      hasInitializer = true;
      initializer = bare.substr(skipSpaces(bare, after + 1), semicolon - skipSpaces(bare, after + 1));
      after = semicolon;
    }
    if (after >= bare.size() || bare[after] != ';')
      continue;
    ShaderParamDecl decl;
    decl.name = bare.substr(nameAt, nameEnd - nameAt);
    decl.type = type == "float"  ? ShaderParamType::Float
                : type == "vec2" ? ShaderParamType::Vec2
                : type == "vec3" ? ShaderParamType::Vec3
                : type == "vec4" ? ShaderParamType::Vec4
                                 : ShaderParamType::Texture;
    pos = after;
    if (decl.name == "time")
      continue; // the engine's own
    if (decl.type != ShaderParamType::Texture && hasInitializer)
      decl.defaultValue = parseDefault(decl.type, initializer);
    code.params.push_back(std::move(decl));
  }

  code.blend = hasPragma(bare, "blend");
  code.castsShadow = !hasPragma(bare, "noshadow");
  code.screenReflections = !hasPragma(bare, "noscreenreflections");

  size_t surfaceBegin = 0, surfaceEnd = 0, vertexBegin = 0, vertexEnd = 0;
  code.hasSurface = findFunction(bare, "surface", surfaceBegin, surfaceEnd);
  code.hasVertex = findFunction(bare, "vertex", vertexBegin, vertexEnd);
  if (!code.hasSurface && !code.hasVertex) {
    code.error = "it defines neither `void surface(inout Surface s)` nor `void vertex(inout VertexData v)`";
    return code;
  }

  // Each stage gets the file without the other stage's function: it may use things only that stage has
  code.vertexStage = code.hasSurface ? eraseKeepingLines(text, surfaceBegin, surfaceEnd) : text;
  code.fragmentStage = code.hasVertex ? eraseKeepingLines(text, vertexBegin, vertexEnd) : text;
  code.cutout = !code.blend && findCall(withoutComments(code.fragmentStage), "cutBelow") != std::string::npos;
  const std::string fragBare = withoutComments(code.fragmentStage);
  for (size_t pos = fragBare.find("refraction"); pos != std::string::npos; pos = fragBare.find("refraction", pos + 1)) {
    if (wordAt(fragBare, pos, "refraction")) {
      code.usesRefraction = true;
      break;
    }
  }
  return code;
}

glm::vec4 shaderValueAsVec4(const ShaderValue &value) {
  if (const float *number = std::get_if<float>(&value))
    return glm::vec4(*number);
  if (const glm::vec2 *v = std::get_if<glm::vec2>(&value))
    return glm::vec4(*v, 0.0f, 0.0f);
  if (const glm::vec3 *v = std::get_if<glm::vec3>(&value))
    return glm::vec4(*v, 0.0f);
  if (const glm::vec4 *v = std::get_if<glm::vec4>(&value))
    return *v;
  return glm::vec4(0.0f);
}

bool shaderValueFits(const ShaderValue &value, ShaderParamType type) {
  if (type == ShaderParamType::Texture)
    return std::holds_alternative<std::string>(value);
  if (std::holds_alternative<std::string>(value))
    return false;
  if (std::holds_alternative<float>(value))
    return true;
  switch (type) {
  case ShaderParamType::Float:
    return false;
  case ShaderParamType::Vec2:
    return std::holds_alternative<glm::vec2>(value);
  case ShaderParamType::Vec3:
    return std::holds_alternative<glm::vec3>(value);
  case ShaderParamType::Vec4:
    return std::holds_alternative<glm::vec4>(value);
  case ShaderParamType::Texture:
    break;
  }
  return false;
}

ShaderValue shaderValueAs(const ShaderValue &value, ShaderParamType type) {
  const glm::vec4 v = shaderValueAsVec4(value);
  switch (type) {
  case ShaderParamType::Float:
    return v.x;
  case ShaderParamType::Vec2:
    return glm::vec2(v);
  case ShaderParamType::Vec3:
    return glm::vec3(v);
  case ShaderParamType::Vec4:
    return v;
  case ShaderParamType::Texture:
    break;
  }
  return value;
}

ShaderValue shaderParamDefault(const ShaderParamDecl &decl) {
  if (decl.type == ShaderParamType::Texture)
    return std::string();
  return shaderValueAs(decl.defaultValue, decl.type);
}
