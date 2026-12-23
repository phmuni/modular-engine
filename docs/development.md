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
cmake -B build -DKEEP_BUILD_TESTS=ON && cmake --build build --target engine_tests
python3 tools/run_tests.py                 # all of them, in parallel (the CPU count, at most 8): exit code 1 if any fails, failures print their output
python3 tools/run_tests.py tags camera     # only tests whose name contains one of these words
python3 tools/run_tests.py -j 1 -v         # one at a time, with the output of passing tests too
./bin/engine_tests ../tests/lua/tags.lua   # one Lua test; ./bin/engine_tests --list names the C++ ones
```

CI also runs them built with AddressSanitizer and UndefinedBehaviorSanitizer, which fail a test that touches freed memory or overflows. The same on macOS or Linux, in a folder of its own:

```bash
cmake -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DKEEP_SANITIZERS=ON -DKEEP_BUILD_TESTS=ON -DKEEP_BIN_DIR="$PWD/build-asan"
cmake --build build-asan -j 8 --target engine_tests
python3 tools/run_tests.py --binary build-asan/engine_tests --timeout 240
```

They need a window with OpenGL 4.1, but not a GPU: on Linux without a screen, install `xvfb` and Mesa's software driver (`libgl1-mesa-dri`) and run `xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/run_tests.py`, as CI does. On Windows, CI puts Mesa's `opengl32.dll` and `libgallium_wgl.dll` (llvmpipe, from pal1000/mesa-dist-win) next to `bin/engine_tests.exe` and sets `GALLIUM_DRIVER=llvmpipe`; you can do the same on a machine without a GPU. The engine's systems all start together with the window and the GL context, so there is no logic-only mode; a small window and software rendering keep the whole suite under a few minutes. Tests keep the save data in memory or in a temporary folder, never in the real save folder.

The C++ code is formatted by clang-format, and CI fails when a file is not: run `python3 tools/format.py` before a commit (`--check` only lists the files). It uses one version of clang-format, which it names at its top and gets by itself when [uv](https://docs.astral.sh/uv) is installed. `git config blame.ignoreRevsFile .git-blame-ignore-revs` makes `git blame` skip the commit that formatted everything, as GitHub does.

### The GPU layer

`src/gpu/` is the only place that knows Vulkan: textures, buffers, pipelines, passes, compute and the window's images, behind [`gpu.h`](../src/gpu/gpu.h). Its own tests are in `tests/gpu` and need nothing of the engine: `bin/gpu_tests` runs them without a window, `bin/gpu_tests --window` with one, and `run_tests.py` runs both. They turn on Vulkan's validation layer, and any message from it is a failure (`--no-validation` runs without it).

On macOS the build needs the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac), found in `~/VulkanSDK`, in `$VULKAN_SDK` or where `-DKEEP_VULKAN_SDK=<sdk>/macOS` says; its KosmicKrisp driver is copied next to each program, so players need nothing installed. On Linux and Windows the driver is the graphics card's own; the validation layer comes from the SDK or, on Linux, from the `vulkan-validationlayers` package.

### Layers

The folders of `src/` are layers: `foundation` ← `gpu` ← `components` ← `rendering` ← `systems` ← `engine`, `scripting`, `editor` and `mcp`. A file includes only its own folder and the ones before it (the last four may include each other), and CI runs `python3 tools/check_includes.py` to keep it so.

`tools/smoke_templates.py` creates a project of each kind with the launcher (Lua, C++, C++ + Lua, each as the example game and as an empty project), runs every game with `--deterministic` and `--script tools/smoke/<example|empty>.lua`, and clicks through its screens like a player (`ui.click`): main menu, Options, Play, pause menu, game over. `--script <file.lua>` works on any game: it runs a Lua script beside the game's own (onStart, onUpdate, `engine.run`). The C++ projects are built against the checkout first (minutes); `--cpp none` runs only the Lua ones in seconds.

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

## Benchmarking

`--benchmark [seconds]` (10 by default) turns vsync off, skips a 1 s warm-up and logs frame-time statistics before exiting:

```bash
./bin/engine stress --benchmark 8
# [Benchmark] 21040 frames | avg 0.380 ms (2630 FPS) | p50 0.346 | p95 0.400 | p99 1.164 | max 3.526 ms
```

Average frame time on an Apple M5 at 1280×720, 8 s runs:

| Scene | Debug | Release | Release + optimizations |
| --- | ---: | ---: | ---: |
| Space Aliens | 0.50 ms | 0.27 ms | 0.27 ms |
| Black Hole | 16.04 ms | 0.98 ms | 0.78 ms |
| Stress | 24.18 ms | 6.32 ms | 0.38 ms |

The optimizations are instanced drawing for opaque models and shadows, sparse-set component storage, frustum culling, hardware shadow PCF, allocation-free uniform lookups and reused particle buffers.

## Profiling

The frame profiler times the CPU side of every stage of the frame (input, scripts, physics, animation, the render passes...) with `PROFILE_SCOPE("name")` scopes, and the GPU side of each render pass (sun and point shadows, probe captures, SSAO, opaque, sky, transparent, resolve, bloom, FXAA/FSR, composite, the game UI, the editor's draw) with GL timer queries. The rows form a tree (`frame` holds `update`, `render` and `swap`, the wait for the buffer swap, which does not count as work); each has a moving average and the worst of the last 120 frames. It records only while something shows it, so a shipped game pays one branch per scope (nothing measurable):

- **Editor:** View > Profiler (or Settings > Performance > Profiler panel, or the Lua toggle `showProfiler`) opens a dockable panel with a graph of the last 512 frames (CPU work and the GPU's `render` span) and the table; Freeze keeps what it shows so a spike can be read.
- **F5 overlay:** total CPU work, total GPU time and the three dearest GPU passes.
- **Code:** `engine.setProfiling(true)` (Lua) / `engine.setProfiling(true)` (C++) turns it on; `engine.profile()` returns the rows (`name`, `path`, `depth`, `cpuMs`, `cpuMax`, and `gpuMs`/`gpuMax` where a pass was timed). `setProfiling(true, false)` times the CPU only. The scope macros are in [`profiler.h`](../src/foundation/profiler.h).
- **Command line:** `--benchmark 8 --profile` logs the table averaged over the measured frames after the statistics line; `--profile-cpu` leaves the GPU timers out.

```bash
./bin/engine scene ../examples/assets/games/knight/scenes/character.json --deterministic --benchmark 4 --profile-cpu
# [Profile]                                  cpu avg   cpu max   gpu avg   gpu max
# [Profile] frame                              1.211     6.536         -         -
# [Profile]   update                           0.090     0.374         -         -
# [Profile]   render                           0.460     0.640         -         -
# [Profile]     game ui                        0.108     0.230         -         -
# [Profile]   swap                             0.610     3.200         -         -
```

GPU times are read a few frames after the frames they time (a ring of 4 frames of queries; a frame whose queries are not ready is skipped, never waited for), so the newest rows lag. Drivers with timestamp queries get one `GL_TIMESTAMP` pair per pass; macOS's OpenGL has none, so each pass there is a `GL_TIME_ELAPSED` query that pauses while a pass inside it runs. Two things to know on macOS: the queries cost real time (about 0.7 to 0.9 ms a frame on the scenes above, against nothing measurable for the CPU scopes), so use `--profile-cpu` when the frame time itself is what you are comparing; and the GPU is tile-based, so work can show up in the pass where the tile is flushed (the sky row, say) rather than where it was drawn. A GPU row is the time between the GPU reaching a pass's first command and finishing its last, so a pass that waits for the CPU to submit it includes the wait. Where a row has no GPU time (it is not a pass, or the driver cannot time the GPU) the GPU columns show `-` (`gpuMs` is nil in Lua).
