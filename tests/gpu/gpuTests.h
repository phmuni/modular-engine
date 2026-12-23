#pragma once
// What the tests of the GPU layer share (see main.cpp)

#include "gpu/gpu.h"
#include "gpu/shaderCompiler.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

struct SDL_Window;

namespace gpuTests {

struct Test {
  const char *name;
  void (*function)();
};
std::vector<Test> &registry();
struct Registrar {
  Registrar(const char *name, void (*function)()) { registry().push_back({name, function}); }
};
void fail(const char *file, int line, const std::string &message);

struct Color {
  int r = -1, g = -1, b = -1, a = -1;
  bool operator==(const Color &other) const { return r == other.r && g == other.g && b == other.b && a == other.a; }
};
inline std::ostream &operator<<(std::ostream &out, const Color &c) {
  return out << '(' << c.r << ", " << c.g << ", " << c.b << ", " << c.a << ')';
}

// The window of --window; null without it
SDL_Window *window();
// Files of assets/shaders, for #include
bool readShaderFile(const std::string &name, std::string &text);
// Compiled from its text, without the #version line; a failure when it does not compile
gpu::Shader shader(gpu::Stage stage, const std::string &text);
gpu::Texture target(int width, int height, gpu::Format format = gpu::Format::RGBA8);
// Of an RGBA8 texture, its first row at y 0
Color pixel(gpu::Texture texture, int x, int y, int level = 0, int layer = 0);

} // namespace gpuTests

#define GPU_TEST(name)                                                                                                 \
  static void name();                                                                                                  \
  static gpuTests::Registrar registrar_##name(#name, name);                                                            \
  static void name()

#define CHECK(condition)                                                                                               \
  do {                                                                                                                 \
    if (!(condition))                                                                                                  \
      gpuTests::fail(__FILE__, __LINE__, "CHECK(" #condition ") is false");                                            \
  } while (0)

#define CHECK_EQ(actual, expected)                                                                                     \
  do {                                                                                                                 \
    const auto actualValue = (actual);                                                                                 \
    const auto expectedValue = (expected);                                                                             \
    if (!(actualValue == expectedValue)) {                                                                             \
      std::ostringstream message;                                                                                      \
      message << #actual " is " << actualValue << ", expected " << expectedValue;                                      \
      gpuTests::fail(__FILE__, __LINE__, message.str());                                                               \
    }                                                                                                                  \
  } while (0)
