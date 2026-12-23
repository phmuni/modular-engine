#pragma once
// The viewport handles of a joint (editor/jointEditor.cpp): the conversions between the world and a joint's own space,
// which the editor applies to the anchor, target anchor and axis a drag gives. Pure functions, so they can be tested
// without a window.

#include <glm/glm.hpp>

// A world point as a point in the joint's own space of an entity (its model matrix, scale included): what the anchor
// and the target anchor store. Inverse of the way drawJointGizmo and the physics place them.
glm::vec3 jointLocalPoint(const glm::mat4 &entityModel, const glm::vec3 &world);
// The entity's rotation alone (the model matrix's columns made unit): what the physics and the drawing turn a joint's
// axes by, since a direction is not scaled
glm::mat3 jointRotation(const glm::mat4 &entityModel);
// A world direction as the joint's own axis: the unit vector that the entity's rotation turns into `worldDirection`
glm::vec3 jointLocalAxis(const glm::mat4 &entityModel, const glm::vec3 &worldDirection);
// The matrix a rotate handle is drawn with: at `origin`, its Y axis along `axis` (unit, world space)
glm::mat4 jointAxisHandle(const glm::vec3 &origin, const glm::vec3 &axis);
// The matrix a configurable joint's frame handle is drawn with: at `origin`, X along `axis` and Y along `secondary`
// made perpendicular to it (as the physics does), Z their cross; both world space. A secondary along the axis takes
// another.
glm::mat4 jointFrameHandle(const glm::vec3 &origin, const glm::vec3 &axis, const glm::vec3 &secondary);
