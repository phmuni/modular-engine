// Main entry point for the application. Sets up the engine and runs the main loop with the provided application logic.
// Without arguments runs the example game; "--benchmark" runs the performance test (see TCC.md).

#include "foundation/core/engine.h"
#include "game/benchmark.h"
#include "game/spaceAliens.h"
#include <cstdlib>
#include <string_view>

int main(int argc, char *argv[]) {
  bool benchmark = false;
  BenchmarkOptions options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--benchmark")
      benchmark = true;
    else if (arg == "--no-vsync")
      options.vsync = false;
    else if (arg == "--fullscreen")
      options.fullscreen = true;
    else if (arg == "--seconds" && i + 1 < argc)
      options.measureSeconds = static_cast<float>(std::atof(argv[++i]));
    else if (arg == "--out" && i + 1 < argc)
      options.output = argv[++i];
  }

  Engine engine;
  if (!engine.initialize())
    return 1;

  if (benchmark) {
    Benchmark application(options);
    engine.run(application);
  } else {
    SpaceAliens application;
    engine.run(application);
  }
  return 0;
}
