// Levels of detail: the simplified versions a mesh gets when it loads (they exist, shrink, keep their parts and their
// borders, and come back from the mesh cache), which one a model is drawn at (by distance, with the bias and the
// per-model switch, the same in the sun's shadow pass, without cracks between parts, skinned models still posed), and
// what scenes and the settings keep.

#include "components/animator.h"
#include "components/camera.h"
#include "components/light.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "engine/playerSettings.h"
#include "rendering/resources/mesh.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <set>
#include <tuple>
#include <vector>

namespace {
const std::string kKnight = "models/knight/knight.glb";
const std::string kSphere = "models/sphere/sphere.obj"; // 3968 triangles: three levels

RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }
const Mesh &meshOf(Engine &engine, Entity entity) {
  return engine.getSystemManager().getSystem<ResourceSystem>().getMesh(engine.get<Model>(entity).meshHandle);
}
// The last frame drawn: the steps run before the next one starts
const RenderStats &statsOf(Engine &engine) { return renderOf(engine).getRenderer().getLastFrameStats(); }

// What the first frame of a test sees: just the test camera, at the origin looking down -Z
void setUpCamera(Engine &engine, float fov = 60.0f) {
  engine.setWindowSize(640, 360);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
  camera.fov = fov;
}

// How far (to the middle of a model of this mesh and scale) it is when its level's error shows as `pixels` on the
// screen, worked out from the same numbers the renderer uses
float distanceForPixels(Engine &engine, Entity entity, int level, float pixels) {
  const Mesh &mesh = meshOf(engine, entity);
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  auto &cameras = engine.getSystemManager().getSystem<CameraSystem>();
  const float pixelsPerUnit = 0.5f * static_cast<float>(renderOf(engine).getRenderer().renderSize().y) *
                              cameras.getProjectionMatrix(camera)[1][1];
  const float scale = engine.get<Transform>(entity).scale.x;
  return mesh.lodError(level) * scale * pixelsPerUnit / pixels + mesh.getBoundsRadius() * scale;
}

void placeAt(Engine &engine, GameEntity entity, float distance) {
  engine.get<Transform>(entity.id()).position = glm::vec3(0.0f, 0.0f, -distance);
}

// The picture of a scene and where its model is: whether each pixel is the model (not the background)
struct Mask {
  int width = 0, height = 0;
  std::vector<uint8_t> inside; // 1 where the pixel differs from the corner's color
  int count() const { return static_cast<int>(std::count(inside.begin(), inside.end(), uint8_t(1))); }
};

Mask readMask(const std::string &bmpPath) {
  Mask mask;
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return mask;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (!rgba)
    return mask;
  mask.width = rgba->w;
  mask.height = rgba->h;
  auto pixelAt = [&](int x, int y) { return static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch + x * 4; };
  const uint8_t *corner = pixelAt(0, 0);
  for (int y = 0; y < rgba->h; ++y)
    for (int x = 0; x < rgba->w; ++x) {
      const uint8_t *p = pixelAt(x, y);
      const int delta =
          std::abs(int(p[0]) - corner[0]) + std::abs(int(p[1]) - corner[1]) + std::abs(int(p[2]) - corner[2]);
      mask.inside.push_back(delta > 24 ? 1 : 0);
    }
  SDL_DestroySurface(rgba);
  return mask;
}

// Background pixels with the model to their left and right on the same row: the holes of the silhouette, where a crack
// between parts would show (the gaps between a knight's legs are in both pictures)
int holes(const Mask &mask) {
  int total = 0;
  for (int y = 0; y < mask.height; ++y) {
    int first = -1, last = -1;
    for (int x = 0; x < mask.width; ++x)
      if (mask.inside[static_cast<size_t>(y) * mask.width + x]) {
        if (first < 0)
          first = x;
        last = x;
      }
    for (int x = first + 1; first >= 0 && x < last; ++x)
      if (!mask.inside[static_cast<size_t>(y) * mask.width + x])
        ++total;
  }
  return total;
}

// Overlap of two silhouettes: pixels in both over pixels in either
float overlap(const Mask &a, const Mask &b) {
  int both = 0, either = 0;
  for (size_t i = 0; i < a.inside.size() && i < b.inside.size(); ++i) {
    both += a.inside[i] && b.inside[i];
    either += a.inside[i] || b.inside[i];
  }
  return either ? static_cast<float>(both) / either : 0.0f;
}

void shootMask(testing::Steps &steps, Engine &engine, const std::string &path, const std::shared_ptr<Mask> &mask) {
  steps.step(3, [&engine, path]() { engine.captureScreenshot(path, 0.0f, false); });
  steps.step(2, [path, mask]() { *mask = readMask(path); });
}

// A scene with just the models: no sun, no ambient occlusion, no shadows, so the one lit pass is what the counts show
void plainScene(Engine &engine) {
  setUpCamera(engine);
  engine.graphics().setSsao(false);
  engine.graphics().setSsr(false);
  engine.setToggle(Toggle::Shadows, false);
}
} // namespace

TEST_CASE(lod_levels_exist_shrink_and_keep_their_parts) {
  const MeshData knight = Mesh::parse(EngineConfig::resolveAsset(kKnight));
  CHECK(knight.loaded);
  CHECK(knight.lods.size() >= 2);
  const uint32_t base = knight.lods.empty() ? 0 : knight.lods.front().range.start;
  CHECK_EQ(knight.indices.size(), size_t(knight.lods.back().range.start + knight.lods.back().range.count));
  CHECK(base > 0);

  // Level 0 is what it always was: the submeshes cover exactly the first `base` indices
  uint32_t covered = 0;
  for (const Submesh &part : knight.submeshes) {
    covered += part.indexCount;
    CHECK(part.indexStart + part.indexCount <= base);
  }
  CHECK_EQ(covered, base);

  uint32_t previousTriangles = base / 3;
  float previousError = 0.0f;
  uint32_t nextStart = base;
  for (const MeshLod &lod : knight.lods) {
    CHECK(lod.triangles < previousTriangles);          // each level has fewer triangles...
    CHECK(lod.triangles <= previousTriangles * 3 / 4); // ...by a worthwhile share
    CHECK(lod.error > previousError);                  // ...and strays further
    CHECK_EQ(lod.range.start, nextStart);              // the levels follow one another
    CHECK_EQ(lod.range.count, lod.triangles * 3);
    CHECK_EQ(lod.parts.size(), knight.submeshes.size());
    uint32_t sum = 0;
    for (size_t i = 0; i < lod.parts.size(); ++i) {
      sum += lod.parts[i].count;
      CHECK(lod.parts[i].start >= lod.range.start &&
            lod.parts[i].start + lod.parts[i].count <= lod.range.start + lod.range.count);
      CHECK(lod.parts[i].count <= knight.submeshes[i].indexCount); // a part only loses triangles
      // Its triangles use only vertices the part itself had, so its material and shader still fit it
      std::set<uint32_t> own(knight.indices.begin() + knight.submeshes[i].indexStart,
                             knight.indices.begin() + knight.submeshes[i].indexStart + knight.submeshes[i].indexCount);
      for (uint32_t k = 0; k < lod.parts[i].count; ++k)
        if (!own.count(knight.indices[lod.parts[i].start + k])) {
          CHECK(false);
          break;
        }
    }
    CHECK_EQ(sum, lod.range.count);
    previousTriangles = lod.triangles;
    previousError = lod.error;
    nextStart = lod.range.start + lod.range.count;
  }

  // The parts of a level are laid out in the order of the parts of level 0, so ranges of one material still merge
  std::vector<uint32_t> order(knight.submeshes.size());
  for (uint32_t i = 0; i < order.size(); ++i)
    order[i] = i;
  std::sort(order.begin(), order.end(),
            [&](uint32_t a, uint32_t b) { return knight.submeshes[a].indexStart < knight.submeshes[b].indexStart; });
  for (const MeshLod &lod : knight.lods)
    for (size_t i = 1; i < order.size(); ++i)
      CHECK_EQ(lod.parts[order[i]].start, lod.parts[order[i - 1]].start + lod.parts[order[i - 1]].count);

  // Only the original triangles are geometry to hit (picking, physics, navigation)
  CHECK(knight.collisionIndices.size() <= base);
}

TEST_CASE(lod_small_meshes_get_none_and_big_ones_get_three) {
  CHECK(Mesh::parse(EngineConfig::resolveAsset("models/box/box.obj")).lods.empty());
  CHECK(Mesh::parse(EngineConfig::resolveAsset("models/tentacle/tentacle.glb")).lods.empty()); // 342 triangles
  const MeshData sphere = Mesh::parse(EngineConfig::resolveAsset(kSphere));
  CHECK_EQ(int(sphere.lods.size()), Mesh::kMaxLodLevels);
  CHECK_EQ(int(sphere.lods[0].triangles), 1984); // about half of 3968 each time
}

// A bumpy sheet of 64 x 64 squares in two parts that meet along x = 0: the seam is an open edge of each, so a level
// must leave it where it is in both, or a crack opens between the parts
TEST_CASE(lod_parts_that_touch_keep_the_same_seam_vertices) {
  const std::string file = testing::tempDir("lod_seam") + "/sheet.obj";
  {
    std::ofstream out(file);
    constexpr int n = 64;
    for (int z = 0; z <= n; ++z)
      for (int x = 0; x <= n; ++x)
        out << "v " << (x - n / 2) * 0.1f << " " << 0.15f * std::sin(x * 0.4f) * std::cos(z * 0.3f) << " "
            << (z - n / 2) * 0.1f << "\n";
    auto index = [&](int x, int z) { return z * (n + 1) + x + 1; };
    for (int part = 0; part < 2; ++part) {
      out << "o " << (part ? "Right" : "Left") << "\n";
      for (int z = 0; z < n; ++z)
        for (int x = part * n / 2; x < (part + 1) * n / 2; ++x) {
          out << "f " << index(x, z) << " " << index(x, z + 1) << " " << index(x + 1, z + 1) << "\n";
          out << "f " << index(x, z) << " " << index(x + 1, z + 1) << " " << index(x + 1, z) << "\n";
        }
    }
  }
  const MeshData sheet = Mesh::parse(file);
  CHECK(sheet.loaded);
  CHECK_EQ(int(sheet.submeshes.size()), 2);
  CHECK(sheet.lods.size() >= 2);
  // The seam's vertices (by position) that each part's triangles use, per level
  auto seam = [&](IndexRange range) {
    std::set<std::tuple<float, float>> positions;
    for (uint32_t i = 0; i < range.count; ++i) {
      const glm::vec3 &p = sheet.vertices[sheet.indices[range.start + i]].position;
      if (std::abs(p.x) < 1e-5f)
        positions.insert({p.y, p.z});
    }
    return positions;
  };
  const auto left0 = seam({sheet.submeshes[0].indexStart, sheet.submeshes[0].indexCount});
  CHECK_EQ(int(left0.size()), 65);
  for (const MeshLod &lod : sheet.lods) {
    CHECK(lod.parts[0].count < sheet.submeshes[0].indexCount); // the interior did get simpler
    const auto left = seam(lod.parts[0]), right = seam(lod.parts[1]);
    CHECK(left == left0);
    CHECK(right == left0);
  }
}

TEST_CASE(lod_the_mesh_cache_keeps_the_levels) {
  // The sphere's OBJ is cached the first time it is read; whatever the order the tests ran in, the second read is
  // from the cache and has the same levels
  const MeshData first = Mesh::parse(EngineConfig::resolveAsset(kSphere));
  const MeshData second = Mesh::parse(EngineConfig::resolveAsset(kSphere));
  CHECK(second.fromCache);
  CHECK(!second.lods.empty());
  CHECK_EQ(second.lods.size(), first.lods.size());
  CHECK_EQ(second.indices.size(), first.indices.size());
  CHECK(second.indices == first.indices);
  for (size_t i = 0; i < first.lods.size() && i < second.lods.size(); ++i) {
    CHECK_EQ(second.lods[i].triangles, first.lods[i].triangles);
    CHECK_EQ(second.lods[i].error, first.lods[i].error);
    CHECK_EQ(second.lods[i].range.start, first.lods[i].range.start);
    CHECK_EQ(second.lods[i].range.count, first.lods[i].range.count);
    CHECK_EQ(second.lods[i].parts.size(), first.lods[i].parts.size());
  }
}

TEST_CASE(lod_a_near_model_draws_full_detail_and_a_far_one_a_coarser_level) {
  auto sphere = std::make_shared<GameEntity>();
  steps.step(0, [&engine, sphere]() {
    plainScene(engine);
    *sphere = engine.create("Sphere", Desc(kSphere).at(0, 0, -3));
  });
  steps.step(3, [&engine, sphere]() {
    const Mesh &mesh = meshOf(engine, sphere->id());
    CHECK_EQ(mesh.lodCount(), 4);
    CHECK_EQ(engine.get<Model>(sphere->id()).lodLevel, 0);
    CHECK_EQ(statsOf(engine).triangles, int(mesh.lodTriangles(0)));
    placeAt(engine, *sphere, 60.0f);
  });
  steps.step(3, [&engine, sphere]() {
    const Mesh &mesh = meshOf(engine, sphere->id());
    const int level = engine.get<Model>(sphere->id()).lodLevel;
    CHECK_EQ(level, mesh.lodCount() - 1);
    CHECK_EQ(statsOf(engine).triangles, int(mesh.lodTriangles(level)));
    CHECK(statsOf(engine).triangles < int(mesh.lodTriangles(0)) / 4);
    // Opting out puts it back at full detail
    engine.get<Model>(sphere->id()).lod = false;
  });
  steps.step(3, [&engine, sphere]() {
    CHECK_EQ(engine.get<Model>(sphere->id()).lodLevel, 0);
    CHECK_EQ(statsOf(engine).triangles, int(meshOf(engine, sphere->id()).lodTriangles(0)));
  });
}

TEST_CASE(lod_each_level_is_chosen_where_its_error_is_under_a_pixel) {
  auto sphere = std::make_shared<GameEntity>();
  steps.step(0, [&engine, sphere]() {
    plainScene(engine);
    *sphere = engine.create("Sphere", Desc(kSphere).at(0, 0, -3));
  });
  // Level L is chosen in the stretch where level L's error is under a pixel and level L + 1's is not
  for (int level = 0; level < 3; ++level) {
    steps.step(2, [&engine, sphere, level]() {
      const float distance = distanceForPixels(engine, sphere->id(), level + 1, 1.5f);
      placeAt(engine, *sphere, distance);
      engine.get<Model>(sphere->id()).lodLevel = 0;
    });
    steps.step(2, [&engine, sphere, level]() {
      // Level + 1 shows as 1.5 pixels here, so it is too coarse; level is finer (smaller error) and fits
      CHECK_EQ(engine.get<Model>(sphere->id()).lodLevel, level);
    });
  }
  // A bias of 2 doubles the pixel: the level whose error shows as 1.5 pixels is fine then
  steps.step(0, [&engine, sphere]() {
    engine.graphics().setLodBias(2.0f);
    CHECK_NEAR(engine.graphics().lodBias(), 2.0f, 1e-6f);
    placeAt(engine, *sphere, distanceForPixels(engine, sphere->id(), 1, 1.5f));
    engine.get<Model>(sphere->id()).lodLevel = 0;
  });
  steps.step(2, [&engine, sphere]() { CHECK(engine.get<Model>(sphere->id()).lodLevel >= 1); });
  steps.step(0, [&engine, sphere]() {
    engine.graphics().setLodBias(0.0f); // off
    engine.get<Model>(sphere->id()).lodLevel = 3;
  });
  steps.step(2, [&engine, sphere]() { CHECK_EQ(engine.get<Model>(sphere->id()).lodLevel, 0); });
  steps.step(0, [&engine]() {
    engine.graphics().setLodBias(99.0f);
    CHECK_NEAR(engine.graphics().lodBias(), RenderSystem::kMaxLodBias, 1e-6f); // clamped
    engine.graphics().setLodBias(-1.0f);
    CHECK_NEAR(engine.graphics().lodBias(), 0.0f, 1e-6f);
  });
}

TEST_CASE(lod_a_model_at_a_boundary_does_not_flicker) {
  auto near = std::make_shared<GameEntity>(), far = std::make_shared<GameEntity>();
  steps.step(0, [&engine, near, far]() {
    plainScene(engine);
    *near = engine.create("Near", Desc(kSphere).at(-1, 0, -3));
    *far = engine.create("Far", Desc(kSphere).at(1, 0, -3));
  });
  // 0.9 pixels of level 1's error: just under the pixel, but not under 0.8 of it. The one that came from full detail
  // stays at full detail, the one that came from far away stays at level 1.
  steps.step(2, [&engine, near, far]() {
    placeAt(engine, *far, 60.0f);
    engine.get<Transform>(far->id()).position.x = 1.0f;
  });
  steps.step(2, [&engine, near, far]() {
    const float distance = distanceForPixels(engine, near->id(), 1, 0.9f);
    placeAt(engine, *near, distance);
    placeAt(engine, *far, distance);
    engine.get<Transform>(near->id()).position.x = -1.0f;
    engine.get<Transform>(far->id()).position.x = 1.0f;
    CHECK_EQ(engine.get<Model>(near->id()).lodLevel, 0);
    CHECK_EQ(engine.get<Model>(far->id()).lodLevel, 3);
  });
  steps.step(3, [&engine, near, far]() {
    CHECK_EQ(engine.get<Model>(near->id()).lodLevel, 0);
    CHECK_EQ(engine.get<Model>(far->id()).lodLevel, 1);
  });
  steps.step(5, [&engine, near, far]() {
    CHECK_EQ(engine.get<Model>(near->id()).lodLevel, 0);
    CHECK_EQ(engine.get<Model>(far->id()).lodLevel, 1);
  });
}

TEST_CASE(lod_entities_at_one_level_share_a_draw_and_levels_make_draws) {
  auto spheres = std::make_shared<std::vector<GameEntity>>();
  auto baseline = std::make_shared<int>(0);
  steps.step(0, [&engine, spheres]() {
    plainScene(engine);
    spheres->push_back(engine.create("A", Desc(kSphere).at(-1, 0, -60)));
  });
  steps.step(3, [&engine, baseline]() { *baseline = statsOf(engine).drawCalls; });
  steps.step(0, [&engine, spheres]() {
    for (int i = 1; i < 8; ++i)
      spheres->push_back(engine.create("S" + std::to_string(i), Desc(kSphere).at(-1.0f + i * 0.3f, 0, -60)));
  });
  steps.step(3, [&engine, baseline]() {
    CHECK_EQ(statsOf(engine).drawCalls, *baseline); // eight far spheres at one level: still one instanced draw
  });
  steps.step(0, [&engine, spheres]() { placeAt(engine, (*spheres)[0], 3.0f); }); // one comes close: its own level
  steps.step(3, [&engine, baseline, spheres]() {
    CHECK_EQ(statsOf(engine).drawCalls, *baseline + 1);
    CHECK_EQ(engine.get<Model>((*spheres)[0].id()).lodLevel, 0);
    const Mesh &mesh = meshOf(engine, (*spheres)[0].id());
    CHECK_EQ(statsOf(engine).triangles, int(mesh.lodTriangles(0) + 7 * mesh.lodTriangles(mesh.lodCount() - 1)));
  });
}

TEST_CASE(lod_the_suns_shadow_pass_uses_the_level_the_model_is_drawn_at) {
  auto sphere = std::make_shared<GameEntity>();
  auto atFull = std::make_shared<int>(0);
  steps.step(0, [&engine, sphere]() {
    setUpCamera(engine);
    engine.graphics().setSsao(false);
    engine.graphics().setSsr(false);
    engine.entities()
        .create("Sun")
        .withTransform(glm::vec3(0.0f), glm::vec3(0.0f))
        .withLight(Light::directional(glm::vec3(0.0f, -1.0f, -0.5f)))
        .build();
    *sphere = engine.create("Sphere", Desc(kSphere).at(0, 0, -60));
  });
  steps.step(2, [&engine]() { renderOf(engine).resetCaches(); }); // nothing moves: they would not be drawn again
  steps.step(1, [&engine, sphere, atFull]() {
    // Far away: coarse in the lit pass and in the cascades alike
    const Mesh &mesh = meshOf(engine, sphere->id());
    const int level = engine.get<Model>(sphere->id()).lodLevel;
    CHECK(level >= 1);
    const int shadows = renderOf(engine).getShadowTriangles();
    CHECK(shadows > 0);
    CHECK_EQ(shadows % int(mesh.lodTriangles(level)), 0);
    *atFull = shadows / int(mesh.lodTriangles(level)); // the cascades that drew it
    CHECK_EQ(statsOf(engine).triangles, shadows + int(mesh.lodTriangles(level)));
    engine.get<Model>(sphere->id()).lod = false;
  });
  steps.step(2, [&engine]() { renderOf(engine).resetCaches(); });
  steps.step(1, [&engine, sphere, atFull]() {
    const Mesh &mesh = meshOf(engine, sphere->id());
    CHECK_EQ(renderOf(engine).getShadowTriangles(), *atFull * int(mesh.lodTriangles(0)));
  });
}

TEST_CASE(lod_no_cracks_open_between_the_parts_of_a_far_model) {
  const std::string dir = testing::tempDir("lod_cracks");
  auto full = std::make_shared<Mask>(), coarse = std::make_shared<Mask>();
  auto knight = std::make_shared<GameEntity>();
  steps.step(0, [&engine, knight]() {
    plainScene(engine);
    engine.graphics().setSkyColor(glm::vec3(0.0f, 0.0f, 0.0f));
    engine.graphics().setLodBias(0.0f);
    *knight = engine.create("Knight", Desc(kKnight).at(0, -1.0f, -14.0f));
  });
  shootMask(steps, engine, dir + "/full.bmp", full);
  steps.step(0, [&engine, knight]() {
    engine.graphics().setLodBias(RenderSystem::kMaxLodBias); // the coarsest level that fits within 8 pixels
    engine.get<Transform>(knight->id()).position.z = -14.0f;
  });
  shootMask(steps, engine, dir + "/coarse.bmp", coarse);
  steps.step(0, [&engine, knight, full, coarse]() {
    const Model &model = engine.get<Model>(knight->id());
    CHECK(model.lodLevel >= 2);
    CHECK(full->count() > 1000);
    CHECK(coarse->count() > 1000);
    printf("[lod] cracks: level %d, silhouette %d vs %d pixels, holes %d vs %d, overlap %.3f\n", model.lodLevel,
           coarse->count(), full->count(), holes(*coarse), holes(*full), overlap(*coarse, *full));
    // Holes in the silhouette, as many as at full detail give or take a stray pixel here and there
    CHECK(holes(*coarse) <= holes(*full) + full->count() / 100);
    // And the same shape
    CHECK(overlap(*coarse, *full) > 0.93f);
  });
}

TEST_CASE(lod_a_far_skinned_model_keeps_its_pose) {
  const std::string dir = testing::tempDir("lod_pose");
  auto walkFull = std::make_shared<Mask>(), walkCoarse = std::make_shared<Mask>(), runCoarse = std::make_shared<Mask>();
  auto knight = std::make_shared<GameEntity>();
  steps.step(0, [&engine, knight]() {
    plainScene(engine);
    engine.graphics().setSkyColor(glm::vec3(0.0f, 0.0f, 0.0f));
    engine.graphics().setLodBias(0.0f);
    *knight = engine.create("Knight", Desc(kKnight).at(0, -1.0f, -14.0f));
    engine.entity(knight->id()).play("Walking_A", 0.0f);
    Animator &animator = engine.get<Animator>(knight->id());
    animator.time = 0.3f;
    animator.speed = 0.0f;
    animator.playing = false;
  });
  shootMask(steps, engine, dir + "/walkFull.bmp", walkFull);
  steps.step(0, [&engine]() { engine.graphics().setLodBias(RenderSystem::kMaxLodBias); });
  shootMask(steps, engine, dir + "/walkCoarse.bmp", walkCoarse);
  steps.step(0, [&engine, knight]() {
    engine.entity(knight->id()).play("1H_Melee_Attack_Chop", 0.0f);
    Animator &animator = engine.get<Animator>(knight->id());
    animator.time = 0.5f;
    animator.speed = 0.0f;
    animator.playing = false;
  });
  shootMask(steps, engine, dir + "/runCoarse.bmp", runCoarse);
  steps.step(0, [&engine, knight, walkFull, walkCoarse, runCoarse]() {
    CHECK(engine.get<Model>(knight->id()).lodLevel >= 2);
    const float same = overlap(*walkCoarse, *walkFull), other = overlap(*runCoarse, *walkFull);
    printf("[lod] pose: coarse vs full overlap %.3f, another pose %.3f\n", same, other);
    CHECK(same > 0.9f);          // the coarse level follows the pose it is in
    CHECK(other < same - 0.02f); // and it is the pose that makes the difference, not the level
  });
}

TEST_CASE(lod_the_switch_is_saved_in_scenes_only_when_off) {
  const std::string file = testing::tempDir("lod_scene") + "/lod_scene.json";
  engine.create("Kept", Desc(kSphere).at(0, 0, -3));
  GameEntity off = engine.create("Off", Desc(kSphere).at(2, 0, -3));
  engine.get<Model>(off.id()).lod = false;
  CHECK(testing::saveWholeScene(engine, file));

  std::ifstream in(file);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  size_t count = 0;
  for (size_t at = text.find("\"lod\""); at != std::string::npos; at = text.find("\"lod\"", at + 1))
    ++count;
  CHECK_EQ(int(count), 1);

  engine.get<Model>(off.id()).lod = true;
  engine.loadScene(file);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    CHECK(engine.get<Model>(engine.find("Kept").id()).lod);
    CHECK(!engine.get<Model>(engine.find("Off").id()).lod);
  });
}

TEST_CASE(lod_bias_is_a_player_setting) {
  CHECK_NEAR(engine.graphics().lodBias(), 1.0f, 1e-6f);
  CHECK(engine.settings().set("lodBias", 2.5));
  CHECK_NEAR(engine.graphics().lodBias(), 2.5f, 1e-6f);
  CHECK_EQ(engine.settings().label("lodBias"), std::string("2.50"));
  CHECK(engine.settings().set("lodBias", 0.0));
  CHECK_EQ(engine.settings().label("lodBias"), std::string("Off"));
  CHECK_NEAR(engine.graphics().lodBias(), 0.0f, 1e-6f);
  engine.settings().reset("lodBias");
  CHECK_NEAR(engine.graphics().lodBias(), 1.0f, 1e-6f);
}
