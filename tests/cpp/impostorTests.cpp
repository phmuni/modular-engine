// Impostors: the map of directions, far models drawn as pictures that look like them (from several sides, above too,
// and in the dark), which models are (Auto by how many triangles there are to save, Yes, No, skinned, see-through,
// near), and what scenes keep.

#include "components/camera.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/model.h"
#include "describe.h"
#include "engine/engine.h"
#include "picture.h"
#include "rendering/resources/material.h"
#include "systems/render/impostors.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
const std::string kSphere = "models/sphere/sphere.obj"; // 3968 triangles
const std::string kShip = "models/spaceship/spaceship.obj";
const std::string kKnight = "models/knight/knight.glb";

RenderSystem &renderOf(Engine &engine) { return engine.getSystemManager().getSystem<RenderSystem>(); }
const RenderStats &statsOf(Engine &engine) { return renderOf(engine).getRenderer().getLastFrameStats(); }
Model &modelOf(Engine &engine, const GameEntity &entity) { return engine.get<Model>(entity.id()); }

void look(Engine &engine, const glm::vec3 &from, const glm::vec3 &target) {
  Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
  camera.lookAt(from, target);
  camera.fov = 60.0f;
  camera.viewDistance = 500.0f;
}

// One pass, so what is drawn is what the counts show
void plainScene(Engine &engine) {
  engine.setWindowSize(640, 360);
  engine.graphics().setSsao(false);
  engine.graphics().setSsr(false);
  engine.setToggle(Toggle::Shadows, false);
  look(engine, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
}

void addSun(Engine &engine, const glm::vec3 &direction) {
  engine.entities()
      .create("Sun")
      .withTransform(glm::vec3(0.0f), glm::vec3(0.0f))
      .withLight(Light::directional(direction))
      .build();
}

// How far a model of this mesh and scale is when it is `pixels` across
float distanceForPixels(Engine &engine, const GameEntity &entity, float pixels) {
  const Mesh &mesh = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(modelOf(engine, entity).meshHandle);
  const float pixelsPerUnit =
      0.5f * static_cast<float>(renderOf(engine).getRenderer().getRenderHeight()) / std::tan(glm::radians(30.0f));
  return 2.0f * mesh.getBoundsRadius() * engine.get<Transform>(entity.id()).scale.x * pixelsPerUnit / pixels;
}

struct Image {
  int width = 0, height = 0;
  std::vector<glm::vec3> pixels;
  // Whether a pixel is the model: not the background, which the corner has
  bool inside(size_t at) const {
    const glm::vec3 d = glm::abs(pixels[at] - pixels[0]);
    return d.x + d.y + d.z > 24.0f;
  }
};

Image readImage(const std::string &path) {
  Image image;
  SDL_Surface *loaded = SDL_LoadBMP(path.c_str());
  if (!loaded) {
    testing::context().fail("cannot read the screenshot " + path);
    return image;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (!rgba)
    return image;
  image.width = rgba->w;
  image.height = rgba->h;
  for (int y = 0; y < rgba->h; ++y)
    for (int x = 0; x < rgba->w; ++x) {
      const uint8_t *p = static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch + x * 4;
      image.pixels.emplace_back(p[0], p[1], p[2]);
    }
  SDL_DestroySurface(rgba);
  return image;
}

// Of two pictures of one model: the pixels in both silhouettes over the pixels in either, and how far apart the colors
// of the ones in both are
struct Likeness {
  float overlap = 0.0f, colorDifference = 0.0f, brightness = 0.0f;
  int pixels = 0;
};

Likeness compare(const Image &a, const Image &b) {
  Likeness result;
  int both = 0, either = 0;
  for (size_t i = 0; i < a.pixels.size() && i < b.pixels.size(); ++i) {
    const bool inA = a.inside(i), inB = b.inside(i);
    either += inA || inB;
    if (!inA || !inB)
      continue;
    ++both;
    const glm::vec3 d = glm::abs(a.pixels[i] - b.pixels[i]);
    result.colorDifference += (d.x + d.y + d.z) / 3.0f;
    result.brightness += (b.pixels[i].x + b.pixels[i].y + b.pixels[i].z) / 3.0f;
  }
  result.pixels = both;
  result.overlap = either ? static_cast<float>(both) / either : 0.0f;
  result.colorDifference /= std::max(both, 1);
  result.brightness /= std::max(both, 1);
  return result;
}
} // namespace

TEST_CASE(impostor_directions_and_places_on_the_map_agree) {
  for (int y = 0; y < Impostors::kViews; ++y)
    for (int x = 0; x < Impostors::kViews; ++x) {
      const glm::vec3 direction = Impostors::viewDirection(glm::vec2(x, y));
      CHECK_NEAR(glm::length(direction), 1.0f, 1e-5f);
      CHECK(direction.y >= -1e-5f); // the upper half only
      const glm::vec2 cell = Impostors::viewCell(direction);
      CHECK_NEAR(cell.x, float(x), 1e-3f);
      CHECK_NEAR(cell.y, float(y), 1e-3f);
    }
  // Straight up is the middle of the map; what looks from below is put on the horizon
  const glm::vec2 top = Impostors::viewCell(glm::vec3(0, 1, 0));
  CHECK_NEAR(top.x, 3.5f, 1e-4f);
  CHECK_NEAR(top.y, 3.5f, 1e-4f);
  const glm::vec2 below = Impostors::viewCell(glm::normalize(glm::vec3(1, -0.5f, 0))),
                  level = Impostors::viewCell(glm::vec3(1, 0, 0));
  CHECK_NEAR(below.x, level.x, 1e-4f);
  CHECK_NEAR(below.y, level.y, 1e-4f);
}

// A model turned, tilted, stretched and off the origin, seen from around it: its impostor covers what it covers, in its
// colors
TEST_CASE(impostor_looks_like_the_model_from_every_side) {
  auto ship = std::make_shared<GameEntity>();
  auto images = std::make_shared<std::vector<Image>>(2);
  const std::string dir = testing::tempDir("impostor_sides");
  steps.step(0, [&engine, ship]() {
    plainScene(engine);
    addSun(engine, glm::vec3(-0.4f, -1.0f, -0.5f));
    *ship = engine.create("Ship", Desc(kShip).at(3, 2, -5));
    Transform &transform = engine.get<Transform>(ship->id());
    transform.rotation = glm::vec3(0.0f, 35.0f, 12.0f);
    transform.scale = glm::vec3(1.0f, 1.4f, 1.2f);
    modelOf(engine, *ship).impostor = ImpostorMode::Yes;
  });
  const glm::vec3 sides[] = {
      {0, 0.15f, 1}, {1, 0.4f, 0.3f}, {-0.6f, 1.0f, -0.5f}, {0.1f, 1.0f, 0.05f}, {-1, 0.0f, 0.2f}};
  for (const glm::vec3 &side : sides) {
    steps.step(2, [&engine, ship, side]() {
      const float distance = distanceForPixels(engine, *ship, 55.0f); // 77 with its stretch: the limit is 86
      const glm::vec3 at = engine.get<Transform>(ship->id()).position;
      look(engine, at + glm::normalize(side) * distance, at);
      engine.graphics().setImpostors(true);
    });
    steps.step(5, [&engine, ship, dir]() {
      CHECK(modelOf(engine, *ship).drawnAsImpostor);
      engine.captureScreenshot(dir + "/on.bmp", 0.0f, false);
    });
    steps.step(2, [&engine]() { engine.graphics().setImpostors(false); });
    steps.step(3, [&engine, ship, dir]() {
      CHECK(!modelOf(engine, *ship).drawnAsImpostor);
      engine.captureScreenshot(dir + "/off.bmp", 0.0f, false);
    });
    steps.step(2, [dir]() {
      const Likeness likeness = compare(readImage(dir + "/on.bmp"), readImage(dir + "/off.bmp"));
      CHECK(likeness.pixels > 150);
      CHECK(likeness.overlap > 0.7f); // its thin wings are the hardest case; a solid shape is over 0.9
      CHECK(likeness.colorDifference < 25.0f);
      CHECK(likeness.brightness > 15.0f);
    });
  }
}

// It is lit where it is, not where its pictures were taken: with the light on the other side, the other side is bright
TEST_CASE(impostor_is_lit_by_the_scenes_lights) {
  auto ball = std::make_shared<GameEntity>();
  auto left = std::make_shared<float>(0.0f), right = std::make_shared<float>(0.0f);
  const std::string dir = testing::tempDir("impostor_lit");
  auto measure = [dir, left, right]() {
    const Image image = readImage(dir + "/a.bmp");
    *left = *right = 0.0f;
    for (int y = image.height / 2 - 4; y < image.height / 2 + 4; ++y)
      for (int x = 0; x < 8; ++x) {
        *left += image.pixels[size_t(y) * image.width + image.width / 2 - 20 + x].x / 64.0f;
        *right += image.pixels[size_t(y) * image.width + image.width / 2 + 12 + x].x / 64.0f;
      }
  };
  steps.step(0, [&engine, ball]() {
    plainScene(engine);
    addSun(engine, glm::vec3(1, 0, 0)); // from the left
    *ball = engine.create("Ball", Desc(kSphere).at(0, 0, -20));
    modelOf(engine, *ball).impostor = ImpostorMode::Yes;
  });
  steps.step(2, [&engine, ball]() {
    const float distance = distanceForPixels(engine, *ball, 60.0f);
    engine.get<Transform>(ball->id()).position = glm::vec3(0, 0, -distance);
    engine.get<Transform>(ball->id()).rotation = glm::vec3(0, 70, 0);
  });
  steps.step(5, [&engine, ball, dir]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    engine.captureScreenshot(dir + "/a.bmp", 0.0f, false);
  });
  steps.step(2, [&engine, measure, left, right]() {
    measure();
    CHECK(*left > *right + 40.0f);
    engine.get<Light>(engine.find("Sun").id()).direction = glm::vec3(-1, 0, 0);
  });
  steps.step(3, [&engine, dir]() { engine.captureScreenshot(dir + "/a.bmp", 0.0f, false); });
  steps.step(2, [measure, left, right]() {
    measure();
    CHECK(*right > *left + 40.0f);
  });
}

TEST_CASE(impostor_is_for_far_plain_models_only) {
  auto ball = std::make_shared<GameEntity>(), knight = std::make_shared<GameEntity>();
  steps.step(0, [&engine, ball, knight]() {
    plainScene(engine);
    *ball = engine.create("Ball", Desc(kSphere).at(0, 0, -5));
    *knight = engine.create("Knight", Desc(kKnight).at(0, 0, -60));
    modelOf(engine, *ball).impostor = modelOf(engine, *knight).impostor = ImpostorMode::Yes;
  });
  steps.step(6, [&engine, ball, knight]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor); // too near
    engine.get<Transform>(ball->id()).position = glm::vec3(0, 0, -distanceForPixels(engine, *ball, 50.0f));
    engine.get<Transform>(knight->id()).position = glm::vec3(0, 0, -distanceForPixels(engine, *knight, 20.0f));
  });
  steps.step(6, [&engine, ball, knight]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    CHECK(!modelOf(engine, *knight).drawnAsImpostor); // animated
    CHECK_EQ(renderOf(engine).impostorCount(), 1);
    CHECK_EQ(renderOf(engine).impostorAtlases(), 1);
    modelOf(engine, *ball).opacity = 0.5f;
    renderOf(engine).markBatchesDirty();
  });
  steps.step(3, [&engine, ball]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor); // see-through
    modelOf(engine, *ball).opacity = 1.0f;
    renderOf(engine).markBatchesDirty();
    modelOf(engine, *ball).lod = false;
  });
  steps.step(3, [&engine, ball]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor); // always at full detail
    modelOf(engine, *ball).lod = true;
  });
  steps.step(3, [&engine, ball]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    engine.graphics().setLodBias(0.0f);
  });
  steps.step(3, [&engine, ball]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor); // no levels of detail at all
    engine.graphics().setLodBias(1.0f);
    modelOf(engine, *ball).impostor = ImpostorMode::No;
  });
  steps.step(3, [&engine, ball]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor);
    modelOf(engine, *ball).impostor = ImpostorMode::Yes;
    engine.get<Transform>(ball->id()).position = glm::vec3(0, distanceForPixels(engine, *ball, 50.0f), -1);
    look(engine, glm::vec3(0.0f), glm::vec3(0, 1, -0.1f));
  });
  steps.step(3, [&engine, ball]() { CHECK(!modelOf(engine, *ball).drawnAsImpostor); }); // seen from right below
}

// A new color on a model means new pictures of it
TEST_CASE(impostor_follows_a_change_of_material) {
  auto ball = std::make_shared<GameEntity>();
  const std::string dir = testing::tempDir("impostor_material");
  steps.step(0, [&engine, ball]() {
    plainScene(engine);
    addSun(engine, glm::vec3(0, -0.3f, -1));
    *ball = engine.create("Ball", Desc(kSphere).at(0, 0, -20));
    ball->setColor(glm::vec3(1, 0, 0));
    modelOf(engine, *ball).impostor = ImpostorMode::Yes;
    engine.get<Transform>(ball->id()).position = glm::vec3(0, 0, -distanceForPixels(engine, *ball, 50.0f));
  });
  steps.step(5, [&engine, ball]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    ball->setColor(glm::vec3(0, 1, 0));
  });
  steps.step(5, [&engine, ball, dir]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    engine.captureScreenshot(dir + "/a.bmp", 0.0f, false);
  });
  steps.step(2, [dir]() {
    const Image image = readImage(dir + "/a.bmp");
    const glm::vec3 color = image.pixels[size_t(image.height / 2) * image.width + image.width / 2];
    CHECK(color.y > color.x + 60.0f);
  });
}

// The kinds were once told apart by this hash of the mesh and the materials, which two of them could share: the second
// got no pictures, and crashed the engine when the first one's materials were gone (an area streamed out). Each has its
// own.
TEST_CASE(impostor_kinds_that_hash_the_same_are_told_apart) {
  auto ball = std::make_shared<GameEntity>(), can = std::make_shared<GameEntity>();
  steps.step(0, [&engine, ball, can]() {
    plainScene(engine);
    addSun(engine, glm::vec3(0, -0.3f, -1));
    *ball = engine.create("Ball", Desc(kSphere).at(0, 0, -20));
    *can = engine.create("Can", Desc("models/cylinder/cylinder.obj").at(0, 0, -20));
    const auto oldKey = [](uint64_t mesh, uint64_t material) {
      const uint64_t key = mesh + 1;
      return key ^ (material + 0x9e3779b97f4a7c15ull + (key << 6) + (key >> 2));
    };
    ResourceSystem &resources = engine.getSystemManager().getSystem<ResourceSystem>();
    std::vector<uint32_t> made;
    for (int i = 0; i < 1000; ++i) {
      made.push_back(resources.createMaterial(resources.getMaterial(0).getShaderHandle()));
      resources.getMaterial(made.back()) = resources.getMaterial(0);
    }
    bool found = false;
    for (size_t i = 0; i < made.size() && !found; ++i)
      for (size_t j = 0; j < made.size() && !found; ++j)
        if (oldKey(modelOf(engine, *ball).meshHandle, made[i]) == oldKey(modelOf(engine, *can).meshHandle, made[j])) {
          modelOf(engine, *ball).materialHandles.assign(modelOf(engine, *ball).materialHandles.size(), made[i]);
          modelOf(engine, *can).materialHandles.assign(modelOf(engine, *can).materialHandles.size(), made[j]);
          found = true;
        }
    CHECK(found);
    CHECK_EQ(modelOf(engine, *ball).materialHandles.size(), size_t(1));
    CHECK_EQ(modelOf(engine, *can).materialHandles.size(), size_t(1));
    const float far = distanceForPixels(engine, *ball, 40.0f);
    for (const auto &[entity, x] : {std::pair(*ball, -4.0f), std::pair(*can, 4.0f)}) {
      modelOf(engine, entity).impostor = ImpostorMode::Yes;
      engine.get<Transform>(entity.id()).position = glm::vec3(x, 0, -far);
    }
  });
  steps.step(8, [&engine, ball, can]() {
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    CHECK(modelOf(engine, *can).drawnAsImpostor);
  });
}

// Left on Auto, one far ball is not worth pictures; a field of them is, and then costs two triangles each
TEST_CASE(impostor_auto_waits_for_enough_triangles) {
  steps.step(0, [&engine]() {
    plainScene(engine);
    engine.graphics().setMsaa(0);
    for (int i = 0; i < 200; ++i) {
      GameEntity ball = engine.create("Ball" + std::to_string(i), Desc(kSphere).at(0, 0, -5));
      const float distance = distanceForPixels(engine, ball, 60.0f);
      engine.get<Transform>(ball.id()).position =
          glm::vec3((i % 20 - 10) * 1.5f, (i / 20 - 9) * 1.5f, // below the eye: from far below, none is one
                    i == 0 ? -distance : -distance * 1.2f);
      if (i > 0)
        engine.getComponentManager().addInPlace<Hidden>(ball.id());
    }
  });
  steps.step(6, [&engine]() {
    CHECK_EQ(renderOf(engine).impostorCount(), 0);
    for (int i = 1; i < 200; ++i)
      engine.removeComponent<Hidden>(engine.find("Ball" + std::to_string(i)).id());
    renderOf(engine).markBatchesDirty();
  });
  steps.step(6, [&engine]() {
    CHECK_EQ(renderOf(engine).impostorCount(), 200);
    CHECK(statsOf(engine).triangles <= 400);
    CHECK(statsOf(engine).drawCalls < 5);
  });
}

TEST_CASE(impostor_choice_and_view_distance_are_saved_with_the_scene) {
  const std::string path = testing::tempDir("impostor_scene") + "/scene.json";
  engine.create("Auto", Desc(kSphere).at(0, 0, -5));
  modelOf(engine, engine.create("Yes", Desc(kSphere).at(0, 0, -5))).impostor = ImpostorMode::Yes;
  modelOf(engine, engine.create("No", Desc(kSphere).at(0, 0, -5))).impostor = ImpostorMode::No;
  engine.get<Camera>(engine.find("TestCamera").id()).viewDistance = 750.0f;
  CHECK(testing::saveWholeScene(engine, path));
  engine.loadScene(path);
  steps.until([&engine]() { return !engine.isLoadingScene(); }, "the scene to load", 300);
  steps.step(1, [&engine]() {
    CHECK(modelOf(engine, engine.find("Auto")).impostor == ImpostorMode::Auto);
    CHECK(modelOf(engine, engine.find("Yes")).impostor == ImpostorMode::Yes);
    CHECK(modelOf(engine, engine.find("No")).impostor == ImpostorMode::No);
    CHECK_NEAR(engine.get<Camera>(engine.find("TestCamera").id()).viewDistance, 750.0f, 1e-3f);
    CHECK_NEAR(engine.camera().viewDistance(), 750.0f, 1e-3f);
    engine.camera().setViewDistance(-5.0f); // ignored
    CHECK_NEAR(engine.camera().viewDistance(), 750.0f, 1e-3f);
  });
}

// Getting farther or nearer, its impostor fades in over the model and out again: both are drawn for a moment, with
// no hole. A cut to another view switches at once.
TEST_CASE(impostor_fades_over_the_model_and_back) {
  auto ball = std::make_shared<GameEntity>();
  const std::string dir = testing::tempDir("impostor_fade");
  auto place = [&engine, ball](float pixels) {
    engine.get<Transform>(ball->id()).position = glm::vec3(0, 0, -distanceForPixels(engine, *ball, pixels));
  };
  auto fade = [&engine, ball]() { return modelOf(engine, *ball).impostorFade; };
  steps.step(0, [&engine, ball, place]() {
    plainScene(engine);
    *ball = engine.create("Ball", Desc(kSphere));
    modelOf(engine, *ball).impostor = ImpostorMode::Yes;
    place(50.0f); // the pictures are taken
  });
  steps.step(6, [fade, place]() {
    CHECK_EQ(fade(), 1.0f); // something new: at once
    place(200.0f);
  });
  steps.step(3, [fade, place]() {
    CHECK_EQ(fade(), 0.0f);
    place(84.0f);
  });
  steps.step(8, [&engine, ball, fade, dir]() {
    CHECK(fade() > 0.2f && fade() < 0.8f);
    CHECK(modelOf(engine, *ball).drawnAsImpostor);
    CHECK_EQ(renderOf(engine).impostorCount(), 1);
    CHECK(statsOf(engine).triangles > 100); // the mesh too
    engine.captureScreenshot(dir + "/a.bmp", 0.0f, false);
  });
  steps.step(2, [dir]() {
    const Image image = readImage(dir + "/a.bmp");
    for (int y = image.height / 2 - 20; y < image.height / 2 + 20; ++y)
      for (int x = image.width / 2 - 20; x < image.width / 2 + 20; ++x)
        if (!image.inside(size_t(y) * image.width + x)) {
          testing::context().fail("a hole in the middle of the ball");
          return;
        }
  });
  steps.step(30, [&engine, fade, place]() {
    CHECK_EQ(fade(), 1.0f);
    CHECK_EQ(statsOf(engine).triangles, 2);
    place(105.0f);
  });
  steps.step(8, [&engine, ball, fade]() {
    CHECK(fade() > 0.2f && fade() < 0.8f);
    CHECK(!modelOf(engine, *ball).drawnAsImpostor);
  });
  steps.step(30, [&engine, fade]() {
    CHECK_EQ(fade(), 0.0f);
    CHECK_EQ(renderOf(engine).impostorCount(), 0);
  });
}

// Seen as its impostor or not, a model casts the same shadow: one that changed on the way would show
TEST_CASE(impostor_casts_the_shadow_of_the_model) {
  auto ball = std::make_shared<GameEntity>();
  auto shadows = std::make_shared<int>(0);
  steps.step(0, [&engine, ball]() {
    plainScene(engine);
    engine.setToggle(Toggle::Shadows, true);
    engine.entities()
        .create("ShadowSun")
        .withTransform(glm::vec3(0.0f), glm::vec3(0.0f))
        .withLight(Light::directional(glm::vec3(0.0f, -1.0f, -0.5f)))
        .build();
    *ball = engine.create("Ball", Desc(kSphere));
    modelOf(engine, *ball).impostor = ImpostorMode::Yes;
    engine.get<Transform>(ball->id()).position = glm::vec3(0, 0, -distanceForPixels(engine, *ball, 80.0f));
  });
  steps.step(60, [&engine, ball, shadows]() {
    CHECK_EQ(modelOf(engine, *ball).impostorFade, 1.0f);
    const Mesh &mesh = engine.getSystemManager().getSystem<ResourceSystem>().getMesh(modelOf(engine, *ball).meshHandle);
    CHECK(modelOf(engine, *ball).lodLevel < mesh.lodCount() - 1); // or there would be nothing to tell apart
    *shadows = renderOf(engine).getShadowTriangles();
    CHECK(*shadows > 0);
    modelOf(engine, *ball).impostor = ImpostorMode::No;
  });
  steps.step(6, [&engine, ball, shadows]() {
    CHECK(!modelOf(engine, *ball).drawnAsImpostor);
    CHECK_EQ(renderOf(engine).getShadowTriangles(), *shadows);
  });
}

// What the impostors are drawn with is drawn once with the scene, unseen, so that the driver does not compile it in the
// middle of play: once per scene settings, for scenes that may have impostors, and with nothing kept or shown
TEST_CASE(impostor_shaders_are_warmed_up_with_the_scene) {
  const std::string dir = testing::tempDir("impostor_warm");
  auto render = [&engine]() -> RenderSystem & { return renderOf(engine); };
  steps.step(0, [&engine]() {
    engine.setToggle(Toggle::Bloom, false);
    engine.create("Ball", Desc(kSphere).at(0, 1, 0)); // may become one, but alone it is not worth the pictures
  });
  steps.step(3, [&engine, render, dir]() {
    CHECK_EQ(render().impostorWarmUps(), uint64_t(0)); // made by code: no scene was prepared
    engine.captureScreenshot(dir + "/before.bmp");
  });
  steps.step(1, [&engine, render]() {
    engine.graphics().setLodBias(0.0f); // no impostors, nothing to warm up
    render().prepareSceneShaders(engine.getComponentManager(), engine.getSystemManager().getSystem<ResourceSystem>());
  });
  steps.step(2, [&engine, render]() {
    CHECK_EQ(render().impostorWarmUps(), uint64_t(0));
    engine.graphics().setLodBias(1.0f);
  });
  // The very frame that warms up, which must look the same
  steps.step(0, [&engine, dir]() { engine.captureScreenshot(dir + "/during.bmp"); });
  steps.step(3, [&engine, render]() {
    CHECK_EQ(render().impostorWarmUps(), uint64_t(1));
    CHECK_EQ(render().impostorCount(), 0);
    CHECK_EQ(render().impostorAtlases(), 0);
    CHECK(!glIsEnabled(GL_SCISSOR_TEST));
    CHECK_EQ(glGetError(), GLenum(GL_NO_ERROR));
    engine.graphics().setMsaa(engine.graphics().msaa() == 0 ? 2 : 0); // other targets, other code
  });
  steps.step(3, [render]() { CHECK_EQ(render().impostorWarmUps(), uint64_t(2)); });
  steps.step(1, [dir]() {
    const Picture before = readPicture(dir + "/before.bmp"), during = readPicture(dir + "/during.bmp");
    CHECK(!before.pixels.empty() && before.pixels == during.pixels);
  });
}
