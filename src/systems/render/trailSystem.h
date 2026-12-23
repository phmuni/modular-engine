#pragma once
// Makes, ages and draws the ribbons of Trail components (components/trail.h).

#include "components/trail.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/renderer.h"
#include <vector>

class TrailSystem : public BaseSystem {
public:
  explicit TrailSystem(ComponentManager &cm) : m_componentManager(cm) {}

  void setShaderHandle(uint32_t handle) { m_shaderHandle = handle; }

  // After everything moved this frame, bones included. `deltaTime` is game time: at 0 nothing is left and nothing
  // fades.
  void update(float deltaTime);
  void clear(Entity entity); // the ribbon goes at once (a teleport), and the next point starts another
  bool anyVisible();         // whether render has anything to draw
  void render(SystemManager &systemManager);

private:
  ComponentManager &m_componentManager;
  uint32_t m_shaderHandle = 0;
  std::vector<ParticleVertex> m_additiveVertices;
  std::vector<ParticleVertex> m_alphaVertices;
};
