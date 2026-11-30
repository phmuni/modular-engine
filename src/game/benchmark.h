#pragma once
// Performance test of the final paper: a still frame of the example game (3 lights, ship, 12 invaders,
// 2 bullets, all untextured) with 100,000 particles.
// Records every frame time after a warm-up and writes a summary and a CSV, then closes the engine.

#include <glad/glad.h> // before SDL, for glGetString

#include "SDL3/SDL.h"
#include "components/particleEmitter.h"
#include "components/transform.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/particleSystem.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

struct BenchmarkOptions {
  float warmupSeconds = 15.0f; // longer than a particle lives, so the count is stable
  float measureSeconds = 60.0f;
  bool vsync = true;
  bool fullscreen = false;
  std::string output = "benchmark";
};

class Benchmark : public App {
  static constexpr int kParticles = 100000;

  BenchmarkOptions m_options;
  Entity m_emitter = -1;
  Uint64 m_start = 0;
  Uint64 m_previous = 0;
  std::vector<double> m_frameMs;
  bool m_done = false;

  void report(Engine &engine) {
    if (m_frameMs.empty())
      return;

    std::vector<double> sorted = m_frameMs;
    std::sort(sorted.begin(), sorted.end());
    double total = 0.0;
    for (double ms : m_frameMs)
      total += ms;
    const double mean = total / m_frameMs.size();
    double variance = 0.0;
    for (double ms : m_frameMs)
      variance += (ms - mean) * (ms - mean);
    const double deviation = std::sqrt(variance / m_frameMs.size());
    auto percentile = [&](double p) { return sorted[static_cast<size_t>(p * (sorted.size() - 1))]; };

    int width = 0, height = 0, interval = 0;
    SDL_GetWindowSizeInPixels(SDL_GL_GetCurrentWindow(), &width, &height);
    SDL_GL_GetSwapInterval(&interval);

    char text[1024];
    std::snprintf(text, sizeof(text),
                  "GPU: %s\nOpenGL: %s\nResolution: %dx%d\nVSync: %s\nParticles at the end: %zu\n"
                  "Frames: %zu in %.1f s\nAverage FPS: %.2f\n"
                  "Frame time (ms): mean %.3f, std dev %.3f, min %.3f, median %.3f, p95 %.3f, p99 %.3f, max %.3f\n",
                  reinterpret_cast<const char *>(glGetString(GL_RENDERER)),
                  reinterpret_cast<const char *>(glGetString(GL_VERSION)), width, height, interval ? "on" : "off",
                  engine.getOrThrow<ParticleEmitter>(m_emitter).particles.size(), m_frameMs.size(), total / 1000.0,
                  1000.0 / mean, mean, deviation, sorted.front(), percentile(0.5), percentile(0.95), percentile(0.99),
                  sorted.back());
    std::printf("%s", text);

    if (FILE *summary = std::fopen((m_options.output + ".txt").c_str(), "w")) {
      std::fputs(text, summary);
      std::fclose(summary);
    }
    if (FILE *csv = std::fopen((m_options.output + ".csv").c_str(), "w")) {
      std::fputs("frame,ms\n", csv);
      for (size_t i = 0; i < m_frameMs.size(); ++i)
        std::fprintf(csv, "%zu,%.4f\n", i, m_frameMs[i]);
      std::fclose(csv);
    }
  }

public:
  explicit Benchmark(BenchmarkOptions options) : m_options(std::move(options)) {}

  void setup(Engine &engine) override {
    engine.setState(Toggle::CameraMovement, false);
    engine.setState(Toggle::CursorLock, false);
    if (!SDL_GL_SetSwapInterval(m_options.vsync ? 1 : 0))
      std::printf("Could not change VSync: %s\n", SDL_GetError());
    if (m_options.fullscreen)
      SDL_SetWindowFullscreen(SDL_GL_GetCurrentWindow(), true);

    // A still frame of the example game: same camera, lights, models and starfield, but nothing moves.
    engine.createLightEntity("Sun", glm::vec3(0.0f), glm::vec3(-0.8f, -0.25f, 0.1f), glm::vec3(1.0f, 0.0f, 0.0f),
                             LightType::Directional, 1.4f, 0.0f, 0.0f);
    engine.createLightEntity("Fill", glm::vec3(0.0f), glm::vec3(0.8f, -0.22f, 0.15f), glm::vec3(0.0f, 0.0f, 1.0f),
                             LightType::Directional, 0.95f, 0.0f, 0.0f);
    engine.createLightEntity("Overhead", glm::vec3(0.0f, 12.0f, -15.0f), glm::vec3(0.0f, -1.0f, 0.5f),
                             glm::vec3(1.0f), LightType::Spot, 10.0f, glm::cos(glm::radians(80.0f)),
                             glm::cos(glm::radians(85.0f)));
    engine.createCameraEntity("Camera", glm::vec3(0.0f, 14.0f, 18.0f), 0.0f, -35.0f, 55.0f);

    engine.entities()
        .create("Player")
        .withModel("../assets/models/spaceship/spaceship.obj", glm::vec3(0.0f, 0.0f, 8.0f), glm::vec3(0.0f),
                   glm::vec3(1.4f, 0.6f, 1.4f))
        .withSolidColor(glm::vec3(0.8f))
        .build();

    // 12 invaders in two rows
    for (int i = 0; i < 12; ++i) {
      const int row = i / 6;
      const float x = (i % 6 - 2.5f) * 2.4f + (row == 0 ? -0.6f : 0.6f);
      const glm::vec3 position(x, std::sin(x * 0.4f) * 0.3f, -10.0f + row * 1.5f);
      const glm::vec3 color = glm::mix(glm::vec3(0.2f, 0.8f, 0.2f), glm::vec3(1.0f, 0.08f, 0.08f), row / 4.0f);
      engine.entities()
          .create("Invader")
          // the rotation the game gives a moving invader
          .withModel("../assets/models/alien/alien.glb", position, glm::vec3(0.0f, -90.0f, 0.0f),
                     glm::vec3(1.1f, 0.5f, 1.1f))
          .withSolidColor(color)
          .build();
    }

    // One bullet of each side
    engine.entities()
        .create("PlayerBullet")
        .withModel(EngineConfig::MODEL_BOX, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f), glm::vec3(0.12f, 0.12f, 1.2f))
        .withEmission(glm::vec3(0.15f, 1.0f, 0.75f), 7.0f)
        .build();
    engine.entities()
        .create("EnemyBullet")
        .withModel(EngineConfig::MODEL_BOX, glm::vec3(3.0f, 0.0f, -1.0f), glm::vec3(0.0f),
                   glm::vec3(0.22f, 0.22f, 0.70f))
        .withEmission(glm::vec3(1.0f, 0.18f, 0.08f), 7.0f)
        .build();

    m_emitter = engine.entities()
                    .create("Particles")
                    .withTransform(glm::vec3(0.0f, 7.0f, -40.0f), glm::vec3(0.0f), glm::vec3(1.0f))
                    .withComponent<ParticleEmitter>()
                    .build();
    auto &p = engine.getOrThrow<ParticleEmitter>(m_emitter);
    p.maxParticles = kParticles;
    p.particleLifetime = 9.0f;
    p.emitRate = 1.2f * kParticles / p.particleLifetime; // slightly above what keeps the pool full
    p.speed = 12.0f;
    p.speedVariance = 3.5f;
    p.size = 0.09f;
    p.sizeDecay = 0.0f;
    p.gravity = {0.0f, 0.0f, 0.0f};
    p.startColor = {0.85f, 0.85f, 1.0f, 0.9f};
    p.endColor = {0.85f, 0.85f, 1.0f, 0.0f};
    p.emitDirection = {0.0f, 0.0f, 1.0f};
    p.spread = 0.28f;
    p.additiveBlending = true;
  }

  void update(Engine &engine, float) override {
    const Uint64 now = SDL_GetPerformanceCounter();
    const double frequency = static_cast<double>(SDL_GetPerformanceFrequency());
    if (m_start == 0)
      m_start = m_previous = now;

    const double elapsed = (now - m_start) / frequency;
    const double frameMs = (now - m_previous) * 1000.0 / frequency;
    m_previous = now;

    if (m_done || elapsed < m_options.warmupSeconds)
      return;
    m_frameMs.push_back(frameMs);

    if (elapsed >= m_options.warmupSeconds + m_options.measureSeconds) {
      m_done = true;
      report(engine);
      SDL_Event quit{};
      quit.type = SDL_EVENT_QUIT;
      SDL_PushEvent(&quit);
    }
  }
};
