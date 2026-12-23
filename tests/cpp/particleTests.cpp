// Particles: emission, lifetimes, spawn shapes, motion, attraction, scene files and drawing. Most tests call
// ParticleSystem::update themselves inside one frame, so a step's length is the test's choice and nothing else runs.

#include "components/camera.h"
#include "components/gravityLens.h"
#include "components/particleEmitter.h"
#include "components/transform.h"
#include "describe.h"
#include "engine/engine.h"
#include "engine/gameTime.h"
#include "rendering/renderer.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace {
ParticleSystem &particles(Engine &engine) { return engine.getSystemManager().getSystem<ParticleSystem>(); }

// An emitter that only does what the test asks: no emission of its own, particles that stand still, keep their size and
// last long
ParticleEmitter &still(GameEntity &entity) {
  ParticleEmitter &emitter = *entity.addParticles();
  emitter.emitRate = 0.0f;
  emitter.particleLifetime = 1000.0f;
  emitter.speed = emitter.speedVariance = 0.0f;
  emitter.sizeDecay = 0.0f;
  emitter.gravity = glm::vec3(0.0f);
  emitter.spread = 0.0f;
  emitter.maxParticles = 1000;
  return emitter;
}

void run(Engine &engine, float seconds, float fps = 60.0f) {
  const int frames = static_cast<int>(std::lround(seconds * fps));
  for (int i = 0; i < frames; ++i)
    particles(engine).update(1.0f / fps);
}

int count(const ParticleEmitter &emitter) { return static_cast<int>(emitter.particles.size()); }

int drawn(Engine &engine) {
  return engine.getSystemManager().getSystem<RenderSystem>().getRenderer().getLastFrameStats().particles;
}

// The average color (0 to 255) of a few pixels at the middle of the screenshot, where the test camera looks
glm::vec3 centerOf(const std::string &bmpPath) {
  SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
  SDL_Surface *rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
  SDL_DestroySurface(loaded);
  if (!rgba) {
    testing::context().fail("cannot read the screenshot " + bmpPath);
    return glm::vec3(-1.0f);
  }
  glm::vec3 sum(0.0f);
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      const uint8_t *pixel =
          static_cast<const uint8_t *>(rgba->pixels) + (rgba->h / 2 + dy) * rgba->pitch + (rgba->w / 2 + dx) * 4;
      sum += glm::vec3(pixel[0], pixel[1], pixel[2]);
    }
  SDL_DestroySurface(rgba);
  return sum / 9.0f;
}

// Adds steps that take a screenshot and hand its middle to `check`
void look(Engine &engine, testing::Steps &steps, const std::string &file, std::function<void(glm::vec3)> check) {
  steps.step(3, [&engine, file] { engine.captureScreenshot(file, 0.0f, false); });
  steps.step(2, [file, check] { check(centerOf(file)); });
}

void aim(Engine &engine) {
  engine.get<Camera>(engine.find("TestCamera").id()).lookAt(glm::vec3(0.0f, 0.0f, 8.0f), glm::vec3(0.0f));
}
} // namespace

// ---- Emission and lifetime

TEST_CASE(particles_emit_at_the_rate_at_any_frame_rate) {
  for (float fps : {30.0f, 60.0f, 144.0f, 1000.0f}) {
    GameEntity fx = engine.create("Fx");
    ParticleEmitter &emitter = still(fx);
    emitter.emitRate = 50.0f;
    run(engine, 2.0f, fps);
    CHECK_NEAR(float(count(emitter)), 100.0f, 1.0f);
    fx.destroy();
  }
}

TEST_CASE(particles_inactive_emits_nothing_and_lets_the_rest_live) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emitRate = 60.0f;
  run(engine, 0.5f);
  const int made = count(emitter);
  CHECK(made >= 29);
  emitter.active = false;
  run(engine, 1.0f);
  CHECK_EQ(count(emitter), made);
  // The time it was off is not owed when it comes back
  emitter.active = true;
  run(engine, 0.5f);
  CHECK_NEAR(float(count(emitter)), float(made + 30), 1.0f);
}

TEST_CASE(particles_die_after_their_lifetime) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.particleLifetime = 1.0f; // each within 20% of it
  fx.burst(200);
  for (const Particle &particle : emitter.particles)
    CHECK(particle.maxLife >= 0.8f && particle.maxLife <= 1.2f);
  run(engine, 0.75f);
  CHECK_EQ(count(emitter), 200);
  run(engine, 0.25f); // half way through the spread of lifetimes: some, not all
  CHECK(count(emitter) > 0 && count(emitter) < 200);
  run(engine, 0.3f);
  CHECK_EQ(count(emitter), 0);
}

TEST_CASE(particles_no_lifetime_never_lives) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.particleLifetime = 0.0f;
  emitter.emitRate = 60.0f;
  run(engine, 1.0f);
  CHECK_EQ(count(emitter), 0);
}

TEST_CASE(particles_full_emitter_refills_as_they_die) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emitRate = 100.0f;
  emitter.particleLifetime = 1.0f;
  emitter.maxParticles = 20;
  for (int i = 0; i < 300; ++i) {
    particles(engine).update(1.0f / 60.0f);
    CHECK(count(emitter) <= 20);
  }
  CHECK(count(emitter) >= 15); // full but for the ones that just died
  emitter.maxParticles = 0;
  CHECK_EQ(particles(engine).burst(fx.id(), 5), 0);
  emitter.maxParticles = -3;
  CHECK_EQ(particles(engine).burst(fx.id(), 5), 0);
  emitter.maxParticles = 1000;
  CHECK_EQ(particles(engine).burst(fx.id(), -5), 0);
}

TEST_CASE(particles_emitters_are_independent) {
  GameEntity a = engine.create("A"), b = engine.create("B");
  still(a).emitRate = 60.0f;
  still(b).emitRate = 30.0f;
  run(engine, 1.0f);
  CHECK_NEAR(float(count(*a.particles())), 60.0f, 1.0f);
  CHECK_NEAR(float(count(*b.particles())), 30.0f, 1.0f);
  a.clearParticles();
  CHECK_EQ(count(*a.particles()), 0);
  CHECK(count(*b.particles()) > 0);
  a.destroy();
  run(engine, 1.0f);
  CHECK_NEAR(float(count(*b.particles())), 60.0f, 1.0f);
}

// ---- Where they start and which way they go

TEST_CASE(particles_cone_follows_the_direction) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.speed = 3.0f;
  emitter.emitDirection = glm::vec3(5.0f, 0.0f, 0.0f); // any length: only where it points counts
  fx.burst(50);
  for (const Particle &particle : emitter.particles)
    CHECK_NEAR(particle.velocity, glm::vec3(3.0f, 0.0f, 0.0f), 1e-4f);

  fx.clearParticles();
  emitter.emitDirection = glm::vec3(0.0f); // none: up
  fx.burst(1);
  CHECK_EQ(count(emitter), 1);
  CHECK_NEAR(emitter.particles.front().velocity, glm::vec3(0.0f, 3.0f, 0.0f), 1e-4f);

  fx.clearParticles();
  emitter.spread = 0.5f;
  emitter.speedVariance = 1.0f;
  fx.burst(300);
  float slowest = 10.0f, fastest = 0.0f, widest = 1.0f;
  for (const Particle &particle : emitter.particles) {
    const float speed = glm::length(particle.velocity);
    CHECK(speed >= 1.999f && speed <= 4.001f);
    CHECK(particle.velocity.y > 0.0f);
    slowest = std::min(slowest, speed);
    fastest = std::max(fastest, speed);
    widest = std::min(widest, particle.velocity.y / speed);
  }
  CHECK(slowest < 2.2f && fastest > 3.8f); // the whole range is used
  CHECK(widest < 0.95f);                   // and they do spread
}

TEST_CASE(particles_sphere_fills_it_or_covers_its_surface) {
  GameEntity fx = engine.create("Fx", Desc().at(10.0f, 0.0f, 0.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.emissionShape = EmissionShape::Sphere;
  emitter.sphereRadius = 2.0f;
  emitter.speed = 1.0f;
  const glm::vec3 center(10.0f, 0.0f, 0.0f);
  fx.burst(500);
  int inner = 0;
  glm::vec3 low(100.0f), high(-100.0f);
  for (const Particle &particle : emitter.particles) {
    const glm::vec3 out = particle.position - center;
    CHECK(glm::length(out) <= 2.001f);
    inner += glm::length(out) < 1.0f;
    CHECK_NEAR(particle.velocity, glm::normalize(out), 1e-2f); // outward
    low = glm::min(low, out);
    high = glm::max(high, out);
  }
  CHECK(inner > 30 && inner < 100); // even by volume: an eighth of it is within half the radius
  CHECK(std::max({low.x, low.y, low.z}) < -1.5f && std::min({high.x, high.y, high.z}) > 1.5f);

  fx.clearParticles();
  emitter.sphereSurfaceOnly = true;
  fx.burst(100);
  for (const Particle &particle : emitter.particles)
    CHECK_NEAR(glm::length(particle.position - center), 2.0f, 1e-3f);
}

TEST_CASE(particles_ring_is_a_flat_annulus) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emissionShape = EmissionShape::Ring;
  emitter.ringInnerRadius = 3.0f;
  emitter.ringOuterRadius = 5.0f;
  emitter.ringThickness = 0.5f;
  fx.burst(400);
  float nearest = 100.0f, farthest = 0.0f, highest = 0.0f;
  for (const Particle &particle : emitter.particles) {
    const float radius = glm::length(glm::vec2(particle.position.x, particle.position.z));
    CHECK(radius >= 2.999f && radius <= 5.001f);
    CHECK(std::fabs(particle.position.y) <= 0.501f);
    nearest = std::min(nearest, radius);
    farthest = std::max(farthest, radius);
    highest = std::max(highest, particle.position.y);
  }
  CHECK(nearest < 3.2f && farthest > 4.8f && highest > 0.4f);

  // Radii the wrong way around: the outer one gives way
  fx.clearParticles();
  emitter.ringOuterRadius = 1.0f;
  fx.burst(20);
  for (const Particle &particle : emitter.particles)
    CHECK_NEAR(glm::length(glm::vec2(particle.position.x, particle.position.z)), 3.0f, 1e-3f);
}

TEST_CASE(particles_box_fills_its_extents) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emissionShape = EmissionShape::Box;
  emitter.boxHalfExtents = glm::vec3(1.0f, 2.0f, 3.0f);
  fx.burst(500);
  glm::vec3 low(100.0f), high(-100.0f);
  for (const Particle &particle : emitter.particles) {
    low = glm::min(low, particle.position);
    high = glm::max(high, particle.position);
  }
  CHECK_NEAR(low, glm::vec3(-1.0f, -2.0f, -3.0f), 0.2f);
  CHECK_NEAR(high, glm::vec3(1.0f, 2.0f, 3.0f), 0.2f);
  for (int axis = 0; axis < 3; ++axis)
    CHECK(low[axis] >= -emitter.boxHalfExtents[axis] && high[axis] <= emitter.boxHalfExtents[axis]);
}

// New particles start where the emitter is now; the ones already out stay in the world where they were
TEST_CASE(particles_stay_behind_a_moving_emitter) {
  GameEntity fx = engine.create("Fx", Desc().at(1.0f, 2.0f, 3.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.offset = glm::vec3(0.0f, 1.0f, 0.0f);
  fx.burst(1);
  engine.get<Transform>(fx.id()).position = glm::vec3(-5.0f, 0.0f, 0.0f);
  run(engine, 0.5f);
  fx.burst(1);
  CHECK_EQ(count(emitter), 2);
  if (count(emitter) != 2)
    return;
  CHECK_NEAR(emitter.particles[0].position, glm::vec3(1.0f, 3.0f, 3.0f), 1e-4f);
  CHECK_NEAR(emitter.particles[1].position, glm::vec3(-5.0f, 1.0f, 0.0f), 1e-4f);
}

// ---- How they change

TEST_CASE(particles_fall_with_gravity) {
  for (float fps : {30.0f, 144.0f}) {
    GameEntity fx = engine.create("Fx");
    ParticleEmitter &emitter = still(fx);
    emitter.gravity = glm::vec3(0.0f, -10.0f, 0.0f);
    emitter.speed = 4.0f;
    emitter.emitDirection = glm::vec3(1.0f, 0.0f, 0.0f);
    fx.burst(1);
    run(engine, 1.0f, fps);
    CHECK_NEAR(emitter.particles.front().velocity, glm::vec3(4.0f, -10.0f, 0.0f), 0.01f);
    CHECK_NEAR(emitter.particles.front().position, glm::vec3(4.0f, -5.0f, 0.0f), 0.2f); // up to a step off
    fx.destroy();
  }
}

TEST_CASE(particles_fade_from_the_start_color_to_the_end_color) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.particleLifetime = 1.0f;
  emitter.startColor = glm::vec4(1.0f, 0.0f, 0.5f, 1.0f);
  emitter.endColor = glm::vec4(0.0f, 1.0f, 0.5f, 0.0f);
  fx.burst(20);
  run(engine, 0.5f);
  CHECK_EQ(count(emitter), 20);
  for (const Particle &particle : emitter.particles) {
    const float age = 0.5f / particle.maxLife;
    CHECK_NEAR(particle.color.r, 1.0f - age, 0.01f);
    CHECK_NEAR(particle.color.g, age, 0.01f);
    CHECK_NEAR(particle.color.b, 0.5f, 0.01f);
    CHECK_NEAR(particle.color.a, 1.0f - age, 0.01f);
  }
}

TEST_CASE(particles_shrink_with_size_decay) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.size = 2.0f;
  fx.burst(50);
  for (const Particle &particle : emitter.particles)
    CHECK(particle.size >= 1.399f && particle.size <= 2.601f); // within 30%
  const float before = emitter.particles.front().size;
  run(engine, 1.0f);
  CHECK_EQ(emitter.particles.front().size, before); // none: as they were
  emitter.sizeDecay = 1.0f;
  run(engine, 1.0f);
  CHECK_NEAR(emitter.particles.front().size, before * std::exp(-1.0f), before * 0.01f);
  emitter.sizeDecay = 500.0f; // more than all of it in a step: never negative
  run(engine, 0.1f);
  CHECK_NEAR(emitter.particles.front().size, 0.001f, 1e-5f);
}

// ---- Attraction

TEST_CASE(particles_attract_pulls_toward_the_point) {
  GameEntity fx = engine.create("Fx", Desc().at(10.0f, 0.0f, 0.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.attractMode = true;
  emitter.attractStrength = 4.0f;
  emitter.gravity = glm::vec3(0.0f, -100.0f, 0.0f); // not for particles that are attracted
  emitter.attractPoint = glm::vec3(0.0f);
  fx.burst(1);
  run(engine, 1.0f / 60.0f);
  // strength / distance^2, for one step
  CHECK_NEAR(emitter.particles.front().velocity, glm::vec3(-0.04f / 60.0f, 0.0f, 0.0f), 1e-5f);

  // Relative: from the entity
  fx.clearParticles();
  emitter.attractPointRelative = true;
  emitter.attractPoint = glm::vec3(0.0f, 2.0f, 0.0f);
  fx.burst(1);
  run(engine, 1.0f / 60.0f);
  CHECK_NEAR(emitter.particles.front().velocity, glm::vec3(0.0f, 1.0f / 60.0f, 0.0f), 1e-5f);
}

TEST_CASE(particles_friction_slows_the_same_at_any_frame_rate) {
  for (float fps : {30.0f, 144.0f}) {
    GameEntity fx = engine.create("Fx");
    ParticleEmitter &emitter = still(fx);
    emitter.attractMode = true; // friction is part of it
    emitter.friction = 1.0f;
    emitter.speed = 10.0f;
    fx.burst(1);
    run(engine, 1.0f, fps);
    CHECK_NEAR(emitter.particles.front().velocity.y, 10.0f * std::exp(-1.0f), 0.01f);
    fx.destroy();
  }
}

TEST_CASE(particles_at_the_center_die_or_are_recycled) {
  GameEntity fx = engine.create("Fx", Desc().at(0.5f, 0.0f, 0.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.attractMode = true;
  emitter.resetRadius = 1.0f;
  emitter.colorRadius = 6.0f;
  emitter.enableRecycling = false;
  fx.burst(10);
  run(engine, 1.0f / 60.0f);
  CHECK_EQ(count(emitter), 0);

  emitter.enableRecycling = true;
  fx.burst(10);
  for (Particle &particle : emitter.particles)
    particle.life = 1.0f; // of 800 or more: recycled ones get the whole of it again
  run(engine, 1.0f / 60.0f);
  CHECK_EQ(count(emitter), 10);
  for (const Particle &particle : emitter.particles) {
    CHECK_NEAR(glm::length(particle.position), 6.0f, 0.05f); // a ring at the color radius
    CHECK_EQ(particle.life, particle.maxLife);
  }

  // Just outside the radius that resets when the color radius is inside it
  emitter.colorRadius = 0.5f;
  fx.clearParticles();
  fx.burst(10);
  run(engine, 1.0f / 60.0f);
  for (const Particle &particle : emitter.particles)
    CHECK_NEAR(glm::length(particle.position), 2.0f, 0.05f);
}

TEST_CASE(particles_emitted_tangentially_orbit) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emissionShape = EmissionShape::Ring;
  emitter.ringInnerRadius = emitter.ringOuterRadius = 5.0f;
  emitter.attractMode = true;
  emitter.attractStrength = 125.0f;
  emitter.emitTangentially = true;
  emitter.tangentStrength = 1.0f;
  fx.burst(20);
  for (const Particle &particle : emitter.particles) {
    CHECK_NEAR(glm::length(particle.velocity), 5.0f, 0.01f); // sqrt(strength / radius)
    CHECK_NEAR(glm::dot(particle.velocity, particle.position), 0.0f, 0.01f);
  }
  run(engine, 2.0f * 3.14159f, 60.0f); // once around
  for (const Particle &particle : emitter.particles)
    CHECK_NEAR(glm::length(particle.position), 5.0f, 0.25f);
}

TEST_CASE(particles_colored_by_distance) {
  GameEntity fx = engine.create("Fx", Desc().at(2.0f, 0.0f, 0.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.distBasedColor = true;
  emitter.colorRadius = 4.0f;
  emitter.startColor = glm::vec4(1.0f); // at the radius and beyond
  emitter.endColor = glm::vec4(0.0f);   // at the point
  fx.burst(1);
  run(engine, 1.0f / 60.0f);
  CHECK_NEAR(emitter.particles.front().color.r, 0.5f, 0.01f);

  // No radius, with a particle right on the point: still a color, not 0/0
  emitter.colorRadius = 0.0f;
  emitter.attractPoint = glm::vec3(2.0f, 0.0f, 0.0f);
  run(engine, 1.0f / 60.0f);
  CHECK_EQ(emitter.particles.front().color.r, 0.0f);
}

// ---- With the rest of the engine

TEST_CASE(particles_stand_still_while_paused) {
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.emitRate = 600.0f;
  emitter.speed = 1.0f;
  Engine *game = &engine;
  auto mark = std::make_shared<int>(0);
  auto where = std::make_shared<glm::vec3>(0.0f);
  auto note = [&emitter, mark, where] {
    *mark = count(emitter);
    CHECK(*mark > 0);
    *where = *mark ? emitter.particles.front().position : glm::vec3(0.0f);
  };
  auto same = [&emitter, mark, where] {
    CHECK_EQ(count(emitter), *mark);
    CHECK(!emitter.particles.empty() && emitter.particles.front().position == *where);
  };
  steps.step(10, [game] { game->time().setScale(0.0f); });
  steps.step(2, note);
  steps.step(10, [=] {
    same();
    game->time().setScale(1.0f);
  });
  steps.step(5, [=, &emitter] {
    CHECK(count(emitter) > *mark);
    CHECK(emitter.particles.front().position != *where);
    game->setToggle(Toggle::Paused, true);
  });
  steps.step(2, note);
  steps.step(10, [=] {
    same();
    game->setToggle(Toggle::Paused, false);
  });
  steps.step(5, [=, &emitter] { CHECK(count(emitter) > *mark); });
}

TEST_CASE(particles_scene_keeps_the_emitter) {
  const std::string path = testing::tempDir("particles_scene") + "/scene.json";
  GameEntity fx = engine.create("Fx", Desc().at(1.0f, 2.0f, 3.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.emitRate = 33.0f;
  emitter.emissionShape = EmissionShape::Ring;
  emitter.ringOuterRadius = 7.0f;
  emitter.startColor = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
  emitter.offset = glm::vec3(0.0f, 5.0f, 0.0f);
  emitter.maxParticles = 77;
  emitter.active = false;
  emitter.additiveBlending = false;
  emitter.attractPoint = glm::vec3(9.0f, 8.0f, 7.0f);
  emitter.friction = 0.25f;
  fx.burst(5);
  CHECK(testing::saveWholeScene(engine, path));
  steps.step(0, [&engine, path] { engine.loadScene(path); });
  steps.until([&engine] { return !engine.isLoadingScene(); }, "the scene loads", 300);
  steps.step(1, [&engine] {
    const ParticleEmitter *loaded = engine.find("Fx").particles();
    CHECK(loaded != nullptr);
    if (!loaded)
      return;
    CHECK_EQ(loaded->emitRate, 33.0f);
    CHECK_EQ(loaded->emissionShape, EmissionShape::Ring);
    CHECK_EQ(loaded->ringOuterRadius, 7.0f);
    CHECK(loaded->startColor == glm::vec4(0.1f, 0.2f, 0.3f, 0.4f));
    CHECK_EQ(loaded->offset, glm::vec3(0.0f, 5.0f, 0.0f));
    CHECK_EQ(loaded->maxParticles, 77);
    CHECK(!loaded->active);
    CHECK(!loaded->additiveBlending);
    CHECK_EQ(loaded->attractPoint, glm::vec3(9.0f, 8.0f, 7.0f));
    CHECK_EQ(loaded->friction, 0.25f);
    CHECK(loaded->particles.empty()); // the ones in the air are not part of the scene
  });
}

TEST_CASE(particles_drawn_count) {
  GameEntity fx = engine.create("Fx");
  still(fx);
  fx.burst(40);
  GameEntity other = engine.create("Other");
  still(other).additiveBlending = false;
  other.burst(10);
  Engine *game = &engine;
  steps.step(3, [=]() mutable {
    CHECK_EQ(drawn(*game), 50);
    fx.setVisible(false); // hidden as the rest of the entity is; its particles go on living
  });
  steps.step(3, [=]() mutable {
    CHECK_EQ(drawn(*game), 10);
    CHECK_EQ(count(*fx.particles()), 40);
    fx.setVisible(true);
  });
  steps.step(3, [=]() mutable {
    CHECK_EQ(drawn(*game), 50);
    fx.destroy();
  });
  steps.step(3, [=]() mutable {
    CHECK_EQ(drawn(*game), 10);
    other.clearParticles();
  });
  steps.step(3, [=] { CHECK_EQ(drawn(*game), 0); });
}

// Two particles of one color on each other: additive blending sums them, alpha blending covers one with the other
TEST_CASE(particles_blending_on_screen) {
  const std::string dir = testing::tempDir("particles_blending");
  aim(engine);
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.size = 4.0f; // well over a pixel even at 30% less
  emitter.startColor = emitter.endColor = glm::vec4(0.3f, 0.0f, 0.0f, 1.0f);
  auto background = std::make_shared<glm::vec3>(0.0f);
  look(engine, steps, dir + "/none.bmp", [=](glm::vec3 color) mutable {
    *background = color;
    fx.burst(1);
  });
  look(engine, steps, dir + "/one.bmp", [=](glm::vec3 color) mutable {
    CHECK_NEAR(color.r, background->r + 0.3f * 255.0f, 4.0f);
    CHECK_NEAR(color.g, background->g, 2.0f);
    fx.burst(1);
  });
  look(engine, steps, dir + "/additive.bmp", [=](glm::vec3 color) {
    CHECK_NEAR(color.r, background->r + 0.6f * 255.0f, 4.0f);
    fx.particles()->additiveBlending = false;
  });
  look(engine, steps, dir + "/alpha.bmp", [=](glm::vec3 color) mutable {
    CHECK_NEAR(color.r, 0.3f * 255.0f, 4.0f); // the particle's own color, whatever is behind
    CHECK_NEAR(color.g, 0.0f, 2.0f);
    fx.setVisible(false);
  });
  look(engine, steps, dir + "/hidden.bmp", [=](glm::vec3 color) { CHECK_NEAR(color, *background, 2.0f); });
}

TEST_CASE(particles_hide_behind_objects) {
  const std::string dir = testing::tempDir("particles_depth");
  aim(engine);
  engine.create("Wall", Desc("box").at(0.0f, 0.0f, 2.0f).size(6, 6, 0.2f).color(0.0f, 0.0f, 0.0f));
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.size = 2.0f;
  emitter.startColor = emitter.endColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
  fx.burst(1);
  Engine *game = &engine;
  look(engine, steps, dir + "/behind.bmp", [=](glm::vec3 color) {
    CHECK(color.r < 100.0f);
    game->get<Transform>(game->find("Wall").id()).position.z = -2.0f;
  });
  look(engine, steps, dir + "/front.bmp", [](glm::vec3 color) { CHECK(color.r > 240.0f); });
}

TEST_CASE(particles_fade_out_in_fog) {
  const std::string dir = testing::tempDir("particles_fog");
  aim(engine);
  Fog fog;
  fog.enabled = true;
  fog.matchSky = false;
  fog.mode = FogMode::Linear;
  fog.color = glm::vec3(0.0f);
  fog.start = 2.0f;
  fog.finish = 6.0f; // the particle is 8 away
  engine.graphics().setFog(fog);
  GameEntity fx = engine.create("Fx");
  ParticleEmitter &emitter = still(fx);
  emitter.size = 4.0f;
  emitter.startColor = emitter.endColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
  fx.burst(1);
  Engine *game = &engine;
  look(engine, steps, dir + "/lost.bmp", [=](glm::vec3 color) {
    CHECK(color.r < 100.0f);
    Fog thin = fog;
    thin.start = 20.0f;
    thin.finish = 40.0f;
    game->graphics().setFog(thin);
  });
  look(engine, steps, dir + "/near.bmp", [](glm::vec3 color) { CHECK(color.r > 240.0f); });
}

// The first visible lens bends the particles behind it; a hidden one bends nothing
TEST_CASE(particles_gravity_lens_bends_them_away) {
  const std::string path = testing::tempDir("particles_lens") + "/bent.bmp";
  aim(engine);
  Engine *game = &engine;
  const Entity lens =
      engine.entities().create("Lens").withTransform(glm::vec3(0.0f)).withComponent<GravityLens>(1.0f).build();
  // Almost right behind the lens: its two images are bent far to the sides, so the middle, where it would be, is empty
  GameEntity fx = engine.create("Fx", Desc().at(0.05f, 0.0f, -8.0f));
  ParticleEmitter &emitter = still(fx);
  emitter.size = 1.0f;
  emitter.startColor = emitter.endColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
  fx.burst(1);
  look(engine, steps, path, [](glm::vec3 color) { CHECK(color.r < 100.0f); });
  steps.step(0, [game, lens] { game->entity(lens).setVisible(false); });
  look(engine, steps, path + "2.bmp", [](glm::vec3 color) { CHECK(color.r > 240.0f); });
}

// With nothing to draw over it the scene goes to the screen in one pass: the same picture as by way of the display
// target, which particles draw into. Those that come later are still hidden by what is in front of them.
TEST_CASE(particles_change_nothing_in_the_picture_around_them) {
  auto emitter = std::make_shared<GameEntity>();
  const std::string dir = testing::tempDir("particles_picture");
  steps.step(0, [&engine, emitter]() {
    engine.setWindowSize(641, 359);
    Camera &camera = engine.get<Camera>(engine.find("TestCamera").id());
    camera.lookAt(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    GameEntity ball = engine.create("Ball", Desc("models/sphere/sphere.obj").at(0, 0, -5));
    ball.setColor(glm::vec3(0.2f, 0.4f, 0.8f));
    ball.setEmission(glm::vec3(1.0f, 0.5f, 0.2f), 3.0f); // for the bloom
    *emitter = engine.create("Emitter");
    still(*emitter);
  });
  steps.step(4, [&engine, dir]() { engine.captureScreenshot(dir + "/alone.bmp", 0.0f, false); });
  steps.step(2, [&engine, emitter]() {
    CHECK(!particles(engine).anyVisible());
    Particle particle;
    particle.position = glm::vec3(0.0f, 0.0f, -20.0f); // behind the ball
    particle.life = particle.maxLife = 1000.0f;
    particle.size = 0.5f;
    engine.get<ParticleEmitter>(emitter->id()).particles.push_back(particle);
    CHECK(particles(engine).anyVisible());
  });
  steps.step(3, [&engine, dir]() {
    CHECK_EQ(drawn(engine), 1);
    engine.captureScreenshot(dir + "/particle.bmp", 0.0f, false);
  });
  steps.step(2, [dir]() {
    SDL_Surface *images[2];
    const char *names[] = {"/alone.bmp", "/particle.bmp"};
    for (int i = 0; i < 2; ++i) {
      SDL_Surface *loaded = SDL_LoadBMP((dir + names[i]).c_str());
      images[i] = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
      SDL_DestroySurface(loaded);
    }
    CHECK(images[0] && images[1]);
    if (images[0] && images[1]) {
      CHECK_EQ(images[0]->w, images[1]->w);
      CHECK_EQ(images[0]->h, images[1]->h);
      int worst = 0, brightest = 0;
      for (int y = 0; y < std::min(images[0]->h, images[1]->h); ++y)
        for (int x = 0; x < std::min(images[0]->w, images[1]->w) * 4; ++x) {
          const int a = static_cast<uint8_t *>(images[0]->pixels)[y * images[0]->pitch + x];
          const int b = static_cast<uint8_t *>(images[1]->pixels)[y * images[1]->pitch + x];
          worst = std::max(worst, std::abs(a - b));
          brightest = std::max(brightest, x % 4 == 3 ? 0 : a);
        }
      CHECK(worst <= 2);
      CHECK(brightest > 200);
    }
    SDL_DestroySurface(images[0]);
    SDL_DestroySurface(images[1]);
  });
}
