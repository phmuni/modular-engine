#pragma once
// Particle emitter system for creating and managing particle systems.

#include "components/particleEmitter.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/renderer.h"
#include "rendering/resources/shader.h"
#include <optional>

class ParticleSystem : public BaseSystem {
public:
  ParticleSystem(ComponentManager &cm) : m_componentManager(cm) {}
  ~ParticleSystem() = default;

  void update(float deltaTime);
  // Emits `count` particles of an entity's emitter right now, whether it is active or not (an inactive emitter that
  // bursts is the one-shot effect: explosions, sparks). Stops at the emitter's maxParticles; returns how many it made.
  int burst(Entity entity, int count);
  // Removes every particle of the entity's emitter at once
  void clear(Entity entity);
  bool anyVisible(); // whether draw has anything to
  // In the open pass, given `pass` (the address of its shaders::FrameData). `scale`: how large the picture is, 1 being
  // the size particles are measured in.
  void draw(Renderer &renderer, uint64_t pass, float scale);

private:
  ComponentManager &m_componentManager;
  std::optional<Shader> m_shader; // made when first needed

  void emitParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, float deltaTime);
  // Makes `count` particles (fewer when the emitter is full)
  int spawnParticles(ParticleEmitter &emitter, Entity entity, const glm::vec3 &origin, int count);
  void updateParticles(ParticleEmitter &emitter, Entity entity, float deltaTime);
};
