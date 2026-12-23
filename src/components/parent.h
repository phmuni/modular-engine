#pragma once
// Makes an entity follow another one: a wheel on a car, a lamp on a post, a weapon in a hand.
//
// The entity's Transform stays its place in the world, so everything that reads Transforms works on children as on
// any entity. Each frame the TransformSystem sets it to the parent's transform combined with `local`, the child's
// position, rotation and scale relative to the parent. Either side can be changed: moving the child's Transform (the
// editor's gizmo, game code placing it in the world) updates `local`; changing `local` moves the child.
//
// Set it with GameEntity::setParent (or EntityBuilder::withParent), not by adding the component: those keep the child
// where it is, refuse loops, and fill in the bookkeeping below. Destroying a parent destroys its children.

#include "components/transform.h"
#include "foundation/ecs/entityManager.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <string>

// Options for attaching an entity to a skeleton bone (GameEntity::attachTo, GameEntity::attachTo)
struct AttachOptions {
  glm::vec3 offset{0.0f};   // relative to the bone
  glm::vec3 rotation{0.0f}; // degrees, Y-X-Z
  std::optional<glm::vec3> scale;
  bool keepWorld = false; // true: keep its current place in the world instead of snapping to the bone
};

struct Parent {
  Entity entity = -1;
  std::string bone; // skeleton node of `entity`'s Model (empty: follows `entity` itself)
  Transform local;  // relative to the parent (or to `bone`, when `bone` is not empty)

  // What the TransformSystem last wrote, to tell which side changed since
  Transform lastWorld;
  Transform lastLocal;
  Transform lastParent;
  glm::mat4 lastAnchor{1.0f};
  bool wasBone = false;
  int cachedNode = -2; // -2: not looked up yet, -1: missing, >= 0: node in Skeleton::nodes
  uint32_t cachedMesh = 0;
  std::string cachedBone;
  bool warnedMissingBone = false;
};
