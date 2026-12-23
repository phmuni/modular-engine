#pragma once
// The game API for the physics world: rays and shapes against it, contacts, gravity and the collision layers. Lua's
// `physics` table is this class (see scripting/lua), reached from C++ as engine.physics(). Bodies come from RigidBody
// components and characters from CharacterController ones; what is about one of them (velocity, impulses, its joint)
// is on its handle, GameEntity.

#include "foundation/collisionLayers.h"
#include "foundation/ecs/componentManager.h"
#include "systems/physics/physicsSystem.h"
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <limits>
#include <optional>
#include <vector>

class Engine;

class GamePhysics {
public:
  explicit GamePhysics(Engine &engine) : m_engine(engine) {}

  // The nearest body along a ray; `accept` skips entities it returns false for, and only bodies on the layers in
  // `layerMask` (see CollisionLayers::maskOf) are hit. Characters are not hit: see QueryOptions.
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const std::function<bool(Entity)> &accept = nullptr,
                                uint32_t layerMask = CollisionLayers::kAllLayers) const;
  // The same with options: layers, entities to ignore, and `characters` to let the ray hit character controllers,
  // which it passes through by default
  std::optional<RayHit> raycast(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                const QueryOptions &options) const;
  // The nearest Collision box along a ray, which is not a physics body, within maxDistance, on the layers in
  // `layerMask` (all by default); see CollisionSystem::raycast
  std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                     const std::function<bool(Entity)> &accept = nullptr,
                                     uint32_t layerMask = CollisionLayers::kAllLayers) const;
  // The same with options: the layers and entities to ignore (`characters` does nothing here)
  std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance,
                                     const QueryOptions &options) const;
  // Only entities that have component T, e.g. raycastBoxes<Enemy>(muzzle, forward, 100.0f)
  template <typename T>
  std::optional<RayHit> raycastBoxes(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance) const {
    return raycastBoxes(origin, direction, maxDistance, [this](Entity entity) { return components().has<T>(entity); });
  }
  // The nearest triangle of a visible model or terrain along a ray, with the surface normal there (see ModelQueries);
  // `accept` skips entities it returns false for
  std::optional<RayHit> raycastModels(const glm::vec3 &origin, const glm::vec3 &direction,
                                      float maxDistance = std::numeric_limits<float>::max(),
                                      const std::function<bool(Entity)> &accept = nullptr) const;

  // The entities whose bodies overlap a sphere or a box (`rotation` in degrees, as a Transform's), each once; sensors
  // count. The options are the raycast's: layers, entities to ignore, and characters (left out by default).
  std::vector<Entity> overlapSphere(const glm::vec3 &center, float radius, const QueryOptions &options = {}) const;
  std::vector<Entity> overlapBox(const glm::vec3 &center, const glm::vec3 &halfExtents,
                                 const glm::vec3 &rotation = glm::vec3(0.0f), const QueryOptions &options = {}) const;
  // Sweeps a capsule (segment `fromStart..fromTip` at the start of the step to `toStart..toTip` at the end, `radius`
  // thick) across both translation and rotation, returning each hit entity once (earliest hit first) with its contact
  // point and surface normal.
  std::vector<RayHit> sweepCapsule(const glm::vec3 &fromStart, const glm::vec3 &fromTip, const glm::vec3 &toStart,
                                   const glm::vec3 &toTip, float radius, const QueryOptions &options = {}) const;

  // The pairs of bodies that started touching during the last update, those that stopped, and the joints that came
  // apart. Nothing is reported to have stopped for an entity destroyed while touching.
  const std::vector<PhysicsContact> &contacts() const;
  const std::vector<PhysicsContactEnd> &contactEnds() const;
  const std::vector<PhysicsJointBreak> &jointBreaks() const;
  // The contacts between an entity with component A and one with B, as fn(Entity, A &, Entity, B &), each pair once,
  // e.g. forEachContact<Player, Coin>; and the same for those that stopped touching
  template <typename A, typename B, typename Fn> void forEachContact(Fn &&fn) const {
    forEachPair<A, B>(contacts(), fn);
  }
  template <typename A, typename B, typename Fn> void forEachContactEnd(Fn &&fn) const {
    forEachPair<A, B>(contactEnds(), fn);
  }

  // The collision layers and which of them collide: the names bodies, characters and Collision boxes are put on
  // (RigidBody::layer, GameEntity::setLayer), the matrix, and the masks raycasts take. Set them up in `setup`; a Lua
  // project's project.json does it for you. See CollisionLayers.
  CollisionLayers &layers() const;

  glm::vec3 gravity() const;
  void setGravity(const glm::vec3 &gravity);
  // On (as the engine starts, except in --deterministic runs), dynamic bodies and characters show the simulation
  // between its last two steps, so they move smoothly at any frame rate. Off, each frame shows the last step as it is.
  void setInterpolation(bool on);
  bool interpolation() const;

private:
  PhysicsSystem &system() const;
  ComponentManager &components() const;

  // `pairs` by value: fn may create or destroy entities
  template <typename A, typename B, typename Pair, typename Fn>
  void forEachPair(std::vector<Pair> pairs, Fn &fn) const {
    ComponentManager &all = components();
    for (const Pair &pair : pairs) {
      if (A *a = all.tryGet<A>(pair.a)) {
        if (B *b = all.tryGet<B>(pair.b)) {
          fn(pair.a, *a, pair.b, *b);
          continue;
        }
      }
      if (A *a = all.tryGet<A>(pair.b))
        if (B *b = all.tryGet<B>(pair.a))
          fn(pair.b, *a, pair.a, *b);
    }
  }

  Engine &m_engine;
};
