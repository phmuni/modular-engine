// What an area brings during play is made ready over several frames: its cubemaps, its light probes, its part of the
// navigation map and the pictures of its far models. Each must end up as it would be when made at once.

#include "components/cubemap.h"
#include "components/hidden.h"
#include "components/lightProbeVolume.h"
#include "components/model.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "rendering/cubemaps.h"
#include "rendering/ibl.h"
#include "rendering/lightProbes.h"
#include "rendering/resources/material.h"
#include "systems/render/impostors.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/render/sceneShaders.h"
#include "systems/scene/navigationSystem.h"
#include "testing.h"
#include "texels.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <thread>

namespace {
template <typename Condition> bool waitFor(Condition condition) {
  for (int i = 0; i < 2000 && !condition(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return condition();
}

constexpr uint16_t kHalfOne = 0x3C00; // 1.0; the ones after it are a little more

// A cubemap file whose every texel is the same
std::string cubemapFile(const std::string &path, uint16_t value) {
  ProbeData data;
  data.texels.assign(ProbeData::texelCount(), value);
  data.sh[0] = glm::vec3(static_cast<float>(value));
  CHECK(writeProbeFile(path, data));
  return path;
}

// The corners of every polygon of the map, in no order
std::vector<std::vector<float>> polygonsOf(const NavigationSystem &navigation) {
  std::vector<std::vector<float>> polygons;
  navigation.forEachPolygon(glm::vec3(0.0f), 1000.0f, [&](const glm::vec3 *corners, int count) {
    std::vector<float> polygon;
    for (int i = 0; i < count; ++i)
      polygon.insert(polygon.end(), {corners[i].x, corners[i].y, corners[i].z});
    polygons.push_back(std::move(polygon));
  });
  std::sort(polygons.begin(), polygons.end());
  return polygons;
}
} // namespace

TEST_CASE(spread_cubemaps_come_one_at_a_time_and_keep_their_cubes) {
  const std::string dir = testing::tempDir("spread_cubemaps");
  Cubemaps maps;
  maps.setSpread(true);
  ComponentManager &components = engine.getComponentManager();
  const auto add = [&](int number) {
    const Entity entity = engine.entities()
                              .create("Cubemap")
                              .withTransform(glm::vec3(20.0f * static_cast<float>(number), 0, 0), glm::vec3(0))
                              .withComponent<Cubemap>()
                              .build();
    engine.get<Cubemap>(entity).bakedPath =
        cubemapFile(dir + "/" + std::to_string(number) + ".probe", static_cast<uint16_t>(kHalfOne + number));
    return entity;
  };
  // Never more than one cube sent by an update; true once all are there
  const auto settle = [&] {
    return waitFor([&] {
      const int before = maps.uploadCount();
      maps.update(components);
      CHECK(maps.uploadCount() - before <= 1);
      return maps.waitingCount() == 0;
    });
  };
  // The first texel of the last level of the cube each has
  const auto cubesOf = [&](const std::vector<Entity> &entities) {
    std::vector<uint16_t> texels;
    for (Entity entity : entities)
      texels.push_back(testing::texelsOf<uint16_t>(maps.reflections(entity), Ibl::kPrefilterLevels - 1).at(0));
    return texels;
  };
  const Entity a = add(1), b = add(2), c = add(3);
  maps.update(components);
  CHECK(maps.waitingCount() > 0); // at best one of the three is in
  CHECK(settle());
  CHECK_EQ(maps.count(), 3);
  CHECK(cubesOf({a, b, c}) == std::vector<uint16_t>({kHalfOne + 1, kHalfOne + 2, kHalfOne + 3}));
  CHECK(maps.takePendingCaptures().empty());
  // Where each stands finds its own
  for (const Entity each : {a, b, c})
    CHECK(maps.select(engine.get<Transform>(each).position, 1.0f) != Cubemaps::kNone);

  // One goes, another comes: nothing else is sent again
  const int sent = maps.uploadCount();
  engine.entity(b).destroy();
  maps.update(components);
  CHECK_EQ(maps.count(), 2);
  CHECK_EQ(maps.uploadCount(), sent);
  CHECK_EQ(maps.select(glm::vec3(40, 0, 0), 1.0f), Cubemaps::kNone);
  const Entity d = add(4);
  CHECK(settle());
  CHECK_EQ(maps.uploadCount(), sent + 1);
  CHECK(cubesOf({a, c, d}) == std::vector<uint16_t>({kHalfOne + 1, kHalfOne + 3, kHalfOne + 4}));

  // The ones there go on lighting while more come
  const Entity e = add(5), f = add(6);
  CHECK(waitFor([&] {
    maps.update(components);
    CHECK(maps.count() >= 3);
    return maps.waitingCount() == 0;
  }));
  CHECK_EQ(maps.count(), 5);
  CHECK(cubesOf({a, c, d, e, f}) ==
        std::vector<uint16_t>({kHalfOne + 1, kHalfOne + 3, kHalfOne + 4, kHalfOne + 5, kHalfOne + 6}));

  // Hidden and shown again, and one that goes while its file is being read
  engine.getComponentManager().addInPlace<Hidden>(a);
  maps.update(components);
  CHECK_EQ(maps.count(), 4);
  engine.getComponentManager().removeComponent<Hidden>(a);
  const Entity brief = add(7);
  maps.update(components);
  engine.entity(brief).destroy();
  CHECK(settle());
  CHECK_EQ(maps.count(), 5);

  // A file that is not there: a capture is asked for, as when nothing is spread
  const Entity unbaked = add(8);
  engine.get<Cubemap>(unbaked).bakedPath = dir + "/none.probe";
  CHECK(settle());
  CHECK(maps.takePendingCaptures() == std::vector<Entity>{unbaked});

  // No file any more while it is being read: it does not count as on its way
  const Entity cleared = add(10);
  maps.update(components);
  engine.get<Cubemap>(cleared).bakedPath.clear();
  maps.update(components);
  CHECK(settle());
  CHECK(maps.takePendingCaptures() == std::vector<Entity>{cleared} || maps.data(cleared) != nullptr);
  engine.entity(cleared).destroy();

  // Not spread any more, with some on their way: all at once
  const Entity extra = add(11), another = add(12);
  maps.update(components);
  maps.update(components);
  maps.setSpread(false);
  engine.entity(extra).destroy();
  engine.entity(another).destroy();
  engine.entity(c).destroy();
  const Entity last = add(9);
  maps.update(components);
  CHECK_EQ(maps.waitingCount(), 0);
  CHECK_EQ(maps.count(), 5);
  CHECK(cubesOf({a, d, e, f, last}) ==
        std::vector<uint16_t>({kHalfOne + 1, kHalfOne + 4, kHalfOne + 5, kHalfOne + 6, kHalfOne + 9}));
  maps.shutdown();
}

TEST_CASE(spread_light_probes_are_read_on_another_thread) {
  const std::string dir = testing::tempDir("spread_light_probes");
  LightProbeData data;
  data.counts = glm::ivec3(2);
  data.lo = glm::vec3(-1.0f);
  data.hi = glm::vec3(1.0f);
  data.points.assign(8, {glm::vec3(0.5f), glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(0.0f)});
  CHECK(writeLightProbeFile(dir + "/a.lightprobes", data));
  std::ofstream(dir + "/bad.lightprobes") << "not light probes";
  LightProbes probes;
  probes.setSpread(true);
  const Entity entity = engine.entities()
                            .create("Volume")
                            .withTransform(glm::vec3(0), glm::vec3(0))
                            .withComponent<LightProbeVolume>()
                            .build();
  const auto settle = [&] {
    return waitFor([&] {
      probes.update(engine.getComponentManager());
      return probes.waitingCount() == 0;
    });
  };
  engine.get<LightProbeVolume>(entity).bakedPath = dir + "/a.lightprobes";
  CHECK(settle());
  CHECK_EQ(probes.volumeCount(), 1);
  CHECK(probes.data(entity) && probes.data(entity)->points == data.points);
  engine.get<LightProbeVolume>(entity).bakedPath = dir + "/bad.lightprobes"; // says so, once
  CHECK(settle());
  CHECK_EQ(probes.volumeCount(), 0);
  engine.get<LightProbeVolume>(entity).bakedPath = dir + "/a.lightprobes";
  probes.update(engine.getComponentManager());
  engine.entity(entity).destroy(); // while it is read
  CHECK(settle());
  CHECK_EQ(probes.volumeCount(), 0);
  probes.shutdown();
}

TEST_CASE(spread_impostor_pictures_are_the_same) {
  const GameEntity ship = engine.create("Ship", Desc("models/spaceship/spaceship.obj").at(0, 0, -5));
  steps.step(3, [&engine, ship] {
    ResourceSystem &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    Renderer &renderer = engine.getSystemManager().getSystem<RenderSystem>().getRenderer();
    const Model &model = engine.get<Model>(ship.id());
    SceneShaders shaders;
    const Shader &shader = shaders.get(SceneShader::ImpostorPictures);
    Impostors atOnce, spread;
    atOnce.beginFrame();
    atOnce.request(model, resources, 0, true);
    CHECK(atOnce.captureWanted(shader, renderer, resources));
    const Impostors::Atlas *expected = atOnce.request(model, resources, 0, true);
    CHECK(expected != nullptr);
    spread.setSpread(true);
    int frames = 0;
    const Impostors::Atlas *atlas = nullptr;
    CHECK(waitFor([&] {
      spread.beginFrame();
      atlas = spread.request(model, resources, 0, true);
      if (atlas)
        return true;
      CHECK(spread.hasWanted());
      spread.captureWanted(shader, renderer, resources);
      gpu::finish(); // a frame ends
      ++frames;
      return false;
    }));
    CHECK(frames >= 6); // the pictures in four, their copies, the averages
    CHECK(!spread.hasWanted());
    if (!expected || !atlas)
      return;
    for (int level = 0; level <= Impostors::kMaxLevel; ++level) {
      CHECK(testing::texelsOf<uint8_t>(atlas->color, level) == testing::texelsOf<uint8_t>(expected->color, level));
      CHECK(testing::texelsOf<uint8_t>(atlas->surface, level) == testing::texelsOf<uint8_t>(expected->surface, level));
    }
    CHECK_EQ(static_cast<bool>(atlas->emission), static_cast<bool>(expected->emission));
    CHECK_EQ(atlas->roughness, expected->roughness);
    CHECK_EQ(atlas->metallic, expected->metallic);
    CHECK_EQ(atlas->occlusion, expected->occlusion);

    // Its material changes halfway: it starts over, with the new one
    Impostors changed;
    changed.setSpread(true);
    changed.beginFrame();
    changed.request(model, resources, 0, true);
    CHECK(changed.captureWanted(shader, renderer, resources));
    resources.getMaterial(model.materialHandles[0]).setDiffuseColor(glm::vec3(0.1f, 0.9f, 0.1f));
    resources.getMaterial(model.materialHandles[0]).setRoughness(0.77f);
    changed.beginFrame();
    changed.request(model, resources, 0, true);
    CHECK(!changed.captureWanted(shader, renderer, resources)); // lets go of the old one
    changed.beginFrame();
    changed.request(model, resources, 0, true);
    CHECK(changed.captureWanted(shader, renderer, resources));
    changed.clear(); // in the middle
    CHECK(!changed.hasWanted());

    // Its mesh goes halfway, while another kind waits: neither is looked for again
    Impostors released;
    released.setSpread(true);
    Model other = model;
    other.materialHandles.assign(other.materialHandles.size(), 0);
    released.beginFrame();
    released.request(model, resources, 0, true);
    released.request(other, resources, 0, true);
    CHECK(released.captureWanted(shader, renderer, resources));
    CHECK(released.hasWanted());
    released.forgetReleased(resources); // still there
    CHECK(released.hasWanted());
    const ResourceSystem without(engine.getComponentManager());
    CHECK(!without.hasMesh(model.meshHandle));
    released.forgetReleased(without);
    CHECK(!released.hasWanted());
    CHECK(!released.captureWanted(shader, renderer, resources));
    CHECK_EQ(released.atlasCount(), 0);
  });
}

// A model destroyed while its pictures are taken: its own materials go with it at the end of the frame
TEST_CASE(spread_impostor_pictures_stop_when_the_material_goes) {
  GameEntity ship = engine.create("Ship", Desc("models/spaceship/spaceship.obj").at(0, 0, -5));
  ship.setColor(glm::vec3(1.0f, 0.0f, 0.0f)); // a material of its own
  steps.step(3, [&engine, ship]() mutable {
    ResourceSystem &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    Renderer &renderer = engine.getSystemManager().getSystem<RenderSystem>().getRenderer();
    SceneShaders shaders;
    const Shader &shader = shaders.get(SceneShader::ImpostorPictures);
    const uint32_t material = engine.get<Model>(ship.id()).materialHandles[0];
    Impostors impostors;
    impostors.setSpread(true);
    impostors.beginFrame();
    impostors.request(engine.get<Model>(ship.id()), resources, 0, true);
    CHECK(impostors.captureWanted(shader, renderer, resources));
    ship.destroy();
    resources.collectUnusedMaterials();
    CHECK(!resources.hasMaterial(material));
    impostors.beginFrame();
    CHECK(!impostors.captureWanted(shader, renderer, resources));
    CHECK(!impostors.hasWanted());
  });
}

TEST_CASE(navigation_tiles_made_on_another_thread_are_the_same) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(60, 1, 60).body(BodyType::Static));
  steps.step(3, [&engine] {
    NavigationSystem &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
    const glm::vec3 low(-30, -1, -30), high(30, 8, 30);
    CHECK(navigation.build(low, high));
    const std::vector<std::vector<float>> bare = polygonsOf(navigation);
    engine.create("Wall", Desc("box").at(0, 1, 0).size(1, 2, 40).body(BodyType::Static));
    engine.create("Step", Desc("box").at(10, 0.1f, 5).size(6, 0.2f, 6).body(BodyType::Static));
    engine.create("Table", Desc("box").at(-10, 2, 5).size(1, 4, 1).body(BodyType::Static)); // its top is an island
    CHECK(navigation.queueRebuild(low, high));
    const size_t tiles = navigation.pendingTiles();
    CHECK(tiles > 8); // more than go together
    navigation.update(true);
    CHECK_EQ(navigation.pendingTiles(), tiles); // being made, not in yet
    CHECK(waitFor([&] {
      navigation.update(true);
      return navigation.pendingTiles() == 0;
    }));
    const std::vector<std::vector<float>> inBackground = polygonsOf(navigation);
    CHECK(inBackground != bare);
    CHECK(navigation.build(low, high));
    CHECK(inBackground == polygonsOf(navigation));
    CHECK(!navigation.isWalkable(glm::vec3(0, 0.05f, 0)));

    // Made again at once while the same tiles are being made from before the change: the newer ones stay
    const Entity wall = engine.find("Wall").id();
    CHECK(navigation.queueRebuild(low, high));
    navigation.update(true);
    engine.entity(wall).destroy();
    CHECK(navigation.rebuild(low, high));
    CHECK(navigation.isWalkable(glm::vec3(0, 0.05f, 0)));
    CHECK(waitFor([&] {
      navigation.update(true);
      return navigation.pendingTiles() == 0;
    }));
    CHECK(navigation.isWalkable(glm::vec3(0, 0.05f, 0)));

    // The map goes, or is another one, while tiles are being made
    CHECK(navigation.queueRebuild(low, high));
    navigation.update(true);
    CHECK(navigation.build(glm::vec3(-5, -1, -5), glm::vec3(5, 3, 5)));
    CHECK_EQ(navigation.pendingTiles(), size_t(0));
    CHECK(navigation.queueRebuild(low, high));
    navigation.update(true);
    navigation.clear();
    CHECK_EQ(navigation.pendingTiles(), size_t(0));
    navigation.update(true);
    CHECK(!navigation.isBuilt());
  });
}
