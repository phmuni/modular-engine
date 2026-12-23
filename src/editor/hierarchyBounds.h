#pragma once
// The box of an entity and everything below it, for the tools that place, frame and resize whole objects.

#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>

class ComponentManager;
class SystemManager;
class TransformSystem;

// Whether a model is part of what `root` is: the root's own, or a shown one below it (a hidden proxy is neither boxed
// nor collided)
bool isHierarchyPart(ComponentManager &componentManager, TransformSystem &transformSystem, Entity entity, Entity root);

// The box in the root's own frame before its scale: its model, its descendants' models (a character's mesh, its sword)
// and, with `withCapsule`, its CharacterController's capsule, which is what stands on the ground. False when there is
// none of those.
bool hierarchyBounds(SystemManager &systemManager, ComponentManager &componentManager, Entity root,
                     glm::vec3 &boundsMin, glm::vec3 &boundsMax, bool withCapsule = true);
