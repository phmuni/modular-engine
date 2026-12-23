#pragma once
// Small helpers that several of the editor's files use.

#include "components/name.h"
#include "components/transform.h"
#include "foundation/ecs/componentManager.h"
#include "systems/scene/transformSystem.h"
#include <cstring>
#include <glm/glm.hpp>
#include <mutex>
#include <string>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>

namespace EditorShared {
// The file a dialog picked, for the "..." button that opened it (by its id). SDL calls back later, maybe on another
// thread, and the text field the button fills may be gone by then (another entity selected): the path waits here and
// the button copies it into its field the next time it is drawn, a frame or two at most
struct PickedFile {
  std::mutex mutex;
  std::string id;
  std::string path;
  int age = -1; // frames since it came; -1: none waiting
};

inline PickedFile &pickedFile() {
  static PickedFile picked;
  return picked;
}

inline constexpr const char *kGamePanel = "Game";

// TransformSystem rotates by Y, then X, then Z (qy * qx * qz), which eulerAngleYXZ builds and extractEulerAngleYXZ
// undoes
inline glm::quat rotationOf(const Transform &transform) {
  const glm::vec3 radians = glm::radians(transform.rotation);
  return glm::quat_cast(glm::eulerAngleYXZ(radians.y, radians.x, radians.z));
}

// The Transform's angles for a rotation: TransformSystem's, steady at +-90 degrees of pitch and without round-off
inline glm::vec3 eulerOf(const glm::quat &rotation) { return TransformSystem::eulerDegrees(rotation); }

inline std::string displayName(ComponentManager &componentManager, Entity entity) {
  const Name *name = componentManager.tryGet<Name>(entity);
  return name && !name->name.empty() ? name->name : "Entity " + std::to_string(entity);
}
} // namespace EditorShared
