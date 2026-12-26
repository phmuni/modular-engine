// Model matrices from Transforms, and keeping children placed relative to their parents.

#include "systems/scene/transformSystem.h"

#include "components/hitbox.h"
#include "components/model.h"
#include "components/modelMatrix.h"
#include "components/name.h"
#include "components/parent.h"
#include "foundation/logger.h"
#include "rendering/resources/skeletonRoles.h"
#include "systems/animation/animationSystem.h"
#include "systems/render/resourceSystem.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>

glm::mat4 TransformSystem::calculateModelMatrix(const Transform &transform) { return modelMatrixOf(transform); }

Transform TransformSystem::decompose(const glm::mat4 &matrix) {
  Transform result;
  result.position = glm::vec3(matrix[3]);
  result.scale = glm::vec3(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])),
                           glm::length(glm::vec3(matrix[2])));
  if (result.scale.x <= 0.0f || result.scale.y <= 0.0f || result.scale.z <= 0.0f)
    return result; // collapsed to nothing: no rotation to read
  glm::mat4 rotation(1.0f);
  for (int axis = 0; axis < 3; ++axis)
    rotation[axis] = glm::vec4(glm::vec3(matrix[axis]) / result.scale[axis], 0.0f);
  result.rotation = eulerDegrees(glm::quat_cast(glm::mat3(rotation)));
  return result;
}

glm::vec3 TransformSystem::eulerDegrees(const glm::quat &rotation) {
  // calculateModelMatrix rotates by Y, then X, then Z (qy * qx * qz), which extractEulerAngleYXZ undoes. In double:
  // the split below must see the rotation, not float noise of its own making.
  const glm::dmat4 matrix = glm::mat4_cast(glm::normalize(glm::dquat(rotation)));
  double yaw = 0.0, pitch = 0.0, roll = 0.0;
  // Under 1e-4 (a pitch within 0.006 degrees of 90) a float rotation's own noise is all there is between yaw and
  // roll: the roll is 0 and the yaw takes the whole turn, read from the X axis, which Ry * Rx(+-90) leaves at
  // (cos yaw, 0, -sin yaw)
  const double pitchCos = std::sqrt(matrix[0][1] * matrix[0][1] + matrix[1][1] * matrix[1][1]);
  if (pitchCos < 1e-4) {
    pitch = std::atan2(-matrix[2][1], pitchCos);
    yaw = std::atan2(-matrix[0][2], matrix[0][0]);
  } else {
    glm::extractEulerAngleYXZ(matrix, yaw, pitch, roll);
  }
  const auto clean = [](double radians) {
    const float degrees = static_cast<float>(std::round(glm::degrees(radians) * 1000.0) / 1000.0);
    return degrees == 0.0f ? 0.0f : degrees; // not -0
  };
  return glm::vec3(clean(pitch), clean(yaw), clean(roll));
}

namespace {
// How many parents up the entity has; -1 for a loop (which setParent refuses, but a scene file could hold)
int depthOf(ComponentManager &componentManager, Entity entity) {
  int depth = 0;
  for (const Parent *parent = componentManager.tryGet<Parent>(entity); parent;
       parent = componentManager.tryGet<Parent>(parent->entity)) {
    if (++depth > 256)
      return -1;
  }
  return depth;
}
// Whether this entity or any parent above it is attached to a bone
bool underBoneAttachment(ComponentManager &componentManager, Entity entity) {
  int guard = 0;
  for (const Parent *parent = componentManager.tryGet<Parent>(entity); parent && guard < 256;
       parent = componentManager.tryGet<Parent>(parent->entity), ++guard) {
    if (!parent->bone.empty())
      return true;
  }
  return false;
}

void resetHitboxSweep(ComponentManager &componentManager, Entity entity) {
  if (Hitbox *hitbox = componentManager.tryGet<Hitbox>(entity))
    hitbox->hasPrevious = false;
}
} // namespace

glm::mat4 TransformSystem::anchorMatrix(ComponentManager &componentManager, Parent &parent) const {
  const glm::mat4 parentWorld = calculateModelMatrix(componentManager.get<Transform>(parent.entity));
  if (parent.bone.empty() || !m_resourceSystem)
    return parentWorld;

  const Model *model = componentManager.tryGet<Model>(parent.entity);
  if (!model)
    return parentWorld;

  if (parent.cachedNode == -2 || parent.cachedMesh != model->meshHandle || parent.cachedBone != parent.bone) {
    parent.cachedMesh = model->meshHandle;
    parent.cachedBone = parent.bone;
    parent.warnedMissingBone = false;
    const MeshAnimation *animation = m_resourceSystem->getMesh(model->meshHandle).getAnimation();
    parent.cachedNode = animation ? findSkeletonNode(animation->skeleton, parent.bone) : -1;
    if (parent.cachedNode < 0 && !parent.warnedMissingBone) {
      parent.warnedMissingBone = true;
      const Name *name = componentManager.tryGet<Name>(parent.entity);
      LOG_W("[TransformSystem] Entity %d%s has no bone \"%s\"", parent.entity,
            name && !name->name.empty() ? (" (" + name->name + ")").c_str() : "", parent.bone.c_str());
    }
  }
  if (parent.cachedNode < 0)
    return parentWorld;

  if (m_animationSystem) {
    if (const std::vector<glm::mat4> *globals = m_animationSystem->getNodeGlobals(parent.entity))
      if (static_cast<size_t>(parent.cachedNode) < globals->size())
        return parentWorld * (*globals)[parent.cachedNode];
  }
  if (const MeshAnimation *animation = m_resourceSystem->getMesh(model->meshHandle).getAnimation())
    if (static_cast<size_t>(parent.cachedNode) < animation->restGlobals.size())
      return parentWorld * animation->restGlobals[parent.cachedNode];
  return parentWorld;
}

bool TransformSystem::hasBone(ComponentManager &componentManager, Entity entity, const std::string &bone) const {
  const Model *model = componentManager.tryGet<Model>(entity);
  const MeshAnimation *animation = model && m_resourceSystem && componentManager.has<Transform>(entity)
                                       ? m_resourceSystem->getMesh(model->meshHandle).getAnimation()
                                       : nullptr;
  return animation && findSkeletonNode(animation->skeleton, bone) >= 0;
}

void TransformSystem::syncChild(ComponentManager &componentManager, Entity entity) const {
  Parent &parent = componentManager.get<Parent>(entity);
  Transform &transform = componentManager.get<Transform>(entity);
  if (parent.bone.empty()) {
    const Transform &parentTransform = componentManager.get<Transform>(parent.entity);
    if (transform != parent.lastWorld) {
      // Moved in the world since the last update: it stays there, and its place relative to the parent follows
      parent.local = decompose(glm::inverse(calculateModelMatrix(parentTransform)) * calculateModelMatrix(transform));
    } else if (!parent.wasBone && parent.local == parent.lastLocal && parentTransform == parent.lastParent) {
      return; // nothing changed: not even recomputed, so values do not drift
    } else {
      transform = decompose(calculateModelMatrix(parentTransform) * calculateModelMatrix(parent.local));
    }
    parent.lastWorld = transform;
    parent.lastLocal = parent.local;
    parent.lastParent = parentTransform;
    parent.wasBone = false;
    return;
  }

  const glm::mat4 anchor = anchorMatrix(componentManager, parent);
  if (transform != parent.lastWorld) {
    parent.local = decompose(glm::inverse(anchor) * calculateModelMatrix(transform));
  } else if (parent.wasBone && parent.local == parent.lastLocal && anchor == parent.lastAnchor) {
    return;
  } else {
    transform = decompose(anchor * calculateModelMatrix(parent.local));
  }
  parent.lastWorld = transform;
  parent.lastLocal = parent.local;
  parent.lastAnchor = anchor;
  parent.wasBone = true;
}

void TransformSystem::updateHierarchy(ComponentManager &componentManager) {
  // Parents first: a child reads its parent's Transform after the parent was placed this frame
  std::vector<std::pair<int, Entity>> children;
  std::vector<Entity> orphans;
  componentManager.forEachComponent<Parent>([&](Entity entity, Parent &parent) {
    if (!componentManager.has<Transform>(parent.entity) || !componentManager.has<Transform>(entity)) {
      orphans.push_back(entity); // the parent is gone (or never was): the child stays where it is
      return;
    }
    const int depth = depthOf(componentManager, entity);
    if (depth < 0) {
      LOG_W("[TransformSystem] Entity %d is its own ancestor; it no longer follows %d", entity, parent.entity);
      orphans.push_back(entity);
      return;
    }
    children.emplace_back(depth, entity);
  });
  for (Entity entity : orphans)
    componentManager.removeComponent<Parent>(entity);
  std::sort(children.begin(), children.end());

  for (const auto &[depth, entity] : children)
    syncChild(componentManager, entity);
}

void TransformSystem::updateBoneAttachments(ComponentManager &componentManager) {
  bool anyBone = false;
  componentManager.forEachComponent<Parent>([&](Entity, Parent &parent) {
    if (!parent.bone.empty())
      anyBone = true;
  });
  if (!anyBone)
    return;

  // A member, so a frame with sockets does not allocate
  std::vector<std::pair<int, Entity>> &attached = m_attachedScratch;
  attached.clear();
  componentManager.forEachComponent<Parent>([&](Entity entity, Parent &parent) {
    if (!componentManager.has<Transform>(parent.entity) || !componentManager.has<Transform>(entity))
      return;
    const int depth = depthOf(componentManager, entity);
    if (depth >= 0 && underBoneAttachment(componentManager, entity))
      attached.emplace_back(depth, entity);
  });
  std::sort(attached.begin(), attached.end());
  for (const auto &[depth, entity] : attached)
    syncChild(componentManager, entity);
}

void TransformSystem::adoptScene(ComponentManager &componentManager, Entity child, Entity parent) {
  if (!m_entityManager)
    return;
  const int scene = m_entityManager->sceneOf(parent);
  if (scene != -1 && m_entityManager->sceneOf(child) != -1 && m_entityManager->sceneOf(child) != scene) {
    m_entityManager->setSceneOf(child, scene);
    for (Entity descendant : getDescendants(componentManager, child))
      if (m_entityManager->sceneOf(descendant) != -1)
        m_entityManager->setSceneOf(descendant, scene);
  }
}

bool TransformSystem::setParent(ComponentManager &componentManager, Entity child, Entity parent) {
  if (parent == -1) {
    componentManager.removeComponent<Parent>(child); // its Transform already is its place in the world
    resetHitboxSweep(componentManager, child);
    return true;
  }
  if (!componentManager.has<Transform>(child) || !componentManager.has<Transform>(parent)) {
    LOG_W("[TransformSystem] setParent(%d, %d): both need a Transform", child, parent);
    return false;
  }
  for (Entity ancestor = parent; ancestor != -1; ancestor = getParent(componentManager, ancestor)) {
    if (ancestor == child) {
      LOG_W("[TransformSystem] setParent(%d, %d): %d is the child itself or one of its descendants", child, parent,
            parent);
      return false;
    }
  }
  const Transform &world = componentManager.get<Transform>(child);
  const Transform &parentWorld = componentManager.get<Transform>(parent);
  Parent link;
  link.entity = parent;
  link.local = decompose(glm::inverse(calculateModelMatrix(parentWorld)) * calculateModelMatrix(world));
  link.lastWorld = world;
  link.lastLocal = link.local;
  link.lastParent = parentWorld;
  if (Parent *existing = componentManager.tryGet<Parent>(child))
    *existing = link;
  else
    componentManager.addInPlace<Parent>(child) = link;
  resetHitboxSweep(componentManager, child);
  adoptScene(componentManager, child, parent);
  return true;
}

bool TransformSystem::attachTo(ComponentManager &componentManager, Entity child, Entity target, std::string_view bone,
                               const AttachOptions &options) {
  if (target == -1)
    return setParent(componentManager, child, -1);
  if (bone.empty()) {
    LOG_W("[TransformSystem] attachTo(%d, %d): the bone name is empty", child, target);
    return false;
  }
  if (!componentManager.has<Transform>(child) || !componentManager.has<Transform>(target)) {
    LOG_W("[TransformSystem] attachTo(%d, %d, \"%.*s\"): both need a Transform", child, target,
          static_cast<int>(bone.size()), bone.data());
    return false;
  }
  if (!m_resourceSystem) {
    LOG_W("[TransformSystem] attachTo: no ResourceSystem");
    return false;
  }

  // `target` itself when it has a skeleton, else the first animated model below it (outside `child`'s own subtree)
  auto skeletonOf = [&](Entity e) -> const MeshAnimation * {
    const Model *model = componentManager.tryGet<Model>(e);
    return model ? m_resourceSystem->getMesh(model->meshHandle).getAnimation() : nullptr;
  };
  Entity modelEntity = skeletonOf(target) ? target : -1;
  if (modelEntity == -1) {
    const std::vector<Entity> childSubtree = getDescendants(componentManager, child);
    for (Entity descendant : getDescendants(componentManager, target)) {
      if (descendant == child || std::find(childSubtree.begin(), childSubtree.end(), descendant) != childSubtree.end())
        continue;
      if (skeletonOf(descendant)) {
        modelEntity = descendant;
        break;
      }
    }
  }
  const MeshAnimation *animation = modelEntity != -1 ? skeletonOf(modelEntity) : nullptr;
  if (!animation || !componentManager.has<Transform>(modelEntity)) {
    LOG_W("[TransformSystem] attachTo(%d, %d, \"%.*s\"): the target has no skeleton", child, target,
          static_cast<int>(bone.size()), bone.data());
    return false;
  }
  for (Entity ancestor = modelEntity; ancestor != -1; ancestor = getParent(componentManager, ancestor)) {
    if (ancestor == child) {
      LOG_W("[TransformSystem] attachTo(%d, %d, \"%.*s\"): %d is the child itself or one of its descendants", child,
            modelEntity, static_cast<int>(bone.size()), bone.data(), modelEntity);
      return false;
    }
  }

  const int node = findSkeletonNode(animation->skeleton, std::string(bone));
  if (node < 0) {
    LOG_W("[TransformSystem] attachTo(%d, %d, \"%.*s\"): the skeleton has no bone of that name", child, modelEntity,
          static_cast<int>(bone.size()), bone.data());
    return false;
  }

  Transform &world = componentManager.get<Transform>(child);
  const Parent *existing = componentManager.tryGet<Parent>(child);
  const glm::vec3 ownScale = existing ? existing->local.scale : world.scale;

  Parent link;
  link.entity = modelEntity;
  link.bone = std::string(bone);
  link.cachedBone = link.bone;
  link.cachedNode = node;
  link.cachedMesh = componentManager.get<Model>(modelEntity).meshHandle;
  const glm::mat4 anchor = anchorMatrix(componentManager, link);
  if (options.keepWorld) {
    link.local = decompose(glm::inverse(anchor) * calculateModelMatrix(world));
  } else {
    link.local.position = options.offset;
    link.local.rotation = options.rotation;
    link.local.scale = options.scale.value_or(ownScale);
    world = decompose(anchor * calculateModelMatrix(link.local));
  }
  link.lastWorld = world;
  link.lastLocal = link.local;
  link.lastAnchor = anchor;
  link.wasBone = true;
  if (Parent *slot = componentManager.tryGet<Parent>(child))
    *slot = std::move(link);
  else
    componentManager.addInPlace<Parent>(child) = std::move(link);

  resetHitboxSweep(componentManager, child);
  adoptScene(componentManager, child, modelEntity);
  for (Entity descendant : getDescendants(componentManager, child)) {
    if (componentManager.has<Transform>(descendant) && componentManager.has<Parent>(descendant))
      syncChild(componentManager, descendant);
    resetHitboxSweep(componentManager, descendant);
  }
  return true;
}

std::string TransformSystem::getAttachedBone(ComponentManager &componentManager, Entity entity) const {
  const Parent *parent = componentManager.tryGet<Parent>(entity);
  return parent ? parent->bone : std::string();
}

void TransformSystem::setBone(ComponentManager &componentManager, Entity entity, const std::string &bone) {
  Parent *parent = componentManager.tryGet<Parent>(entity);
  if (!parent || parent->bone == bone)
    return;
  parent->bone = bone;
  parent->cachedNode = -2;
}

void TransformSystem::setLocalTransform(ComponentManager &componentManager, Entity child, const Transform &local) {
  Parent *parent = componentManager.tryGet<Parent>(child);
  Transform *transform = componentManager.tryGet<Transform>(child);
  if (!transform)
    return;
  if (!parent || !componentManager.has<Transform>(parent->entity)) {
    *transform = local; // no parent: local is the world
    return;
  }
  parent->local = local;
  if (parent->bone.empty()) {
    const Transform &parentWorld = componentManager.get<Transform>(parent->entity);
    *transform = decompose(calculateModelMatrix(parentWorld) * calculateModelMatrix(local));
    parent->lastWorld = *transform;
    parent->lastLocal = local;
    parent->lastParent = parentWorld;
    parent->wasBone = false;
  } else {
    const glm::mat4 anchor = anchorMatrix(componentManager, *parent);
    *transform = decompose(anchor * calculateModelMatrix(local));
    parent->lastWorld = *transform;
    parent->lastLocal = local;
    parent->lastAnchor = anchor;
    parent->wasBone = true;
  }
}

Entity TransformSystem::getParent(ComponentManager &componentManager, Entity entity) const {
  const Parent *parent = componentManager.tryGet<Parent>(entity);
  return parent ? parent->entity : -1;
}

std::vector<Entity> TransformSystem::getChildren(ComponentManager &componentManager, Entity entity) const {
  std::vector<Entity> children;
  componentManager.forEachComponent<Parent>([&](Entity child, Parent &parent) {
    if (parent.entity == entity)
      children.push_back(child);
  });
  std::sort(children.begin(), children.end()); // creation order
  return children;
}

std::vector<Entity> TransformSystem::getDescendants(ComponentManager &componentManager, Entity entity) const {
  // Breadth first, one pass over the Parent components per level (not per descendant: a group of 20000 children
  // would take 20000 passes). Within a level, children are grouped by their parent's place in the level above, each
  // group in creation order, as getChildren lists them.
  std::vector<Entity> descendants;
  std::vector<Entity> level{entity};
  std::vector<std::pair<Entity, size_t>> lookup; // the level above, sorted by entity: entity -> place in it
  std::vector<std::pair<size_t, Entity>> next;   // (parent's place, child)
  while (!level.empty() && descendants.size() <= 100000) {
    lookup.clear();
    for (size_t i = 0; i < level.size(); ++i)
      lookup.emplace_back(level[i], i);
    std::sort(lookup.begin(), lookup.end());
    next.clear();
    componentManager.forEachComponent<Parent>([&](Entity child, Parent &parent) {
      // The entity itself is never its own descendant: only a loop in a hand-written file comes back to it
      if (child == entity)
        return;
      const auto found = std::lower_bound(lookup.begin(), lookup.end(), std::make_pair(parent.entity, size_t(0)));
      if (found != lookup.end() && found->first == parent.entity)
        next.emplace_back(found->second, child);
    });
    std::sort(next.begin(), next.end());
    level.clear();
    for (const auto &[place, child] : next)
      level.push_back(child);
    descendants.insert(descendants.end(), level.begin(), level.end());
  }
  return descendants;
}
