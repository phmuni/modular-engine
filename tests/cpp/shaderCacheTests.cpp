// Shaders are compiled when something needs them, those of a scene as it loads rather than while it plays, one with
// errors once, and what was compiled is kept on disk (shaderCache.h).

#include "components/camera.h"
#include "components/decal.h"
#include "components/light.h"
#include "components/terrain.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "gpu/gpu.h"
#include "rendering/resources/shader.h"
#include "rendering/resources/shaderCache.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneShaders.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
std::string writeTempScene(const std::string &name, const std::string &jsonText) {
  const std::string dir = testing::tempDir("shader_cache");
  const std::string path = dir + "/" + name + ".json";
  std::ofstream out(path, std::ios::trunc);
  out << jsonText;
  return path;
}

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }
bool isCompiled(Engine &engine, SceneShader shader) {
  return engine.getSystemManager().getSystem<RenderSystem>().sceneShaders().isCompiled(shader);
}
} // namespace

TEST_CASE(scene_shaders_not_compiled_until_needed) {
  const std::string emptyScene = writeTempScene("empty", R"({"format":"keep-scene","version":2,"entities":[]})");
  engine.loadScene(emptyScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "empty scene to load", 300);
  steps.step(2, [&engine]() {
    for (SceneShader shader : {SceneShader::Terrain, SceneShader::TerrainDepth, SceneShader::Decal,
                               SceneShader::DecalMultiply, SceneShader::Impostor, SceneShader::ImpostorPictures})
      CHECK(!isCompiled(engine, shader));
  });
}

TEST_CASE(scene_shaders_compiled_with_the_scene) {
  const std::string scenePath = writeTempScene("terrain_and_decal", R"({
    "format": "keep-scene",
    "version": 2,
    "entities": [
      {
        "name": "Cam",
        "components": {
          "Transform": { "position": [0, 4, 8], "rotation": [-15, 0, 0] },
          "Camera": { "active": true }
        }
      },
      {
        "name": "Sun",
        "components": {
          "Transform": { "position": [0, 10, 0] },
          "Light": { "type": "directional", "direction": [0, -1, 0], "color": [1, 1, 1], "intensity": 1.0 }
        }
      },
      {
        "name": "Ground",
        "components": {
          "Transform": { "position": [0, 0, 0] },
          "Terrain": { "size": 16.0, "height": 2.0, "resolution": 17 }
        }
      },
      {
        "name": "Mark",
        "components": {
          "Transform": { "position": [0, 0.1, 0] },
          "Decal": { "size": [1.0, 1.0], "reach": 1.0 }
        }
      }
    ]
  })");
  auto countAfterLoad = std::make_shared<int>(0);
  engine.loadScene(scenePath);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "terrain and decal scene to load", 300);
  steps.step(1, [&engine, countAfterLoad]() {
    CHECK(isCompiled(engine, SceneShader::Terrain));
    CHECK(isCompiled(engine, SceneShader::TerrainDepth));
    CHECK(isCompiled(engine, SceneShader::Decal));
    *countAfterLoad = resourcesOf(engine).shaderCompileCount();
  });
  // Drawing it compiles no more
  steps.step(3, [&engine, countAfterLoad]() { CHECK_EQ(resourcesOf(engine).shaderCompileCount(), *countAfterLoad); });
}

TEST_CASE(scene_shader_on_demand_after_load) {
  engine.setWindowSize(256, 160);
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  engine.getEntityManager().setCreatingRuntime(false);
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(10, 1, 10).color(0.7f, 0.7f, 0.7f));
  engine.getEntityManager().setCreatingRuntime(true);
  engine.entities()
      .create("Sun")
      .withTransform(glm::vec3(0.0f))
      .withLight(Light::directional(glm::vec3(0, -1, 0)))
      .build();
  engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0, 4, 0.01f), glm::vec3(0.0f));

  const std::string beforeShot = testing::tempDir("shader_cache") + "/before_decal.bmp";
  const std::string afterShot = testing::tempDir("shader_cache") + "/after_decal.bmp";
  steps.step(2, [&engine, beforeShot]() {
    CHECK(!isCompiled(engine, SceneShader::Decal));
    engine.captureScreenshot(beforeShot, 0.0f, false);
  });
  steps.step(2, [&engine]() {
    DecalOptions opts;
    opts.position = glm::vec3(0.0f, 0.0f, 0.0f);
    opts.normal = glm::vec3(0.0f, 1.0f, 0.0f);
    opts.size = glm::vec2(2.0f, 2.0f);
    opts.color = glm::vec4(0.9f, 0.1f, 0.1f, 1.0f);
    CHECK(engine.addDecal(opts) != 0);
  });
  steps.step(2, [&engine, afterShot]() {
    CHECK(isCompiled(engine, SceneShader::Decal));
    engine.captureScreenshot(afterShot, 0.0f, false);
  });
  steps.step(2, [beforeShot, afterShot]() {
    SDL_Surface *b = SDL_LoadBMP(beforeShot.c_str());
    SDL_Surface *a = SDL_LoadBMP(afterShot.c_str());
    SDL_Surface *br = b ? SDL_ConvertSurface(b, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_Surface *ar = a ? SDL_ConvertSurface(a, SDL_PIXELFORMAT_RGBA32) : nullptr;
    CHECK(br != nullptr && ar != nullptr);
    if (br && ar) {
      const uint8_t *bp = static_cast<const uint8_t *>(br->pixels) + (br->h / 2) * br->pitch + (br->w / 2) * 4;
      const uint8_t *ap = static_cast<const uint8_t *>(ar->pixels) + (ar->h / 2) * ar->pitch + (ar->w / 2) * 4;
      // Red decal visibly changes the center pixel compared to the gray floor
      CHECK(ap[0] > ap[1] + 20);
      CHECK(std::abs(int(ap[0]) - int(bp[0])) + std::abs(int(ap[1]) - int(bp[1])) > 20);
    }
    SDL_DestroySurface(br);
    SDL_DestroySurface(ar);
    SDL_DestroySurface(b);
    SDL_DestroySurface(a);
  });
}

TEST_CASE(shader_with_errors_is_compiled_once) {
  const std::string file = testing::tempDir("shader_errors") + "/broken.glsl";
  std::ofstream(file) << "void surface(inout Surface s) { s.albedo = nonsense; }\n";
  engine.create("Box", Desc("box").at(0, 0, 0)).setShader(file);
  const auto count = std::make_shared<int>(0);
  steps.step(2, [&engine, file, count]() {
    CHECK(!resourcesOf(engine).findCustomShader(file)->ok);
    CHECK(!resourcesOf(engine).findCustomShader(file)->lastError.empty());
    Shader::resetCompileStats();
    *count = resourcesOf(engine).shaderCompileCount();
  });
  // The frames after it draw the box with the standard shader, and do not try again
  steps.step(4, [&engine, count]() { CHECK_EQ(resourcesOf(engine).shaderCompileCount(), *count); });
}

TEST_CASE(shader_cache_keeps_what_was_compiled) {
  const bool wasEnabled = ShaderCache::enabled();
  ShaderCache::setEnabled(true);
  const std::string define = "#define SHADER_CACHE_TEST " + std::to_string(SDL_GetTicksNS()) + "\n"; // not there yet
  for (const int fromCache : {0, 2}) {
    Shader::resetCompileStats();
    CHECK(Shader("fullscreen.vert", "tonemap.frag", define).isValid());
    const Shader::CompileStats stats = Shader::takeCompileStats();
    CHECK_EQ(stats.shaders, 2); // one for each stage
    CHECK_EQ(stats.fromCache, fromCache);
  }
  ShaderCache::setEnabled(wasEnabled);
}

TEST_CASE(shader_cache_rejects_damaged_files) {
  const std::string path = testing::tempDir("shader_cache_damaged") + "/entry.bin";
  const std::string key = ShaderCache::makeKey({"surface.frag", "text"}),
                    other = ShaderCache::makeKey({"surface.frag", "txet"});
  const std::vector<uint32_t> spirv = {0x07230203, 0x11223344, 0x55667788};
  std::vector<uint32_t> read;
  const auto write = [&] {
    CHECK(ShaderCache::writeEntry(path, key, spirv));
    CHECK(ShaderCache::readEntry(path, key, read));
    CHECK(read == spirv);
  };
  const auto changeByte = [&](std::streamoff at, std::ios::seekdir from) {
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    CHECK(file.is_open());
    file.seekg(at, from);
    const char changed = static_cast<char>(file.get() ^ 1);
    file.seekp(at, from);
    file.put(changed);
  };
  const auto isRejected = [&](const std::string &by) {
    CHECK(!ShaderCache::readEntry(path, by, read));
    CHECK(!std::filesystem::exists(path)); // and deleted, to be compiled again
  };
  write();
  isRejected(other);
  write();
  changeByte(-1, std::ios::end); // of the shader
  isRejected(key);
  write();
  changeByte(0, std::ios::beg); // what kind of file it is
  isRejected(key);
  write();
  changeByte(4, std::ios::beg); // its version
  isRejected(key);
  write();
  std::filesystem::resize_file(path, std::filesystem::file_size(path) - 4);
  isRejected(key);
  std::ofstream(path, std::ios::binary) << "SHBC";
  isRejected(key);
  write(); // and written over whatever was there
}

TEST_CASE(shader_cache_pruning_removes_tmp_and_old) {
  const std::string dir = testing::tempDir("shader_cache_prune");
  const std::string tmpFile = dir + "/leftover.tmp";
  const std::string busyTmp = dir + "/in_progress.tmp"; // another engine's write that has not been renamed yet
  const std::string oldBin = dir + "/old.bin";
  const std::string recentBin = dir + "/recent.bin";
  const std::string newerBin = dir + "/newer.bin";

  auto writeBytes = [](const std::string &p, size_t n) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    std::vector<char> buf(n, 'x');
    out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
  };
  writeBytes(tmpFile, 64);
  writeBytes(busyTmp, 64);
  writeBytes(oldBin, 100);
  writeBytes(recentBin, 100);
  writeBytes(newerBin, 100);

  const auto now = std::filesystem::file_time_type::clock::now();
  std::filesystem::last_write_time(tmpFile, now - std::chrono::hours(2));
  std::filesystem::last_write_time(oldBin, now - std::chrono::hours(24 * 40));
  std::filesystem::last_write_time(recentBin, now - std::chrono::hours(24 * 5));
  std::filesystem::last_write_time(newerBin, now - std::chrono::hours(1));

  ShaderCache::pruneCache(dir, 30, 1024 * 1024);
  CHECK(!std::filesystem::exists(tmpFile));
  CHECK(std::filesystem::exists(busyTmp));
  CHECK(!std::filesystem::exists(oldBin));
  CHECK(std::filesystem::exists(recentBin));
  CHECK(std::filesystem::exists(newerBin));

  // Size cap evicts oldest first (recentBin removed, newerBin kept)
  ShaderCache::pruneCache(dir, 30, 150);
  CHECK(!std::filesystem::exists(recentBin));
  CHECK(std::filesystem::exists(newerBin));
}

TEST_CASE(shader_cache_key_changes_with_what_goes_in) {
  const std::string key = ShaderCache::makeKey({"a.frag", "#define A\n", "void main() {}"});
  CHECK_EQ(key, ShaderCache::makeKey({"a.frag", "#define A\n", "void main() {}"}));
  CHECK_EQ(ShaderCache::entryPathForKey(key),
           ShaderCache::entryPathForKey(ShaderCache::makeKey({"a.frag", "#define A\n", "void main() {}"})));
  // Another file, define or text, and the same characters split elsewhere
  for (const std::string &other : {ShaderCache::makeKey({"b.frag", "#define A\n", "void main() {}"}),
                                   ShaderCache::makeKey({"a.frag", "#define B\n", "void main() {}"}),
                                   ShaderCache::makeKey({"a.frag", "#define A\n", "void main() { }"}),
                                   ShaderCache::makeKey({"a.frag", "#define A\nvoid", " main() {}"}),
                                   ShaderCache::makeKey({"a.frag", "#define A\n"})}) {
    CHECK(key != other);
    CHECK(ShaderCache::entryPathForKey(key) != ShaderCache::entryPathForKey(other));
  }
}

TEST_CASE(shader_hot_reload_compiles_only_what_changed) {
  const std::string dir = testing::tempDir("shader_reload");
  const auto write = [dir](const char *name, float red) {
    std::ofstream(dir + "/" + name) << "void surface(inout Surface s) { s.albedo.r = " << red << "; }\n";
  };
  write("a.glsl", 0.25f);
  write("b.glsl", 0.25f);
  engine.create("A", Desc("box").at(-1, 0, 0)).setShader(dir + "/a.glsl");
  engine.create("B", Desc("box").at(1, 0, 0)).setShader(dir + "/b.glsl");
  steps.step(2, [&engine, dir, write]() {
    ResourceSystem &resources = resourcesOf(engine);
    int before = resources.shaderCompileCount();
    CHECK(!resources.reloadChangedShaders()); // the engine's own files, and these
    CHECK_EQ(resources.shaderCompileCount(), before);
    write("a.glsl", 0.75f);
    std::filesystem::last_write_time(dir + "/a.glsl",
                                     std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
    before = resources.shaderCompileCount();
    CHECK(resources.reloadChangedShaders());
    CHECK(resources.shaderCompileCount() > before);
    CHECK(resources.findCustomShader(dir + "/a.glsl")->ok);
    CHECK(!resources.reloadChangedShaders());
  });
}

// A model that can become an impostor when far (Auto, LOD on, a static mesh of at least 128 triangles) has the
// impostors' shaders ready after load; one marked "impostor": false (and a small mesh) does not need them
TEST_CASE(scene_shaders_prepared_for_auto_impostors) {
  const std::string farScene = writeTempScene("auto_impostor", R"({
    "format": "keep-scene", "version": 2,
    "entities": [
      {"name": "Cam", "components": {"Transform": {"position": [0, 1, 8]}, "Camera": {"active": true}}},
      {"name": "Ball", "components": {"Transform": {"position": [0, 0, 0]}, "Model": {"path": "models/sphere/sphere.obj"}}}
    ]
  })");
  const std::string offScene = writeTempScene("no_impostor", R"({
    "format": "keep-scene", "version": 2,
    "entities": [
      {"name": "Cam", "components": {"Transform": {"position": [0, 1, 8]}, "Camera": {"active": true}}},
      {"name": "Ball", "components": {"Transform": {"position": [0, 0, 0]},
                                      "Model": {"path": "models/sphere/sphere.obj", "impostor": false}}},
      {"name": "Box", "components": {"Transform": {"position": [2, 0, 0]}, "Model": {"path": "models/box/box.obj"}}}
    ]
  })");
  engine.loadScene(offScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "scene without impostors to load", 300);
  steps.step(1, [&engine, farScene]() {
    CHECK(!isCompiled(engine, SceneShader::ImpostorPictures));
    CHECK(!isCompiled(engine, SceneShader::Impostor));
    engine.loadScene(farScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "scene with an Auto impostor model to load", 300);
  steps.step(1, [&engine]() {
    CHECK(isCompiled(engine, SceneShader::ImpostorPictures));
    CHECK(isCompiled(engine, SceneShader::Impostor));
  });
}

// An additive scene (and so a streamed area, which loads the same way) prepares the shaders of what it brings before
// its first frame, not on demand while the game runs
TEST_CASE(scene_shaders_prepared_for_an_additive_scene) {
  const std::string baseScene = writeTempScene("additive_base", R"({"format":"keep-scene","version":2,"entities":[
        {"name": "Cam", "components": {"Transform": {"position": [0, 4, 8]}, "Camera": {"active": true}}}]})");
  const std::string extraScene = writeTempScene("additive_terrain", R"({"format":"keep-scene","version":2,"entities":[
        {"name": "Ground", "components": {"Transform": {"position": [0, 0, 0]},
                                          "Terrain": {"size": 16.0, "height": 2.0, "resolution": 17}}}]})");
  auto countAfterLoad = std::make_shared<int>(0);
  engine.loadScene(baseScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "base scene to load", 300);
  steps.step(1, [&engine, extraScene]() {
    CHECK(!isCompiled(engine, SceneShader::Terrain));
    engine.loadSceneAdditive(extraScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "additive terrain scene to load", 300);
  steps.step(1, [&engine, countAfterLoad]() {
    CHECK(isCompiled(engine, SceneShader::Terrain));
    *countAfterLoad = resourcesOf(engine).shaderCompileCount();
  });
  steps.step(3, [&engine, countAfterLoad]() { CHECK_EQ(resourcesOf(engine).shaderCompileCount(), *countAfterLoad); });
}

// The frame in which something is first seen does not wait for its pipelines to be made: loading its scene did that.
// Everything after the scene's passes was made with the frames before.
TEST_CASE(scenes_load_with_the_pipelines_they_draw_with) {
  engine.setWindowSize(640, 360);
  engine.graphics().setTaa(true);
  steps.step(4, [] {});
  const std::string glass = writeTempScene("glass", R"({"format":"keep-scene","version":2,"entities":[
        {"name": "Cam", "components": {"Transform": {"position": [0, 1, 8]}, "Camera": {"active": true}}},
        {"name": "Pane", "components": {"Transform": {"position": [0, 1, 0]}, "Model": {"path": "models/box/box.obj",
                         "opacity": 0.4, "parts": [{"part": 0, "refraction": 0.5}]}}}]})");
  for (const std::string scene :
       {"custom_shaders", "decals", "dungeon", "open_world", "ssr", "reflection_probes", ""}) {
    const auto before = std::make_shared<size_t>(0);
    steps.step(1, [&engine, scene, before, glass] {
      *before = gpu::pipelinesUnprepared();
      engine.loadScene(scene.empty() ? glass : "../examples/assets/scenes/" + scene + ".json");
    });
    steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 600);
    steps.step(8, [scene, before] {
      const size_t made = gpu::pipelinesUnprepared() - *before;
      if (made != 0)
        testing::context().fail((scene.empty() ? "glass" : scene) + ": " + std::to_string(made) +
                                " pipelines were made as it was drawn");
    });
  }
}
