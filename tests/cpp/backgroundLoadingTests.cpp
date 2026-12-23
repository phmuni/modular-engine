// What a scene needs is made ready before it is shown, so an area that streams in does not stop the game: the textures
// of its materials and its lightmaps are read on worker threads, and the collision shapes of its models built there.

#include "components/lightmap.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/resources/material.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/lightmaps.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <array>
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
  return writeFile(path, Json({{"format", "keep-scene"}, {"version", 4}, {"entities", entities}}).dump());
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
      dir + "/a.mat.json",
      Json({{"format", "keep-material"}, {"textures", {{"diffuse", "one.png"}, {"normal", "two.png"}, {"height", 3}}}})
          .dump());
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
  const std::string scene =
      writeScene(dir + "/scene.json",
                 {thing("Floor", {0, -0.5, 0}, {20, 1, 20}, "mesh"), thing("Block", {5, 1, 0}, {1, 2, 1}, "convexHull"),
                  thing("Same", {-5, 1, 0}, {1, 2, 1}, "convexHull"), thing("Mirrored", {0, 1, 8}, {-1, 2, 1}, "mesh"),
                  thing("Falls", {0, 3, 0}, {1, 1, 1}, "mesh", "dynamic")});
  auto built = std::make_shared<size_t>(0);
  steps.step(0, [&engine, scene, built] {
    *built = physicsOf(engine).shapeBuildCount();
    engine.loadScene(scene);
  });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(2, [&engine, built] {
    CHECK_EQ(physicsOf(engine).shapeBuildCount(), *built);     // none when the bodies were made
    CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(4)); // Block and Same have one
    CHECK_EQ(engine.getSystemManager().getSystem<PhysicsSystem>().getBodyCount(), size_t(5));
    for (float x : {5.0f, -5.0f}) {
      const auto hit = engine.physics().raycast(glm::vec3(x, 9, 0), glm::vec3(0, -1, 0), 20.0f);
      CHECK(hit.has_value());
      if (hit)
        CHECK_NEAR(hit->point.y, engine.find(x > 0 ? "Block" : "Same").position().y + 1.0f, 0.05f);
    }
  });
  steps.seconds(2.0f, [&engine, built] {
    CHECK_NEAR(engine.find("Falls").position().y, 0.5f, 0.1f);                   // on the floor, not through it
    engine.get<Transform>(engine.find("Block").id()).scale = glm::vec3(1, 3, 1); // one nobody prepared
  });
  steps.step(2, [&engine, built] {
    CHECK_EQ(physicsOf(engine).shapeBuildCount(), *built + 1);
    CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(5));
    for (const char *name : {"Block", "Same", "Mirrored"})
      engine.entity(engine.find(name).id()).destroy();
  });
  steps.step(200, [&engine] { CHECK_EQ(physicsOf(engine).sharedShapeCount(), size_t(2)); }); // those in use
}

TEST_CASE(lightmaps_read_ahead_and_the_layers_they_leave) {
  const std::string dir = testing::tempDir("lightmaps_ahead");
  Lightmaps &maps = mapsOf(engine);
  const auto update = [&engine, &maps] { maps.update(engine.getComponentManager(), resourcesOf(engine)); };
  const auto add = [&engine](const char *name, const std::string &file) {
    const Entity entity = engine.entities().create(name).withComponent<Lightmap>().build();
    engine.get<Lightmap>(entity).bakedPath = file;
    return entity;
  };
  const std::string a = dir + "/a.lightmap", b = dir + "/b.lightmap", big = dir + "/big.lightmap",
                    bad = dir + "/bad.lightmap";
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
  engine.entity(first).destroy();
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
  maps.preload(a);                 // where the dropped one was
  add("A again", a);
  update();
  CHECK_EQ(maps.layerCount(), 10);
  now = cornersOf(maps.texture(), 16);
  CHECK(now[6].first == 1000 && now[9].second == 1003 && now[4].first == 2000);
  for (Entity entity : {second, third, broken, engine.find("A again").id()})
    engine.entity(entity).destroy();
  update();
  CHECK_EQ(maps.layerCount(), 0);
  CHECK(maps.empty());
}

// What was read for a scene that never came (File > New, or a newer loadScene) does not stay
TEST_CASE(scene_replaced_while_it_is_read_leaves_nothing_behind) {
  const std::string dir = testing::tempDir("scene_replaced");
  const std::string map = dir + "/a.lightmap", texture = dir + "/a.png";
  std::filesystem::copy_file(EngineConfig::resolveAsset(kOrm), texture,
                             std::filesystem::copy_options::overwrite_existing);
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
  const std::string scene =
      writeScene(dir + "/scene.json", Json::array({thing("Floor", {0, 0, 0}, {5, 1, 5}, "mesh")}));
  const std::string other =
      writeScene(dir + "/other.json", Json::array({thing("Other", {0, 0, 0}, {5, 2, 5}, "mesh")}));
  steps.step(0, [&engine, prepare, scene] {
    prepare();
    engine.loadScene(scene);
    engine.editing().newScene();
  });
  steps.step(4, [&engine, nothingLeft, prepare, scene, other] {
    CHECK_EQ(engine.find("Floor").id(), -1);
    nothingLeft();
    prepare();
    engine.loadScene(scene);
    engine.loadScene(other); // wins
  });
  steps.step(4, [&engine, nothingLeft] {
    CHECK_EQ(engine.find("Floor").id(), -1);
    CHECK(engine.find("Other").id() != -1);
    nothingLeft();
  });
}

namespace {
// A model file of its own (a triangle), so a test can tell when it is let go
std::string triangle(const std::string &path) {
  return writeFile(path, "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nvt 0 0\nf 1/1/1 2/1/1 3/1/1\n");
}
Json model(const char *name, const std::string &path, const std::string &material) {
  return {
      {"name", name},
      {"components",
       {{"Transform", {{"position", {0, 0, 0}}}}, {"Model", {{"path", path}, {"parts", part("material", material)}}}}}};
}
struct ClosedSceneFiles {
  std::string dir, hub, area, shared, own, ownMaterial, sharedTexture, ownTexture, ownDecal;
};
// A hub and an area: the area has a model, a material, a texture and a decal's texture of its own, and shares the rest
ClosedSceneFiles closedSceneFiles(const std::string &name) {
  ClosedSceneFiles f;
  f.dir = testing::tempDir(name);
  f.shared = triangle(f.dir + "/shared.obj");
  f.own = triangle(f.dir + "/own.obj");
  f.sharedTexture = f.dir + "/shared.png";
  f.ownTexture = f.dir + "/own.png";
  f.ownDecal = f.dir + "/decal.png";
  for (const std::string &file : {f.sharedTexture, f.ownTexture, f.ownDecal})
    std::filesystem::copy_file(EngineConfig::resolveAsset(kOrm), file,
                               std::filesystem::copy_options::overwrite_existing);
  const auto material = [&f](const char *file, const Json &textures) {
    return writeFile(f.dir + file, Json({{"format", "keep-material"}, {"textures", textures}}).dump());
  };
  const std::string sharedMaterial = material("/shared.mat.json", {{"diffuse", f.sharedTexture}});
  f.ownMaterial = material("/own.mat.json", {{"diffuse", f.ownTexture}, {"occlusion", f.sharedTexture}});
  f.hub = writeScene(f.dir + "/hub.json", Json::array({model("Hub", f.shared, sharedMaterial)}));
  const Json decal = {{"name", "Decal"},
                      {"components", {{"Transform", {{"position", {0, 0, 0}}}}, {"Decal", {{"texture", f.ownDecal}}}}}};
  f.area =
      writeScene(f.dir + "/area.json",
                 Json::array({model("Own", f.own, f.ownMaterial), model("Shared", f.shared, sharedMaterial), decal}));
  return f;
}
bool textureLoaded(Engine &engine, const std::string &path) { // (0: getTexturePath looks it up by texture)
  for (GLuint texture = 1; texture < 5000; ++texture)
    if (resourcesOf(engine).getTexturePath(texture) == path)
      return glIsTexture(texture) == GL_TRUE;
  return false;
}
} // namespace

TEST_CASE(closed_scene_leaves_no_models_or_textures_behind) {
  const ClosedSceneFiles f = closedSceneFiles("closed_scene");
  auto counts = std::make_shared<std::array<size_t, 3>>();
  const auto now = [&engine] {
    ResourceSystem &resources = resourcesOf(engine);
    return std::array<size_t, 3>{resources.getMeshCount(), resources.getMaterialCount(), resources.getTextureCount()};
  };
  steps.step(0, [&engine, f] { engine.loadScene(f.hub); });
  steps.step(4, [&engine, f, counts, now] {
    CHECK(textureLoaded(engine, f.sharedTexture));
    *counts = now();
    engine.loadSceneAdditive(f.area);
  });
  for (int round = 0; round < 2; ++round) {
    steps.step(4, [&engine, f, counts, now] {
      CHECK(engine.find("Own").id() != -1);
      CHECK_EQ(now()[0], (*counts)[0] + 1);
      CHECK(textureLoaded(engine, f.ownTexture));
      CHECK(textureLoaded(engine, f.ownDecal));
      if (engine.find("Own").id() != -1) // drawn with it, not with a texture that is gone
        CHECK_EQ(resourcesOf(engine).getTexturePath(
                     resourcesOf(engine).partMaterial(engine.find("Own").id(), 0)->getDiffuse()),
                 f.ownTexture);
      engine.unloadScene(f.area);
    });
    steps.step(4, [&engine, f] { // the decal's goes when the next scene does: it was still up as its area went
      CHECK(!textureLoaded(engine, f.ownTexture));
      CHECK(textureLoaded(engine, f.sharedTexture)); // the hub's
      CHECK(!resourcesOf(engine).loadedMaterialFile(f.ownMaterial).has_value());
      engine.loadSceneAdditive(f.area); // comes back whole
    });
  }
  steps.step(4, [&engine, f] { engine.loadScene(f.hub); }); // the whole place replaced
  steps.step(4, [&engine, f, counts, now] {
    CHECK_EQ(now()[0], (*counts)[0]);
    CHECK_EQ(now()[1], (*counts)[1]);
    CHECK(!textureLoaded(engine, f.ownTexture));
    CHECK(textureLoaded(engine, f.sharedTexture));
    engine.editing().newScene();
  });
  steps.step(4, [&engine, f] {
    CHECK(!textureLoaded(engine, f.sharedTexture));
    CHECK(!textureLoaded(engine, f.ownDecal));
  });
}

TEST_CASE(material_files_opened_ahead_go_when_their_scene_never_comes) {
  const ClosedSceneFiles f = closedSceneFiles("materials_ahead");
  const std::string sharedMaterial = f.dir + "/shared.mat.json";
  const auto loaded = [&engine](const std::string &path) {
    return resourcesOf(engine).loadedMaterialFile(path).has_value();
  };
  const std::vector<std::string> files = {f.dir + "/missing.mat.json", f.ownMaterial, sharedMaterial};
  steps.step(0, [&engine, f] { engine.loadScene(f.hub); });
  steps.step(4, [&engine, f, loaded, files, sharedMaterial] {
    ResourceSystem &resources = resourcesOf(engine);
    const uint32_t shared = resources.loadedMaterialFile(sharedMaterial).value_or(0);
    size_t next = 0;
    CHECK(resources.openMaterialFilesAhead(files, next, 0.0)); // past the one that cannot be read
    CHECK_EQ(next, size_t(2));
    CHECK(loaded(f.ownMaterial));
    CHECK(!resources.openMaterialFilesAhead(files, next, 0.0)); // the hub's is open already
    CHECK_EQ(next, size_t(3));
    CHECK_EQ(resources.loadedMaterialFile(sharedMaterial).value_or(0), shared);
    next = 0; // another area that names them finds them open
    CHECK(!resources.openMaterialFilesAhead(files, next, 0.0));
  });
  steps.step(4, [&engine, f, loaded, sharedMaterial] { // the area never came
    CHECK(!loaded(f.ownMaterial));
    CHECK(!textureLoaded(engine, f.ownTexture));
    CHECK(loaded(sharedMaterial));
    CHECK(textureLoaded(engine, f.sharedTexture));
    size_t next = 0;
    CHECK(resourcesOf(engine).openMaterialFilesAhead({f.ownMaterial}, next, 0.0));
    engine.loadSceneAdditive(f.area); // this time it does
  });
  steps.step(4, [&engine, f, loaded] {
    CHECK(loaded(f.ownMaterial));
    CHECK(textureLoaded(engine, f.ownTexture));
    engine.unloadScene(f.area);
  });
  steps.step(4, [f, loaded] { CHECK(!loaded(f.ownMaterial)); });
}

TEST_CASE(material_files_opened_ahead_come_over_several_frames) {
  const std::string dir = testing::tempDir("materials_budget");
  std::vector<std::string> files;
  for (int i = 0; i < 3; ++i)
    files.push_back(writeFile(dir + "/" + std::to_string(i) + ".mat.json", "{\"roughness\": 0.5}"));
  ResourceSystem &resources = resourcesOf(engine);
  size_t next = 0;
  for (size_t frame = 1; frame <= files.size(); ++frame) { // no time at all: one each
    CHECK(resources.openMaterialFilesAhead(files, next, 0.0));
    CHECK_EQ(next, frame);
  }
  CHECK(!resources.openMaterialFilesAhead(files, next, 0.0));
}

TEST_CASE(closed_scene_keeps_what_the_game_uses_or_may_bring_back) {
  const ClosedSceneFiles f = closedSceneFiles("closed_scene_kept");
  auto before = std::make_shared<size_t>(0);
  auto thrown = std::make_shared<Entity>(-1);
  steps.step(0, [&engine, f] { engine.loadScene(f.hub); });
  steps.step(4, [&engine, f, before] {
    *before = resourcesOf(engine).getMeshCount();
    engine.loadSceneAdditive(f.area);
  });
  steps.step(4, [&engine, f, thrown] {
    *thrown = engine.create("Thrown", Desc(f.own)).id(); // the game's own, of the area's model
    engine.unloadScene(f.area);
  });
  steps.step(4, [&engine, f, before, thrown] {
    CHECK_EQ(resourcesOf(engine).getMeshCount(), *before + 1);
    engine.entity(*thrown).destroy();
    engine.loadSceneAdditive(f.area);
  });
  steps.step(4, [&engine, f] { engine.unloadScene(f.area); });
  steps.step(4, [&engine, f, before] {
    CHECK_EQ(resourcesOf(engine).getMeshCount(), *before); // nobody has it now
    engine.preloadModel(f.own);                            // the game wants it at hand
    engine.loadSceneAdditive(f.area);
  });
  steps.step(4, [&engine, f] {
    // Changed in memory: the file does not say the same
    CHECK(resourcesOf(engine).setMaterialFileJson(f.ownMaterial, {{"roughness", 0.25}}));
    engine.unloadScene(f.area);
  });
  steps.step(4, [&engine, f, before] {
    CHECK_EQ(resourcesOf(engine).getMeshCount(), *before + 1);
    CHECK(resourcesOf(engine).loadedMaterialFile(f.ownMaterial).has_value());
  });
}

// Stop brings entities back as they were, handles and all
TEST_CASE(closed_scene_waits_for_the_copy_that_stop_brings_back) {
  const ClosedSceneFiles f = closedSceneFiles("closed_scene_stop");
  steps.step(0, [&engine, f] { engine.loadScene(f.hub); });
  steps.step(4, [&engine, f] { engine.loadSceneAdditive(f.area); });
  steps.step(4, [&engine] { engine.editing().play(); });
  steps.step(2, [&engine, f] {
    CHECK(engine.editing().isTesting());
    engine.unloadScene(f.area);
  });
  steps.step(4, [&engine, f] {
    CHECK_EQ(engine.find("Own").id(), -1);
    CHECK(textureLoaded(engine, f.ownTexture));
    engine.editing().stop();
  });
  steps.step(4, [&engine, f] {
    const Entity own = engine.find("Own").id();
    CHECK(own != -1);
    if (own != -1) {
      CHECK(resourcesOf(engine).hasMesh(engine.get<Model>(own).meshHandle));
      CHECK(textureLoaded(engine, f.ownTexture));
    }
    engine.unloadScene(f.area);
  });
  steps.step(4, [&engine, f] { CHECK(!textureLoaded(engine, f.ownTexture)); }); // nothing brings it back any more
}

// An image that is a closed scene's texture and the sky at once
TEST_CASE(closed_scene_leaves_the_sky_its_texture) {
  const ClosedSceneFiles f = closedSceneFiles("closed_scene_sky");
  const std::string hub = writeScene(
      f.dir + "/sky_hub.json",
      Json::array(
          {{{"name", "Sky"}, {"components", {{"Transform", Json::object()}, {"Skybox", {{"path", f.ownTexture}}}}}}}));
  steps.step(0, [&engine, hub] { engine.loadScene(hub); });
  steps.step(4, [&engine] {
    engine.createCameraEntity("Camera", glm::vec3(0, 1, 5), 0.0f, 0.0f, 60.0f, true);
  }); // it is drawn
  steps.step(3, [&engine, f] {
    CHECK(textureLoaded(engine, f.ownTexture)); // by the sky
    engine.loadSceneAdditive(f.area);
  });
  steps.step(4, [&engine, f] {
    CHECK(textureLoaded(engine, f.ownTexture));
    engine.unloadScene(f.area);
  });
  steps.step(4, [&engine, f] {
    CHECK_EQ(engine.find("Own").id(), -1);
    CHECK(!textureLoaded(engine, f.sharedTexture)); // it did let go of the rest
    CHECK(textureLoaded(engine, f.ownTexture));
  });
}
