// What a scene needs is made ready before it is shown, so an area that streams in does not stop the game: the textures
// of its materials and its lightmaps are read on worker threads, and the collision shapes of its models built there.

#include "components/lightmap.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "rendering/lightmaps.h"
#include "rendering/resources/material.h"
#include "systems/physicsSystem.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSerializer.h"
#include "testing.h"
#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>

namespace {
const char *const kOrm = "../tests/fixtures/pbr/orm.png";
using Json = nlohmann::json;

ResourceSystem &resourcesOf(Engine &engine) { return engine.getSystemManager().getSystem<ResourceSystem>(); }
PhysicsSystem &physicsOf(Engine &engine) { return engine.getSystemManager().getSystem<PhysicsSystem>(); }
Lightmaps &mapsOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>().lightmaps(); }

template <typename Condition> bool waitFor(Condition condition) {
  for (int i = 0; i < 2000 && !condition(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return condition();
}

std::string writeFile(const std::string &path, const std::string &text) {
  std::ofstream(path) << text;
  return path;
}

Json part(const char *key, const Json &value) { return Json::array({{{"part", 0}, {key, value}}}); }

Json thing(const char *name, const Json &position, const Json &scale, const char *shape, const char *type = "static") {
  return {{"name", name},
          {"components",
           {{"Transform", {{"position", position}, {"scale", scale}}},
            {"Model", {{"path", "../assets/models/box/box.obj"}}},
            {"RigidBody", {{"type", type}, {"shape", shape}}}}}};
}

std::string writeScene(const std::string &path, const Json &entities) {
  return writeFile(path, Json({{"format", "modular-engine-scene"}, {"version", 4}, {"entities", entities}}).dump());
}

// A lightmap of nothing, whose texels say which layer of which file they are
LightmapData numbered(int pageSize, int pages, uint16_t first) {
  LightmapData data;
  data.pageSize = pageSize;
  data.pages = pages;
  data.layersPerPage = 2;
  for (int layer = 0; layer < pages * 2; ++layer)
    data.texels.insert(data.texels.end(), data.layerTexels(), static_cast<uint16_t>(first + layer));
  return data;
}

// The first texel and the last of the page in each layer of the array
std::vector<std::pair<uint16_t, uint16_t>> cornersOf(GLuint texture, int pageSize) {
  GLint size = 0, layers = 0, previous = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous);
  glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
  glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_WIDTH, &size);
  glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_DEPTH, &layers);
  std::vector<uint16_t> texels(static_cast<size_t>(size) * size * layers * 4);
  glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA, GL_HALF_FLOAT, texels.data());
  glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(previous));
  std::vector<std::pair<uint16_t, uint16_t>> corners;
  for (int layer = 0; layer < layers; ++layer) {
    const size_t start = static_cast<size_t>(size) * size * layer;
    corners.push_back({texels[start * 4], texels[(start + static_cast<size_t>(pageSize - 1) * (size + 1)) * 4 + 3]});
  }
  return corners;
}
} // namespace

TEST_CASE(textures_read_ahead_are_what_loading_them_gives) {
  ResourceSystem &resources = resourcesOf(engine);
  const std::string path = EngineConfig::resolveAsset(kOrm);
  const size_t before = resources.getTextureCount();
  resources.preloadTextures({{path, TextureKind::Data}, {path, TextureKind::Data}});
  CHECK_EQ(resources.preloadedTextureCount(), size_t(1)); // asked for twice, read once
  CHECK(waitFor([&] { return !resources.isTexturePending(path); }));
  CHECK_EQ(resources.getTextureCount(), before); // not a texture until something loads it
  const GLuint texture = resources.loadTexture(path, TextureKind::Data);
  CHECK(texture != 0);
  CHECK_EQ(resources.preloadedTextureCount(), size_t(0));
  CHECK_EQ(resources.loadTexture(path, TextureKind::Data), texture);
  resources.preloadTextures({{path, TextureKind::Data}}); // loaded: nothing to do
  CHECK_EQ(resources.preloadedTextureCount(), size_t(0));

  // Read as one kind and loaded as another: the one it is loaded as counts
  const std::string dir = testing::tempDir("textures_ahead");
  const std::string copy = dir + "/copy.png";
  std::filesystem::copy_file(path, copy, std::filesystem::copy_options::overwrite_existing);
  resources.preloadTextures({{copy, TextureKind::Color}});
  CHECK(resources.loadTexture(copy, TextureKind::Data) != 0);
  CHECK_EQ(resources.preloadedTextureCount(), size_t(0));

  // A missing file: as without reading ahead (magenta for a color, none for a normal map)
  resources.preloadTextures({{dir + "/none.png", TextureKind::Color}, {dir + "/flat.png", TextureKind::Normal}});
  CHECK(resources.loadTexture(dir + "/none.png", TextureKind::Color) != 0);
  CHECK_EQ(resources.loadTexture(dir + "/flat.png", TextureKind::Normal), GLuint(0));

  // Dropped while they are read, and asked for again
  std::vector<ResourceSystem::TextureRequest> many;
  for (int i = 0; i < 40; ++i) {
    many.push_back({dir + "/" + std::to_string(i) + ".png", TextureKind::Data});
    std::filesystem::copy_file(path, many.back().path, std::filesystem::copy_options::overwrite_existing);
  }
  resources.preloadTextures(many);
  resources.dropPreloadedTextures();
  CHECK_EQ(resources.preloadedTextureCount(), size_t(0));
  resources.preloadTextures(many);
  for (const auto &each : many)
    CHECK(resources.loadTexture(each.path, each.kind) != 0);
}

TEST_CASE(scene_needs_are_found_in_its_file) {
  const std::string dir = testing::tempDir("scene_needs");
  const std::string material = writeFile(
      dir + "/a.mat.json", Json({{"format", "modular-engine-material"},
                                 {"textures", {{"diffuse", "one.png"}, {"normal", "two.png"}, {"height", 3}}}}).dump());
  Json a = thing("A", {0, 0, 0}, {1, 2, 1}, "mesh"), b = thing("B", {0, 0, 0}, {1, 1, 1}, "mesh", "dynamic");
  a["components"]["Model"]["parts"] = part("material", material);
  b["components"]["Model"]["parts"] = part("textures", {{"occlusion", "three.png"}, {"diffuse", ""}});
  Json c = a, broken = thing("Broken", {0, 0, 0}, "big", "mesh");
  c["components"]["RigidBody"]["shape"] = "box";
  const Json map = {{"name", "Map"}, {"components", {{"Lightmap", {{"bakedPath", "lighting/x.lightmap"}}}}}};
  const auto needs = SceneSerializer::needsOf({{"entities", {a, b, c, broken, map, 5}}});
  CHECK_EQ(needs.models.size(), size_t(1));
  CHECK_EQ(needs.materials.size(), size_t(1));
  if (needs.materials.size() == 1) {
    CHECK_EQ(needs.materials[0].second.size(), size_t(2)); // the height is not a path
    CHECK_EQ(needs.materials[0].second[0].first, EngineConfig::resolveAsset("one.png"));
    CHECK(needs.materials[0].second[1].second == TextureKind::Normal);
  }
  CHECK_EQ(needs.textures.size(), size_t(1));
  CHECK_EQ(needs.shapes.size(), size_t(2));
  if (needs.shapes.size() == 2) {
    CHECK(needs.shapes[0].shape == BodyShape::Mesh);
    CHECK_NEAR(needs.shapes[0].scale, glm::vec3(1, 2, 1), 1e-6f);
    CHECK(needs.shapes[1].shape == BodyShape::ConvexHull); // what falls is always convex
  }
  CHECK_EQ(needs.lightmaps.size(), size_t(1));
  CHECK(SceneSerializer::needsOf(Json::array()).models.empty());
}

TEST_CASE(scene_collision_shapes_are_built_before_its_bodies) {
  const std::string dir = testing::tempDir("scene_shapes");
  const std::string scene = writeScene(
      dir + "/scene.json", {thing("Floor", {0, -0.5, 0}, {20, 1, 20}, "mesh"), thing("Block", {5, 1, 0}, {1, 2, 1}, "convexHull"),
                            thing("Same", {-5, 1, 0}, {1, 2, 1}, "convexHull"), thing("Mirrored", {0, 1, 8}, {-1, 2, 1}, "mesh"),
                            thing("Falls", {0, 3, 0}, {1, 1, 1}, "mesh", "dynamic")});
  auto built = std::make_shared<size_t>(0);
  steps.step(0, [&engine, scene, built] {
    *built = physicsOf(engine).shapeBuildCount();
    engine.loadScene(scene);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(2, [&engine, built] {
    CHECK_EQ(physicsOf(engine).shapeBuildCount(), *built); // none when the bodies were made
    CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(4)); // Block and Same have one
    CHECK_EQ(engine.physics().getBodyCount(), size_t(5));
    for (float x : {5.0f, -5.0f}) {
      const auto hit = engine.physics().raycast(glm::vec3(x, 9, 0), glm::vec3(0, -1, 0), 20.0f);
      CHECK(hit.has_value());
      if (hit)
        CHECK_NEAR(hit->point.y, engine.find(x > 0 ? "Block" : "Same").position().y + 1.0f, 0.05f);
    }
  });
  steps.seconds(2.0f, [&engine, built] {
    CHECK_NEAR(engine.find("Falls").position().y, 0.5f, 0.1f); // on the floor, not through it
    engine.get<Transform>(engine.find("Block").id()).scale = glm::vec3(1, 3, 1); // one nobody prepared
  });
  steps.step(2, [&engine, built] {
    CHECK_EQ(physicsOf(engine).shapeBuildCount(), *built + 1);
    CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(5));
    for (const char *name : {"Block", "Same", "Mirrored"})
      engine.destroyEntity(engine.find(name).id());
  });
  steps.step(200, [&engine] { CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(2)); }); // those in use
}

TEST_CASE(lightmaps_read_ahead_and_the_layers_they_leave) {
  const std::string dir = testing::tempDir("lightmaps_ahead");
  Lightmaps &maps = mapsOf(engine);
  const auto update = [&engine, &maps] {
    maps.update(engine.getComponentManager(), resourcesOf(engine));
  };
  const auto add = [&engine](const char *name, const std::string &file) {
    const Entity entity = engine.entities().create(name).withComponent<Lightmap>().build();
    engine.get<Lightmap>(entity).bakedPath = file;
    return entity;
  };
  const std::string a = dir + "/a.lightmap", b = dir + "/b.lightmap", big = dir + "/big.lightmap", bad = dir + "/bad.lightmap";
  CHECK(writeLightmapFile(a, numbered(16, 2, 1000)));
  CHECK(writeLightmapFile(b, numbered(16, 1, 2000)));
  CHECK(writeLightmapFile(big, numbered(32, 1, 3000)));
  writeFile(bad, "not a lightmap");
  using Corners = std::vector<std::pair<uint16_t, uint16_t>>;

  // Not read ahead: read and sent at once
  const Entity first = add("A", a);
  update();
  CHECK_EQ(maps.layerCount(), 4);
  CHECK(cornersOf(maps.texture(), 16) == Corners({{1000, 1000}, {1001, 1001}, {1002, 1002}, {1003, 1003}}));

  // Read ahead, a few rows a frame; what is there stays as the array grows
  maps.preload(b);
  int pumps = 0;
  CHECK(waitFor([&] {
    maps.pumpPreloads(16 * 8 * 4); // four rows
    ++pumps;
    return !maps.isPreloading(b);
  }));
  CHECK(pumps >= 9); // one to make room, eight for the 32 rows
  const Entity second = add("B", b);
  update();
  CHECK_EQ(maps.preloadCount(), size_t(0));
  CHECK_EQ(maps.layerCount(), 6);
  CHECK(cornersOf(maps.texture(), 16) ==
        Corners({{1000, 1000}, {1001, 1001}, {1002, 1002}, {1003, 1003}, {2000, 2000}, {2001, 2001}}));

  // One goes: its layers wait for the next, which here has bigger pages, so the array grows sideways with B in it
  engine.destroyEntity(first);
  update();
  CHECK_EQ(maps.layerCount(), 6);
  maps.preload(big);
  const Entity third = add("Big", big); // before it is ready: what is left is done at once
  update();
  CHECK_EQ(maps.layerCount(), 6);
  Corners now = cornersOf(maps.texture(), 16);
  CHECK(now[0].first == 3000 && now[1].first == 3001);
  CHECK(now[4] == std::make_pair(uint16_t(2000), uint16_t(2000)) && now[5].second == 2001);
  now = cornersOf(maps.texture(), 32);
  CHECK(now[0].second == 3000 && now[1].second == 3001);

  // Dropped, or broken: nothing is left behind
  maps.preload(a);
  CHECK(waitFor([&] {
    maps.pumpPreloads(64);
    return !maps.isPreloading(a);
  }));
  maps.dropPreloads();
  maps.preload(bad);
  CHECK(waitFor([&] {
    maps.pumpPreloads(64);
    return !maps.isPreloading(bad);
  }));
  const Entity broken = add("Bad", bad);
  update();
  CHECK_EQ(maps.preloadCount(), size_t(0));
  CHECK(maps.data(broken) == nullptr);
  CHECK_EQ(maps.layerCount(), 10); // A's four did not fit in the two free between Big and B
  maps.preload(a); // where the dropped one was
  add("A again", a);
  update();
  CHECK_EQ(maps.layerCount(), 10);
  now = cornersOf(maps.texture(), 16);
  CHECK(now[6].first == 1000 && now[9].second == 1003 && now[4].first == 2000);
  for (Entity entity : {second, third, broken, engine.findEntity("A again")})
    engine.destroyEntity(entity);
  update();
  CHECK_EQ(maps.layerCount(), 0);
  CHECK(maps.empty());
}

// What was read for a scene that never came (File > New, or a newer loadScene) does not stay
TEST_CASE(scene_replaced_while_it_is_read_leaves_nothing_behind) {
  const std::string dir = testing::tempDir("scene_replaced");
  const std::string map = dir + "/a.lightmap", texture = dir + "/a.png";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kOrm), texture, std::filesystem::copy_options::overwrite_existing);
  CHECK(writeLightmapFile(map, numbered(16, 2, 1000)));
  const auto prepare = [&engine, map, texture] { // as a pending scene does, some frames before it is applied
    resourcesOf(engine).preloadTextures({{texture, TextureKind::Data}});
    mapsOf(engine).preload(map);
    CHECK(waitFor([&engine, map] {
      mapsOf(engine).pumpPreloads(SIZE_MAX);
      return !mapsOf(engine).isPreloading(map);
    }));
    CHECK_EQ(mapsOf(engine).layerCount(), 4);
  };
  const auto nothingLeft = [&engine] {
    CHECK_EQ(resourcesOf(engine).preloadedTextureCount(), size_t(0));
    CHECK_EQ(mapsOf(engine).preloadCount(), size_t(0));
    CHECK_EQ(mapsOf(engine).layerCount(), 0);
  };
  const std::string scene = writeScene(dir + "/scene.json", Json::array({thing("Floor", {0, 0, 0}, {5, 1, 5}, "mesh")}));
  const std::string other = writeScene(dir + "/other.json", Json::array({thing("Other", {0, 0, 0}, {5, 2, 5}, "mesh")}));
  steps.step(0, [&engine, prepare, scene] {
    prepare();
    engine.loadScene(scene);
    engine.newScene();
  });
  steps.step(4, [&engine, nothingLeft, prepare, scene, other] {
    CHECK_EQ(engine.findEntity("Floor"), -1);
    nothingLeft();
    prepare();
    engine.loadScene(scene);
    engine.loadScene(other); // wins
  });
  steps.step(4, [&engine, nothingLeft] {
    CHECK_EQ(engine.findEntity("Floor"), -1);
    CHECK(engine.findEntity("Other") != -1);
    nothingLeft();
  });
}
