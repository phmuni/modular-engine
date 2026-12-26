#pragma once
// Model matrices from Transforms, and the parent/child hierarchy (see components/parent.h).

#include "components/parent.h"
#include "components/transform.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include "foundation/ecs/systemManager.h"
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <string_view>
#include <vector>

class AnimationSystem;
class ResourceSystem;

class TransformSystem : public BaseSystem {
public:
  TransformSystem() = default;
  // Lets setParent keep a child in the scene of its parent (see below)
  void setEntityManager(EntityManager &entityManager) { m_entityManager = &entityManager; }
  // Lets bone sockets read the skeleton and current pose of an animated parent
  void setAnimationSystems(ResourceSystem &resourceSystem, AnimationSystem &animationSystem) {
    m_resourceSystem = &resourceSystem;
    m_animationSystem = &animationSystem;
  }
  static glm::mat4 calculateModelMatrix(const Transform &transform);
  // The other way: position, rotation (in the same Y, X, Z order) and scale of a matrix. A parent scaled unevenly
  // and rotated can make a child's matrix skewed, which a Transform cannot hold; the closest one comes back.
  static Transform decompose(const glm::mat4 &matrix);
  // A rotation as a Transform's angles (degrees, the same Y, X, Z order). At a pitch of +-90 degrees the yaw and the
  // roll turn around the same axis (gimbal lock) and only their sum counts: the roll is 0 there, instead of a split
  // made of float noise (0.194 where 0 was meant). Rounded to 0.001 degrees, so 15 reads 15, not 14.99997.
  static glm::vec3 eulerDegrees(const glm::quat &rotation);

  // Places every child at its parent's transform combined with its local one, parents before their children. A
  // child whose Transform was moved since the last call keeps that place, and its local transform follows instead.
  void updateHierarchy(ComponentManager &componentManager);
  // Places entities attached to bones (and their descendants) after the AnimationSystem posed the skeletons this frame.
  void updateBoneAttachments(ComponentManager &componentManager);

  // Makes `child` follow `parent` (-1: follow nothing), keeping its place in the world. False, with a warning, when
  // `parent` is the child itself or one of its descendants, or either has no Transform. A child belongs to its
  // parent's scene (additive scenes): parenting under an entity of another scene moves the child and everything
  // below it there. Entities the game created (not in any scene) stay as they are.
  bool setParent(ComponentManager &componentManager, Entity child, Entity parent);
  // Makes `child` follow a bone (`bone`) of `target`'s skeleton (or of the first animated model under `target`),
  // snapping to the bone (plus `options.offset` and `options.rotation`) unless `options.keepWorld` is true.
  bool attachTo(ComponentManager &componentManager, Entity child, Entity target, std::string_view bone,
                const AttachOptions &options = {});
  std::string getAttachedBone(ComponentManager &componentManager, Entity entity) const;
  // Changes which bone an already parented entity follows (empty: the parent itself) without moving it; for what
  // restores links (prefab updates). Follow with setLocalTransform.
  void setBone(ComponentManager &componentManager, Entity entity, const std::string &bone);
  // `child` relative to its parent from now on (a child is placed right away, not on the next update)
  void setLocalTransform(ComponentManager &componentManager, Entity child, const Transform &local);
  Entity getParent(ComponentManager &componentManager, Entity entity) const;
  std::vector<Entity> getChildren(ComponentManager &componentManager, Entity entity) const;
  // Children, their children and so on, parents before their children
  std::vector<Entity> getDescendants(ComponentManager &componentManager, Entity entity) const;

  // What a child with that `parent` is relative to, in the world: the parent, or its bone as animated in the last frame
  glm::mat4 anchorMatrix(ComponentManager &componentManager, Parent &parent) const;
  bool hasBone(ComponentManager &componentManager, Entity entity, const std::string &bone) const;

private:
  void syncChild(ComponentManager &componentManager, Entity entity) const;
  void adoptScene(ComponentManager &componentManager, Entity child, Entity parent);

  EntityManager *m_entityManager = nullptr;
  ResourceSystem *m_resourceSystem = nullptr;
  AnimationSystem *m_animationSystem = nullptr;
  std::vector<std::pair<int, Entity>> m_attachedScratch;
};
