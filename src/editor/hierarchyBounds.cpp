#include "editor/hierarchyBounds.h"

#include "components/characterController.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/transform.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/systemManager.h"
#include "rendering/resources/mesh.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"
#include <limits>

namespace {
// Whether `entity` is `root` or below it
bool descendsFrom(ComponentManager &componentManager, TransformSystem &transformSystem, Entity entity, Entity root) {
  for (int guard = 0; guard < 256 && entity != -1; ++guard) {
    if (entity == root)
      return true;
    entity = transformSystem.getParent(componentManager, entity);
  }
  return false;
}
} // namespace

bool isHierarchyPart(ComponentManager &componentManager, TransformSystem &transformSystem, Entity entity, Entity root) {
  return componentManager.has<Transform>(entity) && descendsFrom(componentManager, transformSystem, entity, root) &&
         (entity == root || !componentManager.has<Hidden>(entity));
}

bool hierarchyBounds(SystemManager &systemManager, ComponentManager &componentManager, Entity root,
                     glm::vec3 &boundsMin, glm::vec3 &boundsMax, bool withCapsule) {
  const Transform *rootTransform = componentManager.tryGet<Transform>(root);
  if (!rootTransform)
    return false;
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const glm::mat4 toLocal = glm::inverse(transformSystem.calculateModelMatrix(*rootTransform));
  boundsMin = glm::vec3(std::numeric_limits<float>::max());
  boundsMax = glm::vec3(-std::numeric_limits<float>::max());
  bool any = false;
  const auto add = [&](const glm::vec3 &point) {
    boundsMin = glm::min(boundsMin, point);
    boundsMax = glm::max(boundsMax, point);
    any = true;
  };
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!isHierarchyPart(componentManager, transformSystem, entity, root))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
    if (entity == root) { // its own: exactly the mesh's box
      add(low);
      add(high);
      return;
    }
    const glm::mat4 toRoot = toLocal * transformSystem.calculateModelMatrix(*transform);
    for (int corner = 0; corner < 8; ++corner)
      add(glm::vec3(toRoot * glm::vec4(corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y,
                                       corner & 4 ? high.z : low.z, 1.0f)));
  });
  if (const CharacterController *controller =
          withCapsule ? componentManager.tryGet<CharacterController>(root) : nullptr) {
    // Upright, around the origin, as big as the scale makes it (characterCapsule)
    const CharacterCapsule capsule = characterCapsule(*controller, rootTransform->scale);
    const glm::vec3 half(capsule.radius, capsule.height * 0.5f, capsule.radius);
    const glm::vec3 scale = glm::max(glm::abs(rootTransform->scale), glm::vec3(1e-4f));
    add(-half / scale);
    add(half / scale);
  }
  return any;
}
