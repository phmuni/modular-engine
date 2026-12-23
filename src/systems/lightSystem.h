#pragma once
// Light component and system for managing scene lights and choosing, each frame, the ones the renderer uses.

#include "components/light.h"
#include "foundation/core/config.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/clusteredLights.h"
#include "rendering/lightmaps.h"
#include <glm/glm.hpp>
#include <vector>

struct Transform;

// A point or spot light rendering a cube shadow map this frame
struct PointShadowCaster {
  Entity entity;
  int slot; // cube map slot in the renderer and the shader
  glm::vec3 position;
  float range; // Light::shadowRange
};

class LightSystem : public BaseSystem {
private:
  std::vector<Entity> m_lights;
  std::vector<PointShadowCaster> m_pointShadows;
  Entity m_slotOwners[EngineConfig::MAX_POINT_SHADOWS]; // the light each shadow slot was given to, -1 for none
  std::vector<GpuLight> m_directional;
  bool sunShines(ComponentManager &componentManager, const EntityManager *entityManager, Entity entity) const;
  std::vector<GpuLight> m_clustered;
  const Lightmaps *m_lightmaps = nullptr;
  float m_time = 0.0f;
  int m_candidates = 0; // point and spot lights that reach the view, before the cap

public:
  LightSystem() {
    for (Entity &owner : m_slotOwners)
      owner = -1;
  }
  ~LightSystem() = default;

  void createLight(Entity entity);
  void destroyLight(Entity entity);
  // The lights are the entities with a Light again, after the entities were replaced wholesale
  void rebuild(ComponentManager &componentManager);
  const std::vector<Entity> &getLights() const;

  // Chooses what one view uses, for the lit passes (clusteredLights.h) and the shadow passes:
  //  - directional lights: the first EngineConfig::MAX_DIRECTIONAL_LIGHTS, in creation order, with shadowSun() first
  //  - point and spot lights: those whose sphere of influence (lightRange) reaches the view's frustum (`frustumPlanes`,
  //    6 planes with inside >= 0; null for a view from everywhere, like a probe's capture); when there are more than
  //    lightingLimits().maxLights, the most important: brightness / distance to the camera squared (distance at least
  //    1)
  //  - shadows: of those, the lights with castShadows (up to `maxCasters`, when `shadowsEnabled`), ranked by the same
  //    importance; a light that already has a slot gets 1.5 times its score, so two lights of about the same rank do
  //    not swap slots (and redraw their cubes) with every move of the camera. A shadowed light keeps its slot while
  //    chosen.
  void collectLights(ComponentManager &componentManager, bool shadowsEnabled, int maxCasters, const glm::vec3 &viewPos,
                     const glm::vec4 *frustumPlanes, const EntityManager *entityManager = nullptr);
  // The baked lighting in use (or null): the lights it holds whole do not shine, and the others learn where their
  // baked shadows are
  void setLightmaps(const Lightmaps *lightmaps) { m_lightmaps = lightmaps; }
  // The moment, in seconds, that the lights' flickers are shown at
  void setTime(float seconds) { m_time = seconds; }
  bool shines(const Light &light, const Transform *transform) const;
  // The directional light that casts the sun shadow: of the directional lights that shine (not baked whole, not put
  // out; areas' and other additive scenes' never count) and have castShadows, the active scene's first, else the
  // first of one the running game made, else the Game layer's first. -1 when none has castShadows: no sun shadow.
  // collectLights puts it first among directionalLights(), the one the shaders shadow.
  Entity shadowSun(ComponentManager &componentManager, const EntityManager *entityManager) const;
  // Whether any directional light shines on the place (one of shadowSun's, castShadows or not)
  bool anySun(ComponentManager &componentManager, const EntityManager *entityManager) const;
  // What collectLights chose
  const std::vector<PointShadowCaster> &pointShadows() const { return m_pointShadows; }
  const std::vector<GpuLight> &directionalLights() const { return m_directional; }
  // Point and spot lights for the clusters, most important first
  const std::vector<GpuLight> &clusterLights() const { return m_clustered; }
  // Point and spot lights that reach the view (before the cap) and how many of them the clusters took
  int candidateLightCount() const { return m_candidates; }
  int visibleLightCount() const { return static_cast<int>(m_clustered.size()); }

  // A light's position in the world: Transform.position + R * light.position, R the Transform's rotation (the same
  // Euler order as the model matrix); the local offset as it is without a Transform
  static glm::vec3 worldPosition(const Light &light, const Transform *transform);
  // A light's direction in the world: R * light.direction (not normalized; the shaders and shadows normalize it)
  static glm::vec3 worldDirection(const Light &light, const Transform *transform);
};
