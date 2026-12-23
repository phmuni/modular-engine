// Terrain: its data, its file, the ray to it, the brush, what scenes and undo keep, the ground's physics and
// navigation, how it looks (hills are there, painted, lit, and throw shadows), and how the detail goes with the
// distance.

#include "components/camera.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "components/rigidBody.h"
#include "components/skybox.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/terrainBrush.h"
#include "engine/engine.h"
#include "systems/physics/physicsSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numeric>

namespace {
std::string tempFile(const std::string &name) {
  static const std::string folder = testing::tempDir("terrain");
  return folder + "/" + name;
}

// A round hill in the middle, a quarter of the ground wide, `top` world units tall
void addHill(Terrain &terrain, float top) {
  TerrainData &data = terrain.edit();
  for (int z = 0; z < data.samples; ++z)
    for (int x = 0; x < data.samples; ++x) {
      const float d = glm::length(glm::vec2(x, z) / static_cast<float>(data.samples - 1) - 0.5f) * 8.0f;
      data.heights[data.at(x, z)] = static_cast<uint16_t>(
          TerrainData::kFlat + (d < 1.0f ? (1.0f - d * d) * (1.0f - d * d) * top / terrain.height * 65535.0f : 0.0f));
    }
  data.touch();
}

Terrain &ground(Engine &engine, Entity entity) { return engine.get<Terrain>(entity); }

void look(Engine &engine, const glm::vec3 &from, const glm::vec3 &target) {
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(from, target);
  camera.fov = 60.0f;
  camera.viewDistance = 1000.0f;
  camera.shadowDistance = 200.0f;
}

glm::vec3 pixelAt(const std::string &path, float x, float y) {
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + path);
    return glm::vec3(0.0f);
  }
  // Of a few pixels around, since the paint is uneven
  glm::vec3 sum(0.0f);
  int count = 0;
  for (int dy = -4; dy <= 4; ++dy)
    for (int dx = -4; dx <= 4; ++dx) {
      const int px = static_cast<int>(x * rgba->w) + dx, py = static_cast<int>(y * rgba->h) + dy;
      if (px < 0 || py < 0 || px >= rgba->w || py >= rgba->h)
        continue;
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + py * rgba->pitch + px * 4;
      sum += glm::vec3(p[0], p[1], p[2]);
      ++count;
    }
  SDL_DestroySurface(rgba);
  return sum / static_cast<float>(count);
}

const RenderStats &statsOf(Engine &engine) {
  return engine.getSystemManager().getSystem<RenderSystem>().getRenderer().getLastFrameStats();
}
} // namespace

TEST_CASE(terrain_data_samples_resample_and_import) {
  CHECK_EQ(TerrainData::validSamples(0), 33);
  CHECK_EQ(TerrainData::validSamples(257), 257);
  CHECK_EQ(TerrainData::validSamples(250), 257);
  CHECK_EQ(TerrainData::validSamples(100000), 2049);

  Terrain terrain;
  addHill(terrain, 20.0f);
  const float before = *terrain::heightAt(terrain, glm::vec3(0.0f), 0.0f, 0.0f);
  CHECK_NEAR(before, 20.0f, 0.01f);
  const uint64_t edit = terrain.data->edit;
  terrain.edit().resample(129);
  CHECK_EQ(terrain.data->samples, 129);
  CHECK(terrain.data->edit != edit);
  CHECK_NEAR(*terrain::heightAt(terrain, glm::vec3(0.0f), 0.0f, 0.0f), 20.0f, 0.1f);
  CHECK_NEAR(*terrain::heightAt(terrain, glm::vec3(0.0f), 10.0f, 5.0f), 15.0f, 2.0f);
  for (const glm::u8vec4 &weight : terrain.data->weights)
    if (weight.x + weight.y + weight.z + weight.w != 255)
      testing::context().fail("the layers do not add up");

  // A raw heightmap: a slope from the lowest to the highest along x
  const std::string file = tempFile("terrain_test.r16");
  {
    std::ofstream out(file, std::ios::binary);
    for (int z = 0; z < 64; ++z)
      for (int x = 0; x < 64; ++x) {
        const uint16_t value = static_cast<uint16_t>(x * 65535 / 63);
        out.write(reinterpret_cast<const char *>(&value), 2);
      }
  }
  CHECK(terrain.edit().importHeightmap(file));
  CHECK_NEAR(*terrain::heightAt(terrain, glm::vec3(0.0f), -127.9f, 3.0f), -40.0f, 0.1f);
  CHECK_NEAR(*terrain::heightAt(terrain, glm::vec3(0.0f), 127.9f, 3.0f), 40.0f, 0.1f);
  CHECK(!terrain.edit().importHeightmap(tempFile("terrain_missing.png")));
  {
    std::ofstream out(file, std::ios::binary);
    out << "not square";
    out << "!";
  }
  CHECK(!terrain.edit().importHeightmap(file));
  std::filesystem::remove(file);
}

TEST_CASE(terrain_file_keeps_everything_and_refuses_bad_ones) {
  const std::string file = tempFile("terrain_test.terrain");
  TerrainData data(65);
  data.heights[data.at(3, 5)] = 12345;
  data.weights[data.at(3, 5)] = glm::u8vec4(1, 2, 3, 249);
  CHECK(data.write(file));
  const auto read = TerrainData::read(file);
  CHECK(read.has_value());
  if (read) {
    CHECK_EQ(read->samples, 65);
    CHECK(read->heights == data.heights);
    CHECK(read->weights == data.weights);
    CHECK_EQ(read->contentHash(), data.contentHash());
  }
  std::filesystem::resize_file(file, 1000);
  CHECK(!TerrainData::read(file));
  {
    std::ofstream out(file, std::ios::binary);
    out << "something else entirely";
  }
  CHECK(!TerrainData::read(file));
  std::filesystem::remove(file);
  CHECK(!TerrainData::read(file));
}

TEST_CASE(terrain_ray_finds_the_ground_from_above) {
  Terrain terrain;
  const glm::vec3 origin(100.0f, 5.0f, -50.0f);
  terrain.edit();
  const auto flat =
      terrain::raycast(terrain, origin, origin + glm::vec3(3.0f, 30.0f, 3.0f), glm::vec3(0, -2, 0), 1000.0f);
  CHECK(flat.has_value());
  if (flat) {
    CHECK_NEAR(flat->point.y, 5.0f, 0.01f);
    CHECK_NEAR(flat->distance, 30.0f, 0.01f);
    CHECK_NEAR(flat->normal.y, 1.0f, 0.001f);
  }
  addHill(terrain, 20.0f);
  // Level, into the side of the hill
  const auto side =
      terrain::raycast(terrain, origin, origin + glm::vec3(-100.0f, 10.0f, 0.0f), glm::vec3(1, 0, 0), 1000.0f);
  CHECK(side.has_value());
  if (side) {
    CHECK_NEAR(side->point.y, 15.0f, 0.01f);
    CHECK(side->point.x < origin.x);
    CHECK(side->normal.x < -0.2f);
    CHECK_NEAR(*terrain::heightAt(terrain, origin, side->point.x, side->point.z), 15.0f, 0.05f);
  }
  CHECK(!terrain::raycast(terrain, origin, origin + glm::vec3(-100.0f, 30.0f, 0.0f), glm::vec3(1, 0, 0), 1000.0f));
  CHECK(!terrain::raycast(terrain, origin, origin + glm::vec3(3.0f, 30.0f, 3.0f), glm::vec3(0, -1, 0), 5.0f));
  CHECK(!terrain::raycast(terrain, origin, origin + glm::vec3(500.0f, 30.0f, 0.0f), glm::vec3(0, -1, 0), 1000.0f));
  CHECK(
      !terrain::raycast(terrain, origin, origin + glm::vec3(0.0f, -30.0f, 0.0f), glm::vec3(0, 1, 0), 1000.0f)); // below
  CHECK(!terrain::heightAt(terrain, origin, origin.x + 129.0f, origin.z));
  CHECK_EQ(terrain::layerAt(terrain, origin, origin.x + 129.0f, origin.z), -1);
}

TEST_CASE(terrain_brush_raises_smooths_flattens_and_paints) {
  using terrainBrush::Tool;
  TerrainData data(65);
  const size_t middle = data.at(32, 32), beyond = data.at(50, 32);
  terrainBrush::Dab dab;
  dab.center = glm::vec2(32.0f);
  dab.radius = 10.0f;
  dab.amount = 1000.0f;
  CHECK(!terrainBrush::apply(data, dab)); // no tool
  dab.tool = Tool::Raise;
  const uint64_t edit = data.edit;
  CHECK(terrainBrush::apply(data, dab));
  CHECK_EQ(data.heights[middle], TerrainData::kFlat + 1000);
  CHECK(data.heights[data.at(37, 32)] > TerrainData::kFlat &&
        data.heights[data.at(37, 32)] < TerrainData::kFlat + 1000);
  CHECK_EQ(data.heights[beyond], TerrainData::kFlat);
  CHECK_EQ(data.previousEdit, edit);
  CHECK(data.changed == glm::ivec4(22, 22, 42, 42));
  dab.tool = Tool::Smooth;
  dab.amount = 1.0f;
  CHECK(terrainBrush::apply(data, dab));
  CHECK(data.heights[middle] < TerrainData::kFlat + 1000);
  dab.tool = Tool::Flatten;
  dab.target = 40000.0f;
  CHECK(terrainBrush::apply(data, dab));
  CHECK_EQ(data.heights[middle], 40000);
  dab.tool = Tool::Lower;
  dab.amount = 1e9f; // to the bottom, and not around to the top
  CHECK(terrainBrush::apply(data, dab));
  CHECK_EQ(data.heights[middle], 0);

  dab.tool = Tool::Paint;
  dab.amount = 0.3f;
  for (int layer : {2, 1, 2, 3}) {
    dab.layer = layer;
    for (int i = 0; i < 5; ++i)
      CHECK(terrainBrush::apply(data, dab));
  }
  for (const glm::u8vec4 &weight : data.weights)
    if (weight.x + weight.y + weight.z + weight.w != 255)
      testing::context().fail("the layers do not add up");
  CHECK(data.weights[middle].w > 150 && data.weights[middle].z > 20);
  for (int i = 0; i < 400; ++i)
    terrainBrush::apply(data, dab);
  CHECK_EQ(static_cast<int>(data.weights[middle].w), 255);
  CHECK_EQ(static_cast<int>(data.weights[beyond].x), 255);

  dab.center = glm::vec2(-50.0f, 32.0f); // off the ground
  CHECK(!terrainBrush::apply(data, dab));
  dab.center = glm::vec2(0.0f); // half off
  CHECK(terrainBrush::apply(data, dab));
  dab.center = glm::vec2(std::nanf(""), 3.0f);
  CHECK(!terrainBrush::apply(data, dab));
}

// A scene keeps it, with its file; a saved scene does not write what has not changed; a copy has a file of its own
TEST_CASE(terrain_scene_and_copies) {
  const std::string scene = tempFile("terrain_scene.json"), file = tempFile("terrain_scene.terrain");
  std::filesystem::remove(file);
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f), 100.0f, 50.0f, 65);
  ground(engine, entity).path = file;
  ground(engine, entity).layers[2].color = glm::vec3(0.1f, 0.2f, 0.3f);
  addHill(ground(engine, entity), 20.0f);
  CHECK(testing::saveWholeScene(engine, scene));
  CHECK(std::filesystem::exists(file));
  const auto time = std::filesystem::last_write_time(file) - std::chrono::hours(1);
  std::filesystem::last_write_time(file, time);
  CHECK(testing::saveWholeScene(engine, scene));
  CHECK(std::filesystem::last_write_time(file) == time);

  auto &serializer = engine.getSceneSerializer();
  const std::string text = serializer.copyToJson(entity);
  const auto created = serializer.pasteFromJson(text);
  CHECK_EQ(created.size(), size_t(1));
  if (!created.empty()) {
    Terrain &copy = ground(engine, created[0]);
    CHECK(copy.path != file && !copy.path.empty());
    CHECK_NEAR(*terrain::heightAt(copy, glm::vec3(0.0f), 0.0f, 0.0f), 20.0f, 0.01f);
    copy.edit().heights.assign(copy.data->heights.size(), 0); // which is not the other's
    CHECK_NEAR(*engine.terrainHeight(0.0f, 0.0f), 20.0f, 0.01f);
    engine.entity(created[0]).destroy();
  }
  engine.loadScene(scene);
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene loads", 600,
              [&engine, scene, file] {
                const GameEntity again = engine.find("Ground");
                CHECK(again.valid());
                if (again.valid()) {
                  Terrain &terrain = ground(engine, again.id());
                  CHECK_EQ(terrain.size, 100.0f);
                  CHECK_EQ(terrain.height, 50.0f);
                  CHECK_NEAR(terrain.layers[2].color.y, 0.2f, 1e-5f);
                  CHECK_NEAR(*engine.terrainHeight(0.0f, 0.0f), 20.0f, 0.01f);
                  CHECK(!engine.terrainHeight(51.0f, 0.0f));
                  CHECK_EQ(engine.terrainLayer(0.0f, 0.0f), 1);
                  CHECK_EQ(engine.terrainLayer(51.0f, 0.0f), 0);
                }
                std::filesystem::remove(scene);
                std::filesystem::remove(file);
              });
}

// A stroke of the brush is undone, redone, and saved after it was undone
TEST_CASE(terrain_undo) {
  const std::string scene = tempFile("terrain_undo.json"), file = tempFile("terrain_undo.terrain");
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f));
  ground(engine, entity).path = file;
  CHECK(testing::saveWholeScene(engine, scene));
  engine.editing().beginCheckpoint();
  terrainBrush::Dab dab;
  dab.tool = terrainBrush::Tool::Raise;
  dab.center = glm::vec2(128.0f);
  dab.amount = 5000.0f;
  terrainBrush::apply(ground(engine, entity).edit(), dab);
  engine.editing().endCheckpoint();
  CHECK(engine.editing().canUndo());
  CHECK(testing::saveWholeScene(engine, scene));
  const float raised = *engine.terrainHeight(0.0f, 0.0f);
  CHECK(raised > 5.0f);
  engine.editing().undo();
  steps.step(6, [&engine, scene, file] {
    CHECK_NEAR(engine.terrainHeight(0.0f, 0.0f).value_or(99.0f), 0.0f, 0.01f);
    CHECK(testing::saveWholeScene(engine, scene));
    const auto read = TerrainData::read(file);
    CHECK(read && read->heights[read->at(128, 128)] == TerrainData::kFlat);
    engine.editing().redo();
  });
  steps.step(6, [&engine, raised, scene, file] {
    CHECK_NEAR(engine.terrainHeight(0.0f, 0.0f).value_or(99.0f), raised, 0.01f);
    std::filesystem::remove(scene);
    std::filesystem::remove(file);
  });
}

// What was sculpted and never saved comes back with an undo of deleting it, and by pasting it; odd sizes are put right
TEST_CASE(terrain_unsaved_survives_delete_and_paste) {
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f));
  addHill(ground(engine, entity), 20.0f);
  auto text = std::make_shared<std::string>(engine.getSceneSerializer().copyToJson(entity));
  engine.editing().beginCheckpoint();
  engine.entity(entity).destroy();
  engine.editing().endCheckpoint();
  steps.step(2, [&engine, text] {
    CHECK(!engine.find("Ground").valid());
    const auto pasted = engine.getSceneSerializer().pasteFromJson(*text);
    CHECK_NEAR(engine.terrainHeight(0.0f, 0.0f).value_or(0.0f), 20.0f, 0.01f);
    for (Entity each : pasted)
      engine.entity(each).destroy();
  });
  steps.step(2, [&engine] { engine.editing().undo(); });
  steps.step(2, [&engine, text] {
    CHECK_NEAR(engine.terrainHeight(0.0f, 0.0f).value_or(0.0f), 20.0f, 0.01f);
    engine.entity(engine.find("Ground").id()).destroy();
    std::string odd = *text;
    const auto replace = [&](const std::string &from, const std::string &to) {
      const size_t at = odd.find(from);
      CHECK(at != std::string::npos);
      if (at != std::string::npos)
        odd.replace(at, odd.find_first_of(",}\n", at + from.size()) - at, to);
    };
    replace("\"size\":", "\"size\": 1e39");
    replace("\"height\":", "\"height\": -5");
    for (Entity each : engine.getSceneSerializer().pasteFromJson(odd)) {
      CHECK(engine.get<Terrain>(each).size == 256.0f);
      CHECK(engine.get<Terrain>(each).height > 0.0f);
    }
  });
  steps.step(3, [] {});
}

// Solid: a ball rests on the hill's foot, then on the ground it is given instead; rays and navigation find it
TEST_CASE(terrain_physics) {
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f, 2.0f, 0.0f), 64.0f, 40.0f, 65);
  const Entity ball = engine.entities()
                          .create("Ball")
                          .withModel("models/sphere/sphere.obj", glm::vec3(20.0f, 6.0f, 5.0f))
                          .withComponent<RigidBody>()
                          .build();
  steps.step(120, [&engine, entity, ball] {
    const float radius = engine.get<Transform>(ball).position.y - 2.0f;
    CHECK(radius > 0.1f && radius < 2.0f);
    auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
    const auto hit = physics.raycast(glm::vec3(-20.0f, 20.0f, 10.0f), glm::vec3(0, -1, 0), 100.0f);
    CHECK(hit && hit->entity == entity);
    CHECK(hit && std::abs(hit->point.y - 2.0f) < 0.02f);
    addHill(ground(engine, entity), 10.0f);
  });
  steps.step(12, [&engine, entity] {
    auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
    // Where it is drawn, between the samples too (to what the two halves of a square differ)
    for (const glm::vec2 &at : {glm::vec2(0.0f), glm::vec2(2.3f, 1.6f), glm::vec2(-3.5f, 4.2f)}) {
      const auto hit = physics.raycast(glm::vec3(at.x, 30.0f, at.y), glm::vec3(0, -1, 0), 100.0f);
      CHECK(hit && std::abs(hit->point.y - *engine.terrainHeight(at.x, at.y)) < 0.15f);
    }
    auto &navigation = engine.getSystemManager().getSystem<NavigationSystem>();
    CHECK(navigation.build(glm::vec3(-32.0f, -5.0f, -32.0f), glm::vec3(32.0f, 20.0f, 32.0f)));
    CHECK(!navigation.findPath(glm::vec3(-25.0f, 2.0f, 0.0f), glm::vec3(25.0f, 2.0f, 0.0f)).empty());
    engine.entity(entity).destroy();
  });
  steps.step(12, [&engine] {
    auto &physics = engine.getSystemManager().getSystem<PhysicsSystem>();
    CHECK(!physics.raycast(glm::vec3(-20.0f, 20.0f, 10.0f), glm::vec3(0, -1, 0), 100.0f));
  });
}

// Painted, lit from where the sun is, with a hill that throws a shadow; picked with the mouse's ray
TEST_CASE(terrain_is_drawn) {
  engine.setWindowSize(640, 360);
  engine.graphics().setSsao(false);
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f), 200.0f, 80.0f, 129);
  Terrain &terrain = ground(engine, entity);
  terrain.layers[0].color = glm::vec3(0.2f, 0.7f, 0.2f);
  terrain.layers[1].color = glm::vec3(0.8f, 0.1f, 0.1f);
  addHill(terrain, 35.0f);
  for (int z = 0; z < 129; ++z) // the near half is the second layer
    for (int x = 0; x < 129; ++x)
      if (z > 90)
        terrain.data->weights[terrain.data->at(x, z)] = glm::u8vec4(0, 255, 0, 0);
  engine.entities()
      .create("Sun")
      .withTransform(glm::vec3(0.0f), glm::vec3(0.0f))
      .withLight(Light::directional(glm::normalize(glm::vec3(1.0f, -0.7f, 0.0f)), glm::vec3(1.0f), 2.0f))
      .build();
  look(engine, glm::vec3(0.0f, 110.0f, 0.1f), glm::vec3(0.0f));
  const std::string path = tempFile("terrain.bmp");
  steps.step(18, [&engine, path] { engine.captureScreenshot(path, 0.0f, false); });
  steps.step(18, [&engine, entity, path] {
    const glm::vec3 grass = pixelAt(path, 0.15f, 0.3f), dirt = pixelAt(path, 0.15f, 0.97f);
    CHECK(grass.y > grass.x * 1.5f && grass.y > 40.0f);
    CHECK(dirt.x > dirt.y * 1.5f);
    const glm::vec3 lit = pixelAt(path, 0.46f, 0.5f), dark = pixelAt(path, 0.56f, 0.5f),
                    shadow = pixelAt(path, 0.66f, 0.5f);
    CHECK(lit.y > dark.y * 1.5f);
    CHECK(grass.y > shadow.y * 1.5f); // flat ground beyond the hill
    const auto hit = engine.physics().raycastModels(glm::vec3(0.0f, 50.0f, 0.0f), glm::vec3(0, -1, 0));
    CHECK(hit && hit->entity == entity);
    CHECK(hit && std::abs(hit->distance - 15.0f) < 0.1f);
    engine.get<Camera>(engine.find("TestCamera").id())
        .lookAt(glm::vec3(0.0f, 10.0f, 90.0f), glm::vec3(0.0f, 5.0f, 0.0f));
  });
  steps.step(12, [&engine, entity] {
    CHECK(engine.getSystemManager().getSystem<RenderSystem>().terrains().squaresDrawn() > 0);
    engine.getComponentManager().addInPlace<Hidden>(entity);
  });
  steps.step(12,
             [&engine] { CHECK_EQ(engine.getSystemManager().getSystem<RenderSystem>().terrains().squaresDrawn(), 0); });
}

// Seen from far up, the same ground takes far fewer triangles; and none when it is behind
TEST_CASE(terrain_detail_goes_with_the_distance) {
  engine.graphics().setSsao(false);
  engine.setToggle(Toggle::Shadows, false);
  const Entity entity = engine.editing().createTerrain("Ground", glm::vec3(0.0f), 1024.0f, 80.0f, 1025);
  addHill(ground(engine, entity), 30.0f);
  auto near = std::make_shared<int>(0);
  look(engine, glm::vec3(0.0f, 40.0f, 0.0f), glm::vec3(100.0f, 0.0f, 0.0f));
  steps.step(12, [&engine, near] {
    *near = statsOf(engine).triangles;
    CHECK(*near > 10000 && *near < 600000); // of two million
    look(engine, glm::vec3(0.0f, 900.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f));
  });
  steps.step(12, [&engine, near] {
    CHECK(statsOf(engine).triangles < *near / 2);
    CHECK(statsOf(engine).triangles > 1000);
    look(engine, glm::vec3(0.0f, 100.0f, 0.0f), glm::vec3(0.0f, 1000.0f, 1.0f));
  });
  steps.step(12,
             [&engine] { CHECK_EQ(engine.getSystemManager().getSystem<RenderSystem>().terrains().squaresDrawn(), 0); });
}
