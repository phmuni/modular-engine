// bin/gpu_tests: the GPU layer (src/gpu) by itself. Runs every test, or the ones named, in one process:
// starting the driver is most of the time each would take. A test fails on a check, and on any message from Vulkan's
// validation layer, whose absence is a failure too: --no-validation runs without it. --window runs them all with a
// window, and the tests of showing frames in it.

#include "foundation/logger.h"
#include "gpuTests.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace gpuTests {

std::vector<Test> &registry() {
  static std::vector<Test> tests;
  return tests;
}

namespace {
int g_failures = 0;
SDL_Window *g_window = nullptr;

// As small as the tests' screen, and never in front of what the person at the computer is doing
bool openWindow() {
  SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
  if (!SDL_Init(SDL_INIT_VIDEO) || !SDL_Vulkan_LoadLibrary(gpu::libraryPath()))
    return false;
  g_window = SDL_CreateWindow(
      "gpu_tests", 64, 32, SDL_WINDOW_VULKAN | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE);
  return g_window != nullptr;
}
} // namespace

SDL_Window *window() { return g_window; }
void fail(const char *file, int line, const std::string &message) {
  ++g_failures;
  std::printf("  %s:%d: %s\n", file, line, message.c_str());
}

bool readShaderFile(const std::string &name, std::string &text) {
  const char *base = SDL_GetBasePath();
  std::ifstream file(std::string(base ? base : "") + "../assets/shaders/" + name, std::ios::binary);
  text.assign(std::istreambuf_iterator<char>(file), {});
  return static_cast<bool>(file);
}

gpu::Shader shader(gpu::Stage stage, const std::string &text) {
  const gpu::CompiledShader compiled =
      gpu::compileShader({stage, "test", "#version 460\n" + text, {}}, readShaderFile, gpu::limits().halfFloats);
  if (compiled.spirv.empty())
    fail("shader", 0, compiled.errors);
  return gpu::createShader(stage, compiled.spirv, "test");
}

gpu::Texture target(int width, int height, gpu::Format format) {
  gpu::TextureDesc desc;
  desc.format = format;
  desc.width = width;
  desc.height = height;
  desc.target = true;
  desc.sampling = {gpu::Filter::Nearest, gpu::Filter::Nearest, gpu::Wrap::Clamp};
  desc.name = "test target";
  return gpu::createTexture(desc);
}

Color pixel(gpu::Texture texture, int x, int y, int level, int layer) {
  const std::vector<uint8_t> pixels = gpu::read(texture, level, layer);
  const size_t at = (static_cast<size_t>(y) * std::max(gpu::descOf(texture).width >> level, 1) + x) * 4;
  if (at + 4 > pixels.size())
    return {};
  return {pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]};
}

} // namespace gpuTests

int main(int argc, char **argv) {
  using namespace gpuTests;
  gpu::StartOptions options;
  options.size = {64, 32};
  options.validation = true;
  std::vector<std::string> wanted;
  bool withWindow = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--no-validation") == 0) {
      options.validation = false;
    } else if (std::strcmp(argv[i], "--window") == 0) {
      withWindow = true;
    } else if (std::strcmp(argv[i], "--list") == 0) {
      for (const Test &test : registry())
        std::printf("%s\n", test.name);
      return 0;
    } else {
      wanted.emplace_back(argv[i]);
    }
  }
  if (withWindow && !openWindow()) {
    std::printf("gpu_tests: no window to be had: %s\n", SDL_GetError());
    return 2;
  }
  options.window = window();
  const std::filesystem::path pipelines =
      std::filesystem::temp_directory_path() / ("gpu_tests_pipelines" + std::to_string(SDL_GetTicksNS()) + ".bin");
  gpu::setPipelineCachePath(pipelines.string());
  if (!gpu::start(options)) {
    std::printf("gpu_tests: %s\n", gpu::startError().c_str());
    return 2;
  }
  if (options.validation && !gpu::validating()) {
    std::printf("gpu_tests: Vulkan's validation layer is not installed (--no-validation runs without it)\n");
    return 2;
  }
  std::printf("%s, %s\n", gpu::limits().device.c_str(), gpu::limits().driver.c_str());

  int failed = 0, run = 0;
  for (const Test &test : registry()) {
    if (!wanted.empty() && std::find(wanted.begin(), wanted.end(), test.name) == wanted.end())
      continue;
    ++run;
    g_failures = 0;
    const int messages = gpu::validationMessages();
    test.function();
    gpu::endFrame();
    gpu::finish();
    if (gpu::validationMessages() != messages)
      fail(test.name, 0, std::to_string(gpu::validationMessages() - messages) + " validation messages (see the log)");
    std::printf("%s %s\n", g_failures ? "FAIL" : "PASS", test.name);
    failed += g_failures ? 1 : 0;
  }
  const int messages = gpu::validationMessages();
  gpu::shutdown();
  if (gpu::validationMessages() != messages) {
    std::printf("FAIL shutdown: validation messages (see the log)\n");
    ++failed;
  }
  if (!std::filesystem::exists(pipelines)) {
    std::printf("FAIL shutdown: the compiled pipelines were not kept\n");
    ++failed;
  }
  gpu::setPipelineCachePath(pipelines.string(), 1);
  // As a program that starts it again: nothing is left of the first time
  if (gpu::start(options)) {
    const Color green{0, 255, 0, 255};
    gpu::beginPass({{{gpu::screen(), 0, 0, gpu::Load::Clear, {0, 1, 0, 1}}}, {}, "again"});
    gpu::endPass();
    const bool drew = pixel(gpu::screen(), 0, 0) == green && gpu::validationMessages() == messages;
    gpu::shutdown();
    if (!drew) {
      std::printf("FAIL the second start draws nothing, or is not valid (see the log)\n");
      ++failed;
    }
  } else {
    std::printf("FAIL the second start: %s\n", gpu::startError().c_str());
    ++failed;
  }
  if (std::filesystem::exists(pipelines)) {
    std::printf("FAIL shutdown: compiled pipelines past the limit were kept\n");
    std::filesystem::remove(pipelines);
    ++failed;
  }
  // The GPU fails in the middle of a frame: every call still returns, nothing waits for good, and it can start again
  for (const gpu::Failure failure : {gpu::Failure::Lost, gpu::Failure::OutOfMemory}) {
    g_failures = 0;
    const int before = failed;
    if (!gpu::start(options)) {
      std::printf("FAIL the start before '%s': %s\n", gpu::describe(failure), gpu::startError().c_str());
      ++failed;
      continue;
    }
    if (gpu::failure() != gpu::Failure::None)
      fail("failure", __LINE__, "a new start remembers the last failure");
    gpu::Texture texture = target(16, 16);
    gpu::Buffer buffer = gpu::createBuffer(64);
    gpu::endFrame(); // one the GPU does
    gpu::beginPass({{{gpu::screen()}}, {}, "the last"});
    gpu::endPass();
    gpu::simulateFailure(failure);
    std::vector<uint8_t> bytes(6 * 1024 * 1024, 7);
    if (failure == gpu::Failure::OutOfMemory) { // an upload there is no memory for is only left out
      gpu::Buffer large = gpu::createBuffer(bytes.size());
      gpu::upload(large, bytes.data(), bytes.size());
      gpu::destroy(large);
      if (gpu::failure() != gpu::Failure::None)
        fail("failure", __LINE__, "an upload without memory is taken for the end");
    }
    for (int i = 0; i < 4; ++i) {
      const gpu::Slice small = gpu::allocate(1000, 256), large = gpu::allocate(bytes.size());
      if (!small.data || !large.data || reinterpret_cast<uintptr_t>(small.data) % 16 != 0)
        fail("failure", __LINE__, "no memory to write into");
      else
        std::memcpy(large.data, bytes.data(), bytes.size());
      gpu::upload(buffer, bytes.data(), 64);
      gpu::beginPass({{{texture}}, {}, "after it"});
      gpu::endPass();
      if (!gpu::read(texture).empty())
        fail("failure", __LINE__, "something was read back from work that was not done");
      gpu::beginPass({{{gpu::screen()}}, {}, "after it"});
      gpu::endPass();
      gpu::endFrame();
    }
    if (gpu::failure() != failure)
      fail("failure", __LINE__, "failure() does not say what happened");
    gpu::destroy(texture);
    gpu::shutdown();
    if (gpu::validationMessages() != 0)
      fail("failure", __LINE__, "validation messages (see the log)");
    failed += g_failures ? 1 : 0;
    std::printf("%s ending after: %s\n", failed == before ? "PASS" : "FAIL", gpu::describe(failure));
  }
  if (window()) {
    SDL_DestroyWindow(window());
    SDL_Quit();
  }
  std::printf("%d of %d tests passed\n", run - std::min(failed, run), run);
  return failed || run == 0 ? 1 : 0;
}
