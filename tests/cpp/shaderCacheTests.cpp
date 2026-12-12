// Tests for lazy lit shader variants, per-scene precompilation, failure fallback, hot reload, and program binary cache.

#include "components/camera.h"
#include "components/decal.h"
#include "components/light.h"
#include "components/terrain.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "rendering/resources/shader.h"
#include "rendering/resources/shaderCache.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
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
} // namespace

TEST_CASE(shader_variants_not_compiled_until_needed) {
  const std::string emptyScene = writeTempScene(
      "empty", R"({"format":"modular-engine-scene","version":2,"entities":[]})");
  engine.loadScene(emptyScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "empty scene to load", 300);
  steps.step(2, [&engine]() {
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(resources.isLitVariantCompiled(LitVariant::Base));
    CHECK(resources.isLitVariantCompiled(LitVariant::AlphaMask));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Terrain));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedTerrain));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Decal));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedDecal));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Impostor));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedImpostor));
    CHECK(!resources.isLitVariantCompiled(LitVariant::ImpostorCapture));
    CHECK(!resources.isLitVariantCompiled(LitVariant::TransparentSsr));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedTransparentSsr));
    // Only one of the baked/unbaked sets (here: no NO_BAKED variants compiled for an empty scene)
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedBase));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedAlphaMask));
  });
}

TEST_CASE(shader_variants_compiled_with_scene) {
  const std::string scenePath = writeTempScene("terrain_and_decal", R"({
    "format": "modular-engine-scene",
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
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    // Unbaked scene: NoBakedTerrain and NoBakedDecal compiled during scene load, baked ones stay uncompiled
    CHECK(resources.isLitVariantCompiled(LitVariant::NoBakedTerrain));
    CHECK(resources.isLitVariantCompiled(LitVariant::NoBakedDecal));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Terrain));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Decal));
    *countAfterLoad = resources.shaderCompileCount();
  });
  // Running additional frames compiles no further terrain/decal variants on demand
  steps.step(3, [&engine, countAfterLoad]() {
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK_EQ(resources.shaderCompileCount(), *countAfterLoad);
  });
}

TEST_CASE(shader_variant_on_demand_after_load) {
  engine.setWindowSize(256, 160);
  engine.setSsao(false);
  engine.setState(Toggle::Shadows, false);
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
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedDecal));
    CHECK(!resources.isLitVariantCompiled(LitVariant::Decal));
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
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(resources.isLitVariantCompiled(LitVariant::NoBakedDecal));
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

TEST_CASE(shader_variant_failure_falls_back) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  resources.setLitVariantExtraDefines(LitVariant::NoBakedTransparentSsr, "#error intentional test failure\n");
  const uint32_t baseHandle = resources.litVariant(LitVariant::Base, false);

  const int countBefore = resources.shaderCompileCount();
  const uint32_t first = resources.litVariant(LitVariant::NoBakedTransparentSsr, false);
  CHECK_EQ(first, baseHandle);
  CHECK(resources.hasLitVariantFailed(LitVariant::NoBakedTransparentSsr));
  CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedTransparentSsr));
  CHECK_EQ(resources.shaderCompileCount(), countBefore);

  // Subsequent requests do not retry compiling
  const double msAfterFirst = resources.shaderCompileMs();
  const uint32_t second = resources.litVariant(LitVariant::NoBakedTransparentSsr, false);
  CHECK_EQ(second, baseHandle);
  CHECK_NEAR(resources.shaderCompileMs(), msAfterFirst, 1e-6);

  // Frame still draws cleanly with the fallback
  engine.create("Box", Desc("box").at(0, 0, 0));
  steps.step(2, [&engine]() {
    CHECK_EQ(engine.getSystemManager().getSystem<ResourceSystem>().litVariant(LitVariant::NoBakedTransparentSsr, false),
             engine.getSystemManager().getSystem<ResourceSystem>().litVariant(LitVariant::Base, false));
  });
}

TEST_CASE(shader_binary_cache_roundtrip) {
  if (ShaderCache::binaryFormatCount() == 0) {
    LOG_I("[Test] shader_binary_cache_roundtrip: skipped (GL_NUM_PROGRAM_BINARY_FORMATS == 0 on this driver)");
    return;
  }
  const bool prevEnabled = ShaderCache::enabled();
  ShaderCache::setEnabled(true);
  const std::string vert = EngineConfig::resolvePath(EngineConfig::SHADER_VERTEX_FULLSCREEN);
  const std::string frag = EngineConfig::resolvePath(EngineConfig::SHADER_FRAGMENT_TONEMAP);
  const std::string uniqueDefine = "#define SHADER_CACHE_ROUNDTRIP_TEST 1\n";

  // First compile populates the binary cache entry
  Shader::resetCompileStats();
  {
    Shader first(vert, frag, uniqueDefine);
    CHECK(first.getShaderID() != 0);
  }
  // Second compile loads from the binary cache
  Shader::resetCompileStats();
  {
    Shader second(vert, frag, uniqueDefine);
    CHECK(second.getShaderID() != 0);
  }
  const Shader::CompileStats stats = Shader::takeCompileStats();
  CHECK_EQ(stats.programs, 1);
  CHECK_EQ(stats.fromCache, 1);
  ShaderCache::setEnabled(prevEnabled);
}

TEST_CASE(shader_binary_cache_rejects_corrupt_file) {
  const std::string dir = testing::tempDir("shader_cache_corrupt");
  const std::string path = dir + "/entry.bin";
  const std::string key = ShaderCache::makeKey("vert", "frag", "V", "R", "1.0");
  const std::string otherKey = ShaderCache::makeKey("vert2", "frag", "V", "R", "1.0");
  const std::vector<uint8_t> payload = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};

  // Valid roundtrip of the file reader/writer
  CHECK(ShaderCache::writeEntry(path, key, 0x1234u, payload));
  ShaderCache::Entry entry;
  CHECK(ShaderCache::readEntry(path, key, entry));
  CHECK_EQ(entry.binaryFormat, 0x1234u);
  CHECK_EQ(entry.binary.size(), payload.size());
  CHECK(entry.binary == payload);

  // Key hash mismatch is rejected and deletes the entry
  CHECK(!ShaderCache::readEntry(path, otherKey, entry));
  CHECK(!std::filesystem::exists(path));

  // Same-length corrupted payload (single flipped byte) is rejected and deleted
  CHECK(ShaderCache::writeEntry(path, key, 0x1234u, payload));
  {
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    CHECK(file.is_open());
    file.seekg(-1, std::ios::end);
    char last = 0;
    file.read(&last, 1);
    last ^= 0x01;
    file.seekp(-1, std::ios::end);
    file.write(&last, 1);
  }
  CHECK(!ShaderCache::readEntry(path, key, entry));
  CHECK(!std::filesystem::exists(path));

  // 1) Truncated file
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write("SHBC", 4);
  }
  CHECK(!ShaderCache::readEntry(path, key, entry));

  // 2) Wrong magic
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const uint32_t badMagic = 0xDEADBEEFu;
    const uint32_t ver = ShaderCache::kVersion;
    const uint32_t fmt = 0x1234u;
    const uint64_t len = payload.size();
    out.write(reinterpret_cast<const char *>(&badMagic), sizeof(badMagic));
    out.write(reinterpret_cast<const char *>(&ver), sizeof(ver));
    out.write(reinterpret_cast<const char *>(&fmt), sizeof(fmt));
    out.write(reinterpret_cast<const char *>(&len), sizeof(len));
    out.write(reinterpret_cast<const char *>(payload.data()), static_cast<std::streamsize>(payload.size()));
  }
  CHECK(!ShaderCache::readEntry(path, key, entry));

  // 3) Wrong version
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const uint32_t magic = ShaderCache::kMagic;
    const uint32_t badVer = ShaderCache::kVersion + 99u;
    const uint32_t fmt = 0x1234u;
    const uint64_t len = payload.size();
    out.write(reinterpret_cast<const char *>(&magic), sizeof(magic));
    out.write(reinterpret_cast<const char *>(&badVer), sizeof(badVer));
    out.write(reinterpret_cast<const char *>(&fmt), sizeof(fmt));
    out.write(reinterpret_cast<const char *>(&len), sizeof(len));
    out.write(reinterpret_cast<const char *>(payload.data()), static_cast<std::streamsize>(payload.size()));
  }
  CHECK(!ShaderCache::readEntry(path, key, entry));

  // Rewriting restores a valid entry
  CHECK(ShaderCache::writeEntry(path, key, 0x5678u, payload));
  CHECK(ShaderCache::readEntry(path, key, entry));
  CHECK_EQ(entry.binaryFormat, 0x5678u);
  ShaderCache::removeEntry(path);
}

TEST_CASE(shader_binary_cache_pruning_removes_tmp_and_old) {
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

TEST_CASE(shader_decal_variant_failure_skips_draw_without_crash) {
  engine.setWindowSize(256, 160);
  engine.setSsao(false);
  engine.setState(Toggle::Shadows, false);
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  resources.setLitVariantExtraDefines(LitVariant::Decal, "\n#error forced decal failure\n");
  resources.setLitVariantExtraDefines(LitVariant::NoBakedDecal, "\n#error forced decal failure\n");

  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(10, 1, 10).color(0.7f, 0.7f, 0.7f));
  Decal decal;
  decal.size = glm::vec2(1.0f, 1.0f);
  engine.entities().create("Mark").withTransform(glm::vec3(0.0f, 0.1f, 0.0f)).withComponent<Decal>(decal).build();

  steps.step(3, [&engine]() {
    auto &res = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(res.hasLitVariantFailed(LitVariant::NoBakedDecal));
    CHECK_EQ(res.litVariant(LitVariant::NoBakedDecal, false), uint32_t(0));
    // Clearing extra defines and hot-reloading resets failed so the variant compiles again
    res.setLitVariantExtraDefines(LitVariant::Decal, "");
    res.setLitVariantExtraDefines(LitVariant::NoBakedDecal, "");
    res.reloadLitVariants();
    CHECK(!res.hasLitVariantFailed(LitVariant::NoBakedDecal));
    CHECK(res.litVariant(LitVariant::NoBakedDecal, false) != 0);
  });
}

TEST_CASE(shader_binary_cache_key_changes_with_source) {
  const std::string v1 = "#version 410 core\nvoid main(){}\n";
  const std::string v2 = "#version 410 core\n#define DECAL\nvoid main(){}\n";
  const std::string f1 = "#version 410 core\nout vec4 c; void main(){c=vec4(1);}\n";
  const std::string f2 = "#version 410 core\nout vec4 c; void main(){c=vec4(0);}\n";

  const std::string k1 = ShaderCache::makeKey(v1, f1, "VendorA", "RendererA", "4.1");
  const std::string k1Again = ShaderCache::makeKey(v1, f1, "VendorA", "RendererA", "4.1");
  const std::string kDiffDefine = ShaderCache::makeKey(v2, f1, "VendorA", "RendererA", "4.1");
  const std::string kDiffFrag = ShaderCache::makeKey(v1, f2, "VendorA", "RendererA", "4.1");
  const std::string kDiffDriver = ShaderCache::makeKey(v1, f1, "VendorA", "RendererA", "4.2");

  CHECK_EQ(k1, k1Again);
  CHECK_EQ(ShaderCache::entryPathForKey(k1), ShaderCache::entryPathForKey(k1Again));
  CHECK(k1 != kDiffDefine);
  CHECK(k1 != kDiffFrag);
  CHECK(k1 != kDiffDriver);
  CHECK(ShaderCache::entryPathForKey(k1) != ShaderCache::entryPathForKey(kDiffDefine));
  CHECK(ShaderCache::entryPathForKey(k1) != ShaderCache::entryPathForKey(kDiffFrag));
  CHECK(ShaderCache::entryPathForKey(k1) != ShaderCache::entryPathForKey(kDiffDriver));
}

TEST_CASE(shader_hot_reload_only_rebuilds_compiled_variants) {
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  // At startup only Base and AlphaMask are compiled; compile one lazy variant (NoBakedDecal)
  CHECK(resources.isLitVariantCompiled(LitVariant::Base));
  CHECK(resources.isLitVariantCompiled(LitVariant::AlphaMask));
  CHECK(!resources.isLitVariantCompiled(LitVariant::Terrain));
  CHECK(!resources.isLitVariantCompiled(LitVariant::Impostor));
  CHECK(resources.litVariant(LitVariant::NoBakedDecal, false) != 0);

  const int compiledBefore = resources.shaderCompileCount();
  CHECK(resources.reloadLitVariants());
  const int compiledAfter = resources.shaderCompileCount();

  // Exactly the 3 already-compiled lit variants (Base, AlphaMask, NoBakedDecal) were rebuilt
  CHECK_EQ(compiledAfter - compiledBefore, 3);
  CHECK(!resources.isLitVariantCompiled(LitVariant::Terrain));
  CHECK(!resources.isLitVariantCompiled(LitVariant::Impostor));
  CHECK(!resources.isLitVariantCompiled(LitVariant::TransparentSsr));
}

// A model that can become an impostor when far (Auto, LOD on, a static mesh of at least 128 triangles) has the impostor
// variants ready after load; one marked "impostor": false (and a small mesh) does not need them
TEST_CASE(shader_impostor_variants_prepared_for_auto_models) {
  const std::string farScene = writeTempScene("auto_impostor", R"({
    "format": "modular-engine-scene", "version": 2,
    "entities": [
      {"name": "Cam", "components": {"Transform": {"position": [0, 1, 8]}, "Camera": {"active": true}}},
      {"name": "Ball", "components": {"Transform": {"position": [0, 0, 0]}, "Model": {"path": "models/sphere/sphere.obj"}}}
    ]
  })");
  const std::string offScene = writeTempScene("no_impostor", R"({
    "format": "modular-engine-scene", "version": 2,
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
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(!resources.isLitVariantCompiled(LitVariant::ImpostorCapture));
    CHECK(!resources.isLitVariantCompiled(LitVariant::NoBakedImpostor));
    engine.loadScene(farScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "scene with an Auto impostor model to load", 300);
  steps.step(1, [&engine]() {
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(resources.isLitVariantCompiled(LitVariant::ImpostorCapture));
    CHECK(resources.isLitVariantCompiled(LitVariant::NoBakedImpostor));
  });
}

// An additive scene (and so a streamed area, which loads the same way) prepares the variants it brings before its
// first frame, not on demand while the game runs
TEST_CASE(shader_variants_prepared_for_additive_scene) {
  const std::string baseScene = writeTempScene(
      "additive_base", R"({"format":"modular-engine-scene","version":2,"entities":[
        {"name": "Cam", "components": {"Transform": {"position": [0, 4, 8]}, "Camera": {"active": true}}}]})");
  const std::string extraScene = writeTempScene(
      "additive_terrain", R"({"format":"modular-engine-scene","version":2,"entities":[
        {"name": "Ground", "components": {"Transform": {"position": [0, 0, 0]},
                                          "Terrain": {"size": 16.0, "height": 2.0, "resolution": 17}}}]})");
  auto countAfterLoad = std::make_shared<int>(0);
  engine.loadScene(baseScene);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "base scene to load", 300);
  steps.step(1, [&engine, extraScene]() {
    CHECK(!engine.getSystemManager().getSystem<ResourceSystem>().isLitVariantCompiled(LitVariant::NoBakedTerrain));
    engine.loadSceneAdditive(extraScene);
  });
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "additive terrain scene to load", 300);
  steps.step(1, [&engine, countAfterLoad]() {
    const auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    CHECK(resources.isLitVariantCompiled(LitVariant::NoBakedTerrain));
    *countAfterLoad = resources.shaderCompileCount();
  });
  steps.step(3, [&engine, countAfterLoad]() {
    CHECK_EQ(engine.getSystemManager().getSystem<ResourceSystem>().shaderCompileCount(), *countAfterLoad);
  });
}
