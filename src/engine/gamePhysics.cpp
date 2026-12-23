// The game API for the physics world: see gamePhysics.h.

#include "engine/gamePhysics.h"

#include "engine/engine.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

PhysicsSystem &GamePhysics::system() const { return m_engine.physicsSystem(); }
ComponentManager &GamePhysics::components() const { return m_engine.m_componentManager; }
CollisionLayers &GamePhysics::layers() const { return m_engine.m_layers; }

std::optional<RayHit> GamePhysics::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const std::function<bool(Entity)> &accept, uint32_t layerMask) const {
  return system().raycast(origin, direction, maxDistance, accept, layerMask);
}

std::optional<RayHit> GamePhysics::raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                           const QueryOptions &options) const {
  return system().raycast(origin, direction, maxDistance, options);
}

std::optional<RayHit> GamePhysics::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                                const std::function<bool(Entity)> &accept, uint32_t layerMask) const {
  return m_engine.getSystemManager().getSystem<CollisionSystem>().raycast(origin, direction, maxDistance, components(),
                                                                          accept, layerMask);
}

std::optional<RayHit> GamePhysics::raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                                const QueryOptions &options) const {
  return raycastBoxes(
      origin, direction, maxDistance, [&options](Entity entity) { return options.accepts(entity); }, options.layerMask);
}

std::optional<RayHit> GamePhysics::raycastModels(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                                 const std::function<bool(Entity)> &accept) const {
  const ModelQueries queries(components(), m_engine.getSystemManager().getSystem<ResourceSystem>(),
                             m_engine.getSystemManager().getSystem<TransformSystem>());
  if (auto hit = queries.raycast(origin, direction, maxDistance, accept)) {
    RayHit result{hit->entity, hit->distance, hit->point, hit->normal};
    result.submesh = hit->submesh;
    return result;
  }
  return std::nullopt;
}

std::vector<Entity> GamePhysics::overlapSphere(const glm::vec3 &center, float radius,
                                               const QueryOptions &options) const {
  return system().overlapSphere(center, radius, options);
}

std::vector<Entity> GamePhysics::overlapBox(const glm::vec3 &center, const glm::vec3 &halfExtents,
                                            const glm::vec3 &rotation, const QueryOptions &options) const {
  return system().overlapBox(center, halfExtents, rotation, options);
}

std::vector<RayHit> GamePhysics::sweepCapsule(const glm::vec3 &fromStart, const glm::vec3 &fromTip,
                                              const glm::vec3 &toStart, const glm::vec3 &toTip, float radius,
                                              const QueryOptions &options) const {
  return system().sweepCapsule(fromStart, fromTip, toStart, toTip, radius, options);
}

const std::vector<PhysicsContact> &GamePhysics::contacts() const { return system().getContacts(); }
const std::vector<PhysicsContactEnd> &GamePhysics::contactEnds() const { return system().getContactEnds(); }
const std::vector<PhysicsJointBreak> &GamePhysics::jointBreaks() const { return system().getJointBreaks(); }

glm::vec3 GamePhysics::gravity() const { return system().getGravity(); }
void GamePhysics::setGravity(const glm::vec3 &gravity) { system().setGravity(gravity); }
void GamePhysics::setInterpolation(bool on) { system().setInterpolation(on); }
bool GamePhysics::interpolation() const { return system().interpolation(); }
