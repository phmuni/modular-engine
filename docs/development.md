# Working on the engine

Tests, regression images, benchmarks and profiling. Part of the [documentation](README.md).

- [Regression tests](#regression-tests)
- [Behavior tests](#behavior-tests)
- [Benchmarking](#benchmarking)
- [Profiling](#profiling)

## Regression tests

`tools/regression.py` runs every example and scene with `--deterministic` (fixed 1/60 s frames, seeded randomness, scene switches and texture uploads that do not depend on background threads), so a build renders the same pixels every time. It compares a screenshot of each with a reference PNG and a short benchmark with a stored baseline, and fails on changed pixels, warnings in the log, or frames more than 20 % slower:

```bash
python3 tools/regression.py --update   # record references and baselines from a build you trust
python3 tools/regression.py            # after a change: exit code 1 on a regression
python3 tools/regression.py --only aliens --images-only
```

To compare the speed of two builds, `tools/compare_builds.py` runs them in alternating rounds and prints the median of each case, how much its rounds differ, and the ratio between the two. Keep a copy of the build from before the change (its `bin/`, with `assets/` and `examples/` beside it):

```bash
python3 tools/compare_builds.py build/before/bin bin                  # every case, five rounds
python3 tools/compare_builds.py build/before/bin bin --only stress --scale 2
python3 tools/compare_builds.py bin --profile gpu --json stages.json   # and the time of each stage
```

References and baselines describe this machine's GPU, speed and build type, so they live in `tests/regression/` and are not committed; changed screenshots and diff images (changes in red) go to `tests/regression/out/`. Python's standard library is enough.

## Behavior tests

`tests/` holds tests of the game API itself (entity handles, `engine.create`, prefabs, tags, timers, `wait`, tweens, the camera rig, physics, navigation, saved data, UI helpers, text and mouse input). Each one is a start of `bin/engine_tests`, which opens a window, runs the test on fixed 1/60 s frames (`--deterministic`) and exits non-zero when a check fails or the test hangs. Lua tests are scripts in `tests/lua`; C++ tests are `TEST_CASE`s in `tests/cpp` that drive `Engine` through the same facades.

```bash
cmake -B build -DKEEP_BUILD_TESTS=ON && cmake --build build -j 8 --target engine_tests gpu_tests
python3 tools/run_tests.py                 # all of them, in parallel (the CPU count, at most 8): exit code 1 if any fails, failures print their output
python3 tools/run_tests.py tags camera     # only tests whose name contains one of these words
python3 tools/run_tests.py -j 1 -v         # one at a time, with the output of passing tests too
./bin/engine_tests ../tests/lua/tags.lua   # one Lua test; ./bin/engine_tests --list names the C++ ones
```

CI also runs them built with AddressSanitizer and UndefinedBehaviorSanitizer, which fail a test that touches freed memory or overflows. The same on macOS or Linux, in a folder of its own:

```bash
cmake -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DKEEP_SANITIZERS=ON -DKEEP_BUILD_TESTS=ON -DKEEP_BIN_DIR="$PWD/build-asan"
cmake --build build-asan -j 8 --target engine_tests gpu_tests
python3 tools/run_tests.py --binary build-asan/engine_tests --timeout 240
```

They need a window with Vulkan 1.3, but not a GPU: on Linux without a screen, install `xvfb` and Mesa's software driver (`mesa-vulkan-drivers`) and run `xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/run_tests.py`, as CI does. On Windows, CI uses the same driver (lavapipe, from pal1000/mesa-dist-win), named in the registry (`HKLM\SOFTWARE\Khronos\Vulkan\Drivers`), since Vulkan ignores `VK_DRIVER_FILES` in a program run as administrator. The engine's systems all start together with the window and the GPU, so there is no logic-only mode. Tests keep the save data in memory or in a temporary folder, never in the real save folder.

They run with Vulkan's validation layer on, and any message from it fails the test, as does not having it installed ([where it comes from](#the-gpu-layer)); `--no-validation` runs without it. Any program of the engine takes `--validation` to log what the layer says.

The C++ code is formatted by clang-format, and CI fails when a file is not: run `python3 tools/format.py` before a commit (`--check` only lists the files). It uses one version of clang-format, which it names at its top and gets by itself when [uv](https://docs.astral.sh/uv) is installed. `git config blame.ignoreRevsFile .git-blame-ignore-revs` makes `git blame` skip the commit that formatted everything, as GitHub does.

`tools/smoke_templates.py` creates projects with the launcher (in Lua and with C++ too, each as the example game and as an empty project; the empty one gets its C++ from `--add-cpp`), runs every game with `--deterministic` and `--script tools/smoke/<example|empty>.lua`, and clicks through its screens like a player (`ui.click`): main menu, Options, Play, pause menu, game over. `--script <file.lua>` works on any game: it runs a Lua script beside the game's own (onStart, onUpdate, `engine.run`). The C++ projects are built against the checkout first (minutes); `--cpp none` runs only the Lua ones in seconds.

To add a Lua test, create `tests/lua/<name>.lua`; the runner finds it. The global `test` helper reports failures with their line and lets the script go on:

```lua
-- tests/lua/pickups.lua
test.run(function()                      -- engine.run, then test.done() when it returns; it may wait()
  local coin = engine.create("Coin", { model = "sphere", tags = { "pickup" } })
  test.eq(#engine.findTagged("pickup"), 1)
  test.near(coin.position, vec3(0, 0, 0), 0.01)
  tween.to(coin, "position", vec3(0, 3, 0), 1)
  wait(1.1)                              -- game time: 66 fixed frames
  test.near(coin.position.y, 3, 0.001)
end)
```

`test.ok`, `test.eq` (also tables and vec3s), `test.near`, `test.expectError("part of a message")` (for a script error the test provokes on purpose; any other reported script error fails the test), `test.frame()` and `test.done()` are in `tests/lua/test.lua`. A test that never calls `test.done()` fails after 1200 frames. Files it needs go in `tests/fixtures` (paths like `../tests/fixtures/turret.json` work from the executable's folder).

To add a C++ test, add a `TEST_CASE` to a file in `tests/cpp` (the build picks up new files after a CMake re-run). The body runs once at the start and queues later checks with `steps`, since the engine owns the loop:

```cpp
TEST_CASE(coin_spins) {
  GameEntity coin = engine.create("Coin", Desc("sphere").at(0, 1, 0).tags({"pickup"}));
  CHECK_EQ(engine.findTagged("pickup").size(), size_t(1));
  steps.seconds(1.0f, [coin]() { CHECK_NEAR(coin.position(), glm::vec3(0, 1, 0), 0.01f); });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
}
```

`CHECK`, `CHECK_EQ` and `CHECK_NEAR` record a failure and go on; `testing::tempDir("name")` gives a temporary folder removed at exit; `Desc` (`tests/cpp/describe.h`) writes an `EntityDesc` in a line. Events can be pushed with `SDL_PushEvent` (see `uiInputTests.cpp`); the engine reads them at the start of the next frame.

### The GPU layer

`src/gpu/` is the only place that knows Vulkan: textures, buffers, pipelines, passes, compute and the window's images, behind [`gpu.h`](../src/gpu/gpu.h). Its own tests are in `tests/gpu` and need nothing of the engine: `bin/gpu_tests` runs them without a window, `bin/gpu_tests --window` with one, and `run_tests.py` runs both. They turn on Vulkan's validation layer, and any message from it is a failure (`--no-validation` runs without it).

On macOS the build needs the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac), found in `~/VulkanSDK`, in `$VULKAN_SDK` or where `-DKEEP_VULKAN_SDK=<sdk>/macOS` says (a game built against a checkout also looks where the checkout's `build/` found it); its KosmicKrisp driver is copied next to each program, so players need nothing installed. On Linux and Windows the driver is the graphics card's own; the validation layer comes from the SDK. On Linux the `vulkan-validationlayers` package also has it, but Ubuntu 24.04's is too old and reports hazards where there are none: CI takes the SDK's and points `VK_LAYER_PATH` at it.

### Layers

The folders of `src/` are layers: `foundation` ← `gpu` ← `components` ← `rendering` ← `systems` ← `engine`, `scripting`, `editor` and `mcp`. A file includes only its own folder and the ones before it (the last four may include each other), and CI runs `python3 tools/check_includes.py` to keep it so.

## Benchmarking

`--benchmark [seconds]` (10 by default) draws without showing the frames, so the display does not hold them back, skips a 1 s warm-up and logs frame-time statistics before exiting:

```bash
./bin/engine stress --deterministic --benchmark 8
# [Benchmark] 11821 frames | avg 0.677 ms (1477 FPS) | p50 0.711 | p95 0.812 | p99 0.866 | max 1.913 ms
```

`--deterministic` also gives the window the same 1280×720 pixels every time. Without it the window has the size it was left at, in the display's real pixels, several times as many on a Retina screen.

Median frame time of a Release build on an Apple M5:

| Scene | 1280×720 | 2560×1440 |
| --- | ---: | ---: |
| Stress (2500 boxes) | 0.53 ms | 1.30 ms |
| Black Hole | 0.94 ms | 1.51 ms |
| `dungeon.json` | 0.72 ms | 2.50 ms |
| `ssr.json` | 1.16 ms | 4.39 ms |
| `many_lights.json` | 1.26 ms | 4.32 ms |

The time goes mostly to the GPU, and there to the pixels: it follows the render scale. What keeps the rest small: alike models drawn as instances of one draw, each model's place worked out only when it moves, frustum and occlusion culling, lights kept in clusters, and shadow maps drawn again only when something in them moved (the sun's also when the view does), each with only what casts into what the camera sees.

`tools/compare_builds.py` measures two builds in alternating rounds, which is how to tell whether a change made the engine faster ([above](#regression-tests)).

## Profiling

The frame profiler times the CPU side of every stage of the frame (input, scripts, physics, animation, the render passes...) with `PROFILE_SCOPE("name")` scopes, and the GPU side of each render pass (sun and point shadows, probe captures, SSAO, the scene, bloom, FXAA/FSR, composite, the game UI, the editor's draw) with timestamps written before and after it. What is drawn inside a pass (opaque, sky, transparent) has a CPU time alone, as the GPU tells no time in there. For the same reason the game UI, which otherwise goes on in the composite's pass, has one of its own while the profiler records, and costs a little more than without it. The rows form a tree (`frame` holds `update`, `render` and `swap`, the wait for the buffer swap, which does not count as work); each has a moving average and the worst of the last 120 frames. It records only while something shows it, so a shipped game pays one branch per scope (nothing measurable):

- **Editor:** View > Profiler (or Settings > Performance > Profiler panel, or the Lua toggle `showProfiler`) opens a dockable panel with a graph of the last 512 frames (CPU work and the GPU's `render` span) and the table; Freeze keeps what it shows so a spike can be read.
- **F5 overlay:** total CPU work, total GPU time and the three dearest GPU passes.
- **Code:** `engine.setProfiling(true)` (Lua) / `engine.setProfiling(true)` (C++) turns it on; `engine.profile()` returns the rows (`name`, `path`, `depth`, `cpuMs`, `cpuMax`, and `gpuMs`/`gpuMax` where a pass was timed). `setProfiling(true, false)` times the CPU only. The scope macros are in [`profiler.h`](../src/foundation/profiler.h).
- **Command line:** `--benchmark 8 --profile` logs the table averaged over the measured frames after the statistics line; `--profile-cpu` leaves the GPU's times out: they cost time of their own (on macOS close to 0.1 ms a pass).

```bash
./bin/engine scene ../examples/assets/games/knight/scenes/character.json --deterministic --benchmark 4 --profile-cpu
# [Profile]                                  cpu avg   cpu max   gpu avg   gpu max
# [Profile] frame                              0.760     2.829         -         -
# [Profile]   update                           0.113     2.555         -         -
# [Profile]   render                           0.243     0.529         -         -
# [Profile]     occlusion                      0.089     0.138         -         -
# [Profile]     post                           0.064     0.175         -         -
# [Profile]   swap                             0.404     1.458         -         -
```

GPU times are read when the frame they time has finished, a couple of frames later, never waited for, so the newest rows lag. A GPU row is the time between the GPU reaching a pass's first command and finishing its last. On a tile-based GPU (every Mac) the passes of a frame overlap, vertices of one beside pixels of another, so the rows can add up to more than the `render` row that holds them. Where a row has no GPU time (it is not a pass) the GPU columns show `-` (`gpuMs` is nil in Lua).
