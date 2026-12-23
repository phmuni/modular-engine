#pragma once
// Makes, ages and draws the ribbons of Trail components (components/trail.h).

#include "components/trail.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/renderer.h"
#include "rendering/resources/shader.h"
#include <optional>
#include <vector>

class TrailSystem : public BaseSystem {
public:
  explicit TrailSystem(ComponentManager &cm) : m_componentManager(cm) {}

  // After everything moved this frame, bones included. `deltaTime` is game time: at 0 nothing is left and nothing
  // fades.
  void update(float deltaTime);
  void clear(Entity entity); // the ribbon goes at once (a teleport), and the next point starts another
  bool anyVisible();         // whether draw has anything to
  // In the open pass, given `pass` (the address of its shaders::FrameData)
  void draw(Renderer &renderer, uint64_t pass);

private:
  ComponentManager &m_componentManager;
  std::optional<Shader> m_shader;               // made when first needed
  std::vector<shaders::TrailVertex> m_vertices; // kept, so that steady-state drawing does not allocate
};
