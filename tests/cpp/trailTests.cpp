// Trails: the points an edge leaves, how they go, scene files and drawing. Most tests call TrailSystem::update
// themselves inside one frame, so a step's length is the test's choice and nothing else runs.

#include "components/camera.h"
#include "components/hitbox.h"
#include "components/trail.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "systems/trailSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <string>

namespace {
constexpr float kStep = 1.0f / 60.0f;

TrailSystem &trails(Engine &engine) { return engine.getSystemManager().getSystem<TrailSystem>(); }

// Moves it along X, a step at a time
void slide(Engine &engine, GameEntity &entity, int frames, float speed = 6.0f) {
  for (int i = 0; i < frames; ++i) {
    entity.setPosition(entity.position() + glm::vec3(speed * kStep, 0, 0));
    trails(engine).update(kStep);
  }
}

int count(const GameEntity &entity) { return static_cast<int>(entity.trail()->points.size()); }

int ribbons(const GameEntity &entity) {
  const std::vector<TrailPoint> &points = entity.trail()->points;
  return static_cast<int>(std::count_if(points.begin(), points.end(), [](const TrailPoint &p) { return p.first; }));
}

// The color (0 to 255) at the middle of the screenshot
glm::vec3 centerOf(const std::string &bmpPath) {
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return glm::vec3(-1.0f);
  }
  const uint8_t *pixel = static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2) * rgba->pitch + (rgba->w / 2) * 4;
  const glm::vec3 color(pixel[0], pixel[1], pixel[2]);
  SDL_DestroySurface(rgba);
  return color;
}

void look(Engine &engine, testing::Steps &steps, const std::string &file, std::function<void(glm::vec3)> check) {
  steps.step(3, [&engine, file] { engine.captureScreenshot(file, 0.0f, false); });
  steps.step(2, [file, check] { check(centerOf(file)); });
}
} // namespace

TEST_CASE(trail_follows_what_moves_and_fades) {
  GameEntity blade = engine.create("Blade");
  Trail &trail = *blade.addTrail();
  CHECK(blade.has("Trail"));
  trail.start = glm::vec3(0, 1, 0);
  trail.tip = glm::vec3(0, 2, 0);
  trail.lifetime = 0.5f;
  slide(engine, blade, 10);
  CHECK_EQ(count(blade), 10);
  CHECK_EQ(ribbons(blade), 1);
  CHECK_NEAR(trail.points.back().start, blade.position() + glm::vec3(0, 1, 0), 1e-4f);
  CHECK_NEAR(trail.points.back().tip, blade.position() + glm::vec3(0, 2, 0), 1e-4f);
  slide(engine, blade, 120);
  CHECK(count(blade) >= 29 && count(blade) <= 33); // no more than its lifetime holds
  trail.active = false;
  const int left = count(blade);
  slide(engine, blade, 10);
  CHECK(count(blade) < left && count(blade) > 0); // fades, no longer grows
  slide(engine, blade, 40);
  CHECK_EQ(count(blade), 0);
}

TEST_CASE(trail_standing_still_leaves_one_point_and_a_pause_none) {
  GameEntity blade = engine.create("Blade");
  blade.addTrail();
  for (int i = 0; i < 60; ++i)
    trails(engine).update(kStep);
  CHECK_EQ(count(blade), 1);
  slide(engine, blade, 20);
  for (int i = 0; i < 60; ++i) // stopped, still active: what it left fades all the same
    trails(engine).update(kStep);
  CHECK_EQ(count(blade), 1);
  slide(engine, blade, 5);
  const int before = count(blade);
  for (int i = 0; i < 60; ++i)
    trails(engine).update(0.0f);
  CHECK_EQ(count(blade), before);
}

TEST_CASE(trail_starts_another_ribbon) {
  GameEntity blade = engine.create("Blade");
  Trail &trail = *blade.addTrail();
  trail.lifetime = 10.0f;
  slide(engine, blade, 5);
  trail.active = false; // between two swings
  slide(engine, blade, 5);
  trail.active = true;
  slide(engine, blade, 5);
  CHECK_EQ(ribbons(blade), 2);
  blade.setPosition(glm::vec3(500, 0, 0)); // a jump is no movement
  slide(engine, blade, 5);
  CHECK_EQ(ribbons(blade), 3);
}

TEST_CASE(trail_teleport_leaves_nothing_behind) {
  GameEntity owner = engine.create("Owner"), blade = engine.create("Blade");
  blade.setParent(owner);
  blade.addTrail();
  owner.addTrail();
  slide(engine, blade, 5);
  slide(engine, owner, 5);
  CHECK(count(blade) > 0 && count(owner) > 0);
  owner.teleport(glm::vec3(3, 0, 0));
  CHECK_EQ(count(owner), 0);
  CHECK_EQ(count(blade), 0);
}

TEST_CASE(trail_takes_the_edge_of_the_hitbox) {
  GameEntity blade = engine.create("Blade");
  Hitbox hitbox;
  hitbox.start = glm::vec3(0, 0.4f, 0);
  hitbox.tip = glm::vec3(0, 1.4f, 0);
  engine.getComponentManager().addInPlace<Hitbox>(blade.id()) = hitbox;
  Trail *trail = blade.addTrail();
  CHECK_EQ(trail->start, hitbox.start);
  CHECK_EQ(trail->tip, hitbox.tip);
  trail->lifetime = 3.0f;
  CHECK_EQ(blade.addTrail()->lifetime, 3.0f); // the one it has, unchanged
  blade.removeTrail();
  CHECK(blade.trail() == nullptr);
}

TEST_CASE(trail_survives_bad_numbers) {
  GameEntity blade = engine.create("Blade");
  Trail &trail = *blade.addTrail();
  const float nan = std::numeric_limits<float>::quiet_NaN();
  trail.tip = glm::vec3(nan);
  slide(engine, blade, 5);
  CHECK_EQ(count(blade), 0);
  trail.tip = glm::vec3(0, 1, 0);
  trail.lifetime = nan;
  slide(engine, blade, 5);
  CHECK(count(blade) <= 1);
  trail.lifetime = 1e9f;
  slide(engine, blade, 5000);
  CHECK(count(blade) <= 2048);
}

TEST_CASE(trail_scene_keeps_it) {
  const std::string path = testing::tempDir("trail_scene") + "/scene.json";
  GameEntity blade = engine.create("Blade");
  Trail &trail = *blade.addTrail();
  trail.start = glm::vec3(1, 2, 3);
  trail.tip = glm::vec3(4, 5, 6);
  trail.lifetime = 0.75f;
  trail.startColor = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
  trail.endColor = glm::vec4(0.5f, 0.6f, 0.7f, 0.8f);
  trail.additive = false;
  trail.active = false;
  CHECK(testing::saveWholeScene(engine, path));
  steps.step(0, [&engine, path] { engine.loadScene(path); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene loads", 300);
  steps.step(1, [&engine] {
    const Trail *loaded = engine.find("Blade").trail();
    CHECK(loaded != nullptr);
    if (!loaded)
      return;
    CHECK_EQ(loaded->start, glm::vec3(1, 2, 3));
    CHECK_EQ(loaded->tip, glm::vec3(4, 5, 6));
    CHECK_EQ(loaded->lifetime, 0.75f);
    CHECK(loaded->startColor == glm::vec4(0.1f, 0.2f, 0.3f, 0.4f));
    CHECK(loaded->endColor == glm::vec4(0.5f, 0.6f, 0.7f, 0.8f));
    CHECK(!loaded->additive);
    CHECK(!loaded->active);
    CHECK(loaded->points.empty());
  });
}

// A wide ribbon across the middle of the view: glows over what is behind, covers it, and goes with the entity
TEST_CASE(trail_on_screen) {
  const std::string dir = testing::tempDir("trail_screen");
  engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0, 0, 8), glm::vec3(0));
  GameEntity blade = engine.create("Blade");
  Trail &trail = *blade.addTrail();
  trail.start = glm::vec3(0, -3, 0);
  trail.tip = glm::vec3(0, 3, 0);
  trail.lifetime = 50.0f;
  trail.startColor = trail.endColor = glm::vec4(0.5f, 0.0f, 0.0f, 1.0f);
  trail.active = false;
  auto background = std::make_shared<glm::vec3>(0.0f);
  Engine *game = &engine;
  look(engine, steps, dir + "/none.bmp", [=](glm::vec3 color) mutable {
    *background = color;
    blade.trail()->active = true;
    blade.setPosition(glm::vec3(-3, 0, 0));
    slide(*game, blade, 60);
    CHECK(blade.trail()->points.size() > 50);
  });
  look(engine, steps, dir + "/glows.bmp", [=](glm::vec3 color) mutable {
    CHECK(color.r > background->r + 20.0f);
    CHECK_NEAR(color.g, background->g, 4.0f);
    blade.trail()->additive = false;
  });
  look(engine, steps, dir + "/covers.bmp", [=](glm::vec3 color) mutable {
    CHECK(color.r > 20.0f);
    CHECK(color.g <= background->g);
    blade.setVisible(false);
  });
  look(engine, steps, dir + "/hidden.bmp", [=](glm::vec3 color) { CHECK_NEAR(color, *background, 3.0f); });
}
