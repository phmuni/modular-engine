#pragma once
// Particle emitter system for creating and managing particle systems.

#include "components/particleEmitter.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/renderer.h"
#include <vector>

class ParticleSystem : public BaseSystem {
public:
  ParticleSystem(ComponentManager &cm) : m_componentManager(cm) {}
  ~ParticleSystem() = default;

  void setShaderHandle(uint32_t handle) { m_shaderHandle = handle; }

  void update(float deltaTime);
  // Emits `count` particles of an entity's emitter right now, whether it is active or not (an inactive emitter that
  // bursts is the one-shot effect: explosions, sparks). Stops at the emitter's maxParticles; returns how many it made.
  int burst(Entity entity, int count);
  // Removes every particle of the entity's emitter at once
  void clear(Entity entity);
  bool anyVisible(); // whether render has anything to draw
  void render(SystemManager &systemManager);

private:
  ComponentManager &m_componentManager;
  uint32_t m_shaderHandle = 0;
  std::vector<ParticleVertex> m_additiveVertices;
  std::vector<ParticleVertex> m_alphaVertices;

  void emitParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, float deltaTime);
  // Makes `count` particles (fewer when the emitter is full)
  int spawnParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, int count);
  void updateParticles(ParticleEmitter &emitter, Entity entity, float deltaTime);
};
