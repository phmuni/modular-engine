#pragma once
// The viewport handles of what a component keeps apart from its entity's Transform: a light's and an emitter's offset
// and direction, an emitter's attract point and the ends of a hitbox or of a bone's hurtbox. Here is where each handle
// is in the world and how it is written back; the editor (editor/offsetEditor.cpp) draws and drags them.

#include "foundation/ecs/componentManager.h"
#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>
#include <optional>
#include <vector>

enum class OffsetHandle {
  None,
  LightOffset,
  LightDirection,
  EmitterOffset,
  EmitterDirection,
  EmitterAttractPoint,
  HitboxStart,
  HitboxTip,
  HitboxCenter, // both ends together
  // On a bone, in the pose: the editor places these (editor/hurtboxEditor.cpp), not offsetHandleMatrix
  HurtboxStart,
  HurtboxTip,
  HurtboxCenter
};

enum class OffsetHandleOwner { Light, Emitter, Hitbox, Hurtbox };

OffsetHandleOwner offsetHandleOwner(OffsetHandle handle); // not for None
const char *offsetHandleName(OffsetHandle handle);
bool offsetHandleTurns(OffsetHandle handle); // a direction: a rotate handle, with its Y along it

// The handles that a component of the entity has as it is now: a point light has no direction, a directional one no
// offset, a sphere emitter no direction, and one that attracts nothing no attract point. None without the component or
// a Transform.
std::vector<OffsetHandle> offsetHandlesOf(ComponentManager &components, Entity entity, OffsetHandleOwner owner);

// How long a light's arrow is drawn: the dot of its direction is at the end of it
float lightArrowLength(const struct Light &light);
constexpr float kEmitterArrowLength = 1.5f;

// The matrix the handle is drawn with, its axes the component's own (a blade's Y is along it); nothing when
// offsetHandlesOf does not have it
std::optional<glm::mat4> offsetHandleMatrix(ComponentManager &components, Entity entity, OffsetHandle handle);
// Writes where the handle was dragged to in the component's own terms. False, with nothing changed, when they cannot
// say it (an entity scaled to zero).
bool setOffsetHandle(ComponentManager &components, Entity entity, OffsetHandle handle, const glm::mat4 &matrix);
