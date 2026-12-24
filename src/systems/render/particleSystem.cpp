
// Particle system implementation for managing particle emitters, updating particle states, and rendering them.

#include "systems/render/particleSystem.h"
#include "components/gravityLens.h"
#include "components/hidden.h"
#include "components/transform.h"
#include "foundation/random.h"
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <random>

namespace {
std::mt19937 &rng = Random::generator();
std::uniform_real_distribution<float> dist01(0.0f, 1.0f);
std::uniform_real_distribution<float> distSym(-1.0f, 1.0f);

glm::vec3 safeNormalize(const glm::vec3 &v, const glm::vec3 &fallback = glm::vec3(0.0f, 1.0f, 0.0f)) {
  float len = glm::length(v);
  if (len < 0.0001f)
    return fallback;
  return v / len;
}

// More than any effect needs; a script's typo (1e9) would otherwise allocate gigabytes
constexpr int kMaxParticlesPerEmitter = 100000;

glm::vec3 randomUnitVector() {
  float z = distSym(rng);
  float a = dist01(rng) * glm::two_pi<float>();
  float r = std::sqrt(glm::max(0.0f, 1.0f - z * z));
  return glm::vec3(r * std::cos(a), z, r * std::sin(a));
}

glm::vec3 randomSpreadDirection(const glm::vec3 &baseDir, float spread) {
  glm::vec3 randomOffset(distSym(rng), distSym(rng), distSym(rng));
  return safeNormalize(baseDir + randomOffset * spread, baseDir);
}
} // namespace

void ParticleSystem::emitParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, float deltaTime) {
  if (!emitter.active)
    return;

  emitter.emitAccumulator += emitter.emitRate * deltaTime;
  // Never more than an emitter can hold (a huge rate or a NaN would not fit an int)
  if (!(emitter.emitAccumulator >= 0.0f))
    emitter.emitAccumulator = 0.0f;
  emitter.emitAccumulator = std::min(emitter.emitAccumulator, static_cast<float>(kMaxParticlesPerEmitter) + 1.0f);
  int toEmit = static_cast<int>(emitter.emitAccumulator);
  emitter.emitAccumulator -= static_cast<float>(toEmit);

  spawnParticles(emitter, entity, origin, toEmit);
}

int ParticleSystem::spawnParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, int toEmit) {
  int available = std::min(emitter.maxParticles, kMaxParticlesPerEmitter) - static_cast<int>(emitter.particles.size());
  toEmit = std::max(std::min(toEmit, available), 0);

  glm::vec3 worldAttractPoint = emitter.attractPoint;
  if (emitter.attractPointRelative) {
    auto *transform = m_componentManager.tryGet<Transform>(entity);
    if (transform) {
      worldAttractPoint += transform->position;
    }
  }

  for (int i = 0; i < toEmit; ++i) {
    Particle p;

    glm::vec3 spawnPos = origin;
    glm::vec3 emitDir = safeNormalize(emitter.emitDirection);

    switch (emitter.emissionShape) {
    case EmissionShape::Cone: {
      emitDir = randomSpreadDirection(emitDir, emitter.spread);
      break;
    }
    case EmissionShape::Sphere: {
      glm::vec3 unit = randomUnitVector();
      float radius = glm::max(emitter.sphereRadius, 0.0f);
      float radial = emitter.sphereSurfaceOnly ? radius : radius * std::cbrt(dist01(rng));
      spawnPos = origin + unit * radial;
      emitDir = unit;
      break;
    }
    case EmissionShape::Ring: {
      float inner = glm::max(emitter.ringInnerRadius, 0.0f);
      float outer = glm::max(emitter.ringOuterRadius, inner);
      // sqrt keeps the density uniform over the annulus area
      float radial = std::sqrt(glm::mix(inner * inner, outer * outer, dist01(rng)));
      float angle = dist01(rng) * glm::two_pi<float>();
      glm::vec3 unit(std::cos(angle), 0.0f, std::sin(angle));
      spawnPos = origin + unit * radial + glm::vec3(0.0f, distSym(rng) * emitter.ringThickness, 0.0f);
      emitDir = unit;
      break;
    }
    case EmissionShape::Box: {
      glm::vec3 e(glm::max(emitter.boxHalfExtents.x, 0.0f), glm::max(emitter.boxHalfExtents.y, 0.0f),
                  glm::max(emitter.boxHalfExtents.z, 0.0f));
      spawnPos += glm::vec3(distSym(rng) * e.x, distSym(rng) * e.y, distSym(rng) * e.z);
      emitDir = randomSpreadDirection(emitDir, emitter.spread);
      break;
    }
    }

    p.position = spawnPos;

    if (emitter.emitTangentially && emitter.attractMode) {
      glm::vec3 toCenter = worldAttractPoint - p.position;
      float d = glm::length(toCenter);

      glm::vec3 inward = toCenter / (d + 0.0001f);
      glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
      // Straight above or below the center (or on it) the tangent is any sideways direction
      glm::vec3 tangDir = safeNormalize(glm::cross(inward, up), glm::vec3(1.0f, 0.0f, 0.0f));

      float orbSpeed = glm::sqrt(glm::max(emitter.attractStrength, 0.0f) / glm::max(d, 0.0001f));
      float variance = 1.0f + distSym(rng) * emitter.tangentVariance;
      p.velocity = tangDir * (orbSpeed * emitter.tangentStrength * variance);

    } else {
      float speed = emitter.speed + distSym(rng) * emitter.speedVariance;
      p.velocity = emitDir * speed;
    }

    p.maxLife = emitter.particleLifetime + distSym(rng) * emitter.particleLifetime * 0.2f;
    p.life = p.maxLife;
    p.size = emitter.size + distSym(rng) * emitter.size * 0.3f;
    p.color = emitter.startColor;

    emitter.particles.push_back(p);
  }
  return toEmit;
}

int ParticleSystem::burst(Entity entity, int count) {
  auto *emitter = m_componentManager.tryGet<ParticleEmitter>(entity);
  if (!emitter)
    return 0;
  auto *transform = m_componentManager.tryGet<Transform>(entity);
  const glm::vec3 origin = (transform ? transform->position : glm::vec3(0.0f)) + emitter->offset;
  return spawnParticles(*emitter, entity, origin, count);
}

void ParticleSystem::clear(Entity entity) {
  if (auto *emitter = m_componentManager.tryGet<ParticleEmitter>(entity)) {
    emitter->particles.clear();
    emitter->emitAccumulator = 0.0f;
  }
}

void ParticleSystem::updateParticles(ParticleEmitter &emitter, Entity entity, float deltaTime) {
  glm::vec3 worldAttractPoint = emitter.attractPoint;
  if (emitter.attractPointRelative) {
    auto *transform = m_componentManager.tryGet<Transform>(entity);
    if (transform) {
      worldAttractPoint += transform->position;
    }
  }

  // Constant for the whole frame; computing it per particle made expf a hotspot
  const float frictionFactor = std::exp(-emitter.friction * deltaTime);

  for (auto &p : emitter.particles) {
    p.life -= deltaTime;

    glm::vec3 toCenter = worldAttractPoint - p.position;
    float distSq = glm::dot(toCenter, toCenter);
    float dist = glm::sqrt(distSq);

    if (emitter.attractMode) {
      if (dist > 0.0001f) {
        glm::vec3 inward = toCenter / dist;

        float softening = 0.0001f;
        float gravityForce = emitter.attractStrength / (distSq + softening);

        p.velocity += inward * gravityForce * deltaTime;
      }

      p.velocity *= frictionFactor;

      if (dist < emitter.resetRadius) {
        if (emitter.enableRecycling && emitter.resetRadius > 0.0f && emitter.maxParticles > 0) {
          float angle = dist01(rng) * glm::two_pi<float>();

          float spawnRadius = glm::max(emitter.colorRadius, emitter.resetRadius + 1.0f);

          glm::vec3 relPos =
              glm::vec3(std::cos(angle) * spawnRadius, distSym(rng) * 0.1f, std::sin(angle) * spawnRadius);
          p.position = worldAttractPoint + relPos;

          glm::vec3 inwardRecycle = glm::normalize(relPos);
          glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
          glm::vec3 tangDir = glm::normalize(glm::cross(inwardRecycle, up));

          float orbSpeed = glm::sqrt(glm::max(emitter.attractStrength, 0.0f) / spawnRadius);

          p.velocity = tangDir * orbSpeed * emitter.tangentStrength;

          p.life = p.maxLife;
          p.size = emitter.size;
        } else {

          p.life = 0.0f;
          p.velocity = glm::vec3(0.0f);
        }
      }
    } else {
      p.velocity += emitter.gravity * deltaTime;
    }

    p.position += p.velocity * deltaTime;

    if (emitter.distBasedColor) {
      float distUpdated = glm::length(worldAttractPoint - p.position);
      float t = glm::clamp(distUpdated / glm::max(emitter.colorRadius, 0.0001f), 0.0f, 1.0f);
      p.color = glm::mix(emitter.endColor, emitter.startColor, t);
    } else {
      float t = 1.0f - (p.life / p.maxLife);
      p.color = glm::mix(emitter.startColor, emitter.endColor, t);
    }

    if (emitter.sizeDecay != 0.0f) {
      p.size *= (1.0f - emitter.sizeDecay * deltaTime);
      p.size = glm::max(p.size, 0.001f);
    }
  }

  emitter.particles.erase(std::remove_if(emitter.particles.begin(), emitter.particles.end(),
                                         [](const Particle &p) { return !(p.life > 0.0f); }), // NaN too
                          emitter.particles.end());
}

void ParticleSystem::update(float deltaTime) {
  m_componentManager.forEachComponent<ParticleEmitter>([&](Entity entity, ParticleEmitter &emitter) {
    auto *transform = m_componentManager.tryGet<Transform>(entity);
    glm::vec3 origin = (transform ? transform->position : glm::vec3(0.0f)) + emitter.offset;

    emitParticles(emitter, entity, origin, deltaTime);
    updateParticles(emitter, entity, deltaTime);
  });
}

bool ParticleSystem::anyVisible() {
  bool any = false;
  m_componentManager.forEachComponent<ParticleEmitter>([&](Entity entity, ParticleEmitter &emitter) {
    any = any || (!emitter.particles.empty() && !m_componentManager.has<Hidden>(entity));
  });
  return any;
}

void ParticleSystem::draw(Renderer &renderer, uint64_t pass, float scale) {
  if (!m_shader)
    m_shader.emplace("particle.vert", "particle.frag");
  if (!m_shader->isValid())
    return;
  shaders::ParticlePush push;
  push.pass = pass;
  push.scale = scale;

  // The first visible GravityLens bends every particle behind it; each particle then has two images
  uint32_t images = 1;
  m_componentManager.forEachComponent<GravityLens>([&](Entity entity, GravityLens &lens) {
    const auto *transform = m_componentManager.tryGet<Transform>(entity);
    if (images == 2 || !transform || m_componentManager.has<Hidden>(entity) || !(lens.schwarzschildRadius > 0.0f))
      return;
    images = 2;
    push.lensPosition = transform->position;
    push.lensRadius = lens.schwarzschildRadius;
    push.lensMaxMagnification = lens.maxMagnification;
  });

  gpu::setCulling(false);
  for (const bool additive : {true, false}) {
    // (hidden: not drawn, as the rest of the entity; its particles live on)
    const auto shown = [&](Entity entity, const ParticleEmitter &emitter) {
      return emitter.additiveBlending == additive && !m_componentManager.has<Hidden>(entity);
    };
    size_t most = 0, count = 0;
    m_componentManager.forEachComponent<ParticleEmitter>([&](Entity entity, ParticleEmitter &emitter) {
      most += shown(entity, emitter) ? emitter.particles.size() : 0;
    });
    if (most == 0)
      continue;
    const gpu::Slice slice = gpu::allocate(most * sizeof(shaders::Particle));
    auto *particles = static_cast<shaders::Particle *>(slice.data);
    if (!particles)
      return;
    m_componentManager.forEachComponent<ParticleEmitter>([&](Entity entity, ParticleEmitter &emitter) {
      if (shown(entity, emitter))
        for (const auto &particle : emitter.particles)
          if (particle.life > 0.0f)
            particles[count++] = {particle.position, particle.color, particle.size};
    });
    if (count == 0)
      continue;
    push.particles = slice.address;
    push.count = static_cast<int>(count);
    m_shader->use(additive ? gpu::Blend::Add : gpu::Blend::Alpha, false, gpu::Topology::TriangleStrip);
    gpu::push(push);
    gpu::draw(4, static_cast<uint32_t>(count) * images); // a square each
    renderer.countDraw();
    renderer.countParticles(static_cast<int>(count));
  }
  gpu::setCulling(true);
}
