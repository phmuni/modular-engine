// Reading custom surface shader files: their parameters, the two functions and the pragmas

#include "rendering/resources/customShader.h"
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>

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

int componentsOf(ShaderParamType type) {
  switch (type) {
  case ShaderParamType::Vec2:
    return 2;
  case ShaderParamType::Vec3:
    return 3;
  case ShaderParamType::Vec4:
    return 4;
  case ShaderParamType::Float:
  case ShaderParamType::Texture:
    break;
  }
  return 1;
}

// The place of the bracket that closes the one at `open`, or npos
size_t closingOf(const std::string &code, size_t open) {
  const char opens = code[open], closes = opens == '{' ? '}' : ')';
  int depth = 0;
  for (size_t i = open; i < code.size(); ++i) {
    if (code[i] == opens)
      ++depth;
    else if (code[i] == closes && --depth == 0)
      return i;
  }
  return std::string::npos;
}

// The words given, one after another with only spaces between, from `pos` on: the place after them, or npos
size_t wordsAt(const std::string &code, size_t pos, std::initializer_list<const char *> words) {
  for (const char *word : words) {
    pos = skipSpaces(code, pos);
    if (pos >= code.size())
      return std::string::npos;
    const bool symbol = !isWordChar(word[0]);
    if (symbol ? code.compare(pos, std::strlen(word), word) != 0 : !wordAt(code, pos, word))
      return std::string::npos;
    pos += std::strlen(word);
  }
  return pos;
}

// The first place the words are, as {where they begin, where they end}, or npos in both
std::pair<size_t, size_t> findWords(const std::string &code, std::initializer_list<const char *> words) {
  const char *first = *words.begin();
  for (size_t pos = code.find(first); pos != std::string::npos; pos = code.find(first, pos + 1))
    if (const size_t end = wordsAt(code, pos, words); end != std::string::npos)
      return {pos, end};
  return {std::string::npos, std::string::npos};
}

// `text` cut at the separators that are outside of any brackets
std::vector<std::string> split(const std::string &text, char separator) {
  std::vector<std::string> parts(1);
  int depth = 0;
  for (char c : text) {
    depth += c == '(' ? 1 : c == ')' ? -1 : 0;
    if (c == separator && depth == 0)
      parts.emplace_back();
    else
      parts.back() += c;
  }
  return parts;
}

bool isBlank(const std::string &text) { return skipSpaces(text, 0) == text.size(); }

bool typeNamed(const std::string &name, ShaderParamType &type) {
  constexpr std::pair<const char *, ShaderParamType> kTypes[] = {{"float", ShaderParamType::Float},
                                                                 {"vec2", ShaderParamType::Vec2},
                                                                 {"vec3", ShaderParamType::Vec3},
                                                                 {"vec4", ShaderParamType::Vec4},
                                                                 {"Texture", ShaderParamType::Texture}};
  for (const auto &[known, of] : kTypes)
    if (name == known) {
      type = of;
      return true;
    }
  return false;
}

// `text` as a number and nothing else
bool readNumber(const std::string &text, float &value) {
  const size_t start = skipSpaces(text, 0);
  if (start == text.size() || !std::strchr("+-.0123456789", text[start]))
    return false;
  char *stop = nullptr;
  value = std::strtof(text.c_str() + start, &stop);
  size_t end = static_cast<size_t>(stop - text.c_str());
  if (end == start)
    return false;
  if (end < text.size() && (text[end] == 'f' || text[end] == 'F'))
    ++end;
  return skipSpaces(text, end) == text.size();
}

// A parameter's value among the `defaults`: a number, vec3(...) of one number or three (and so on), or `white` for a
// texture. The engine reads them, not the compiler, so there is nothing to calculate in them.
bool readDefault(ShaderParamType type, const std::string &text, glm::vec4 &value) {
  if (type == ShaderParamType::Texture) {
    const size_t end = wordsAt(text, 0, {"white"});
    return end != std::string::npos && skipSpaces(text, end) == text.size();
  }
  if (type == ShaderParamType::Float)
    return readNumber(text, value.x);
  const int count = componentsOf(type);
  const size_t first = wordsAt(text, 0, {count == 2 ? "vec2" : count == 3 ? "vec3" : "vec4", "("});
  const size_t last = first == std::string::npos ? first : closingOf(text, first - 1);
  if (last == std::string::npos || skipSpaces(text, last + 1) != text.size())
    return false;
  const std::vector<std::string> numbers = split(text.substr(first, last - first), ',');
  if (numbers.size() != 1 && numbers.size() != static_cast<size_t>(count))
    return false;
  for (int i = 0; i < count; ++i)
    if (!readNumber(numbers[numbers.size() == 1 ? 0 : static_cast<size_t>(i)], value[i]))
      return false;
  return true;
}

// Reads `struct Params { ... };` and `const Params defaults = Params(...);`. `after`: the place right after the struct,
// npos without one. Returns what is wrong with them, "" for nothing.
std::string readParams(const std::string &bare, CustomShaderCode &code, size_t &after) {
  after = std::string::npos;
  const auto [structAt, open] = findWords(bare, {"struct", "Params", "{"});
  const auto [defaultsAt, first] = findWords(bare, {"const", "Params", "defaults", "=", "Params", "("});
  if (structAt == std::string::npos)
    return defaultsAt == std::string::npos ? "" : "it has `defaults` and no `struct Params`";
  const size_t close = closingOf(bare, open - 1);
  after = close == std::string::npos ? close : wordsAt(bare, close + 1, {";"});
  if (after == std::string::npos)
    return "its `struct Params` does not end";

  for (const std::string &line : split(bare.substr(open, close - open), ';')) {
    if (isBlank(line))
      continue;
    const size_t typeAt = skipSpaces(line, 0), typeEnd = identifierEnd(line, typeAt);
    const std::string typeName = line.substr(typeAt, typeEnd - typeAt);
    ShaderParamDecl decl;
    if (!typeNamed(typeName, decl.type))
      return "a parameter of type `" + typeName + "`: they are float, vec2, vec3, vec4 or Texture";
    for (const std::string &name : split(line.substr(typeEnd), ',')) {
      const size_t nameAt = skipSpaces(name, 0), nameEnd = identifierEnd(name, nameAt);
      if (nameEnd == nameAt || skipSpaces(name, nameEnd) != name.size())
        return "a parameter that cannot be read: `" + line.substr(typeAt) + "`";
      decl.name = name.substr(nameAt, nameEnd - nameAt);
      decl.offset = code.paramsBytes;
      code.paramsBytes += sizeof(float) * static_cast<size_t>(componentsOf(decl.type));
      code.params.push_back(decl);
    }
  }
  if (code.params.empty())
    return "its `struct Params` is empty";

  if (defaultsAt == std::string::npos)
    return findWords(bare, {"Params", "defaults"}).first == std::string::npos
               ? ""
               : "its `defaults` are not written as `const Params defaults = Params(...);`";
  const size_t last = closingOf(bare, first - 1);
  if (last == std::string::npos)
    return "its `defaults` do not end";
  const std::vector<std::string> values = split(bare.substr(first, last - first), ',');
  if (values.size() != code.params.size())
    return "its `defaults` have " + std::to_string(values.size()) + " values for " +
           std::to_string(code.params.size()) + " parameters";
  for (size_t i = 0; i < values.size(); ++i)
    if (!readDefault(code.params[i].type, values[i], code.params[i].defaultValue))
      return "a default of `" + code.params[i].name + "` that is not a plain value of its type (a number, vec3(1.0, " +
             "0.5, 0.0), or white for a texture)";
  return "";
}
} // namespace

CustomShaderCode parseCustomShader(const std::string &text) {
  CustomShaderCode code;
  std::string source = text, bare = withoutComments(text);

  size_t afterParams = std::string::npos;
  code.error = readParams(bare, code, afterParams);
  if (!code.error.empty())
    return code;
  // `params`, which the functions read: right after its type and on the same line, so that line numbers stay
  if (afterParams != std::string::npos)
    for (std::string *copy : {&source, &bare})
      copy->insert(afterParams, " Params params;");

  code.blend = hasPragma(bare, "blend");
  code.castsShadow = !hasPragma(bare, "noshadow");
  code.screenReflections = !hasPragma(bare, "noscreenreflections");
  const bool refracts = hasPragma(bare, "refracts");

  size_t surfaceBegin = 0, surfaceEnd = 0, vertexBegin = 0, vertexEnd = 0;
  code.hasSurface = findFunction(bare, "surface", surfaceBegin, surfaceEnd);
  code.hasVertex = findFunction(bare, "vertex", vertexBegin, vertexEnd);
  if (!code.hasSurface && !code.hasVertex) {
    code.error = "it defines neither `void surface(inout Surface s)` nor `void vertex(inout VertexData v)`";
    return code;
  }

  // Each stage gets the file without the other stage's function: it may use things only that stage has
  code.vertexStage = code.hasSurface ? eraseKeepingLines(source, surfaceBegin, surfaceEnd) : source;
  code.fragmentStage = code.hasVertex ? eraseKeepingLines(source, vertexBegin, vertexEnd) : source;
  const std::string fragBare = withoutComments(code.fragmentStage);
  code.refracts = code.usesRefraction = refracts && code.hasSurface;
  const bool cuts = findCall(fragBare, "cutBelow") != std::string::npos;
  code.cutout = !code.blend && cuts;
  code.cutsHoles = cuts || fragBare.find("discard") != std::string::npos ||
                   (!code.blend && fragBare.find(".alpha") != std::string::npos);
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
