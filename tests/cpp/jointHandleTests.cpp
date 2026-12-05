// The joint viewport handles: a world point dragged on the anchor becomes the anchor in the joint's own space (scale and
// rotation of the entity included), an axis dragged by the rotate handle is a unit axis in that space, and one drag is
// one undo step.

#include "components/joint.h"
#include "components/rigidBody.h"
#include "components/transform.h"
#include "describe.h"
#include "foundation/core/engine.h"
#include "systems/editor/jointHandles.h"
#include "systems/transformSystem.h"
#include "testing.h"
#include <glm/gtc/matrix_transform.hpp>
#include <memory>

namespace {
// A transform turned a quarter about Y, scaled unevenly and moved: a world point is not a local one by any shortcut
glm::mat4 turnedAndScaled() {
  Transform transform;
  transform.position = glm::vec3(1.0f, 2.0f, 3.0f);
  transform.rotation = glm::vec3(0.0f, 90.0f, 0.0f);
  transform.scale = glm::vec3(2.0f, 1.0f, 0.5f);
  return TransformSystem::calculateModelMatrix(transform);
}
} // namespace

TEST_CASE(joint_handle_world_point_becomes_the_anchor_in_the_joints_own_space) {
  const glm::mat4 model = turnedAndScaled();
  const glm::vec3 local(0.5f, -0.25f, 1.0f);
  const glm::vec3 world = glm::vec3(model * glm::vec4(local, 1.0f));
  const glm::vec3 back = jointLocalPoint(model, world);
  CHECK_NEAR(back.x, local.x, 1e-4f);
  CHECK_NEAR(back.y, local.y, 1e-4f);
  CHECK_NEAR(back.z, local.z, 1e-4f);
  // The entity's own origin is the anchor (0,0,0), wherever the entity is
  const glm::vec3 origin = jointLocalPoint(model, glm::vec3(model[3]));
  CHECK_NEAR(glm::length(origin), 0.0f, 1e-4f);
  // One unit along the entity's rotated X is half a unit in its own space, because it is scaled 2 along X
  const glm::vec3 alongX = glm::normalize(glm::vec3(model[0])) * 2.0f + glm::vec3(model[3]);
  const glm::vec3 unit = jointLocalPoint(model, alongX);
  CHECK_NEAR(unit.x, 1.0f, 1e-4f);
  CHECK_NEAR(unit.y, 0.0f, 1e-4f);
  CHECK_NEAR(unit.z, 0.0f, 1e-4f);
}

TEST_CASE(joint_handle_axis_from_the_rotate_handle_is_unit_and_points_the_same_way) {
  const glm::mat4 model = turnedAndScaled();
  const glm::vec3 wanted = glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f));
  const glm::vec3 axis = jointLocalAxis(model, wanted);
  CHECK_NEAR(glm::length(axis), 1.0f, 1e-5f);
  // Through the entity it points where the handle does
  const glm::vec3 through = glm::normalize(glm::mat3(model) * axis);
  CHECK_NEAR(glm::dot(through, wanted), 1.0f, 1e-4f);
  // The handle drawn for an axis has its Y along that axis (what the gizmo's change is read from)
  const glm::mat4 handle = jointAxisHandle(glm::vec3(4.0f, 5.0f, 6.0f), wanted);
  CHECK_NEAR(glm::dot(glm::normalize(glm::vec3(handle[1])), wanted), 1.0f, 1e-5f);
  CHECK_NEAR(handle[3].x, 4.0f, 1e-5f);
}

TEST_CASE(joint_handle_drag_of_the_anchor_is_one_undo_step) {
  auto door = std::make_shared<GameEntity>();
  steps.step(0, [&engine, door]() {
    *door = engine.create("Door", Desc("box").at(0, 1, 0).size(1, 2, 0.2f).body(BodyType::Dynamic));
    Joint joint;
    joint.type = JointType::Hinge;
    door->setJoint(joint);
  });
  steps.step(2, [&engine, door]() {
    // One drag: the anchor moves over several frames' gizmo changes and ends at the release, as one step
    engine.beginCheckpoint();
    engine.getComponentManager().get<Joint>(door->id()).anchor = glm::vec3(0.5f, 0.0f, 0.0f);
    engine.getComponentManager().get<Joint>(door->id()).anchor = glm::vec3(0.5f, 0.25f, 0.0f);
    engine.endCheckpoint();
    CHECK_NEAR(engine.getComponentManager().get<Joint>(door->id()).anchor.y, 0.25f, 1e-5f);
  });
  steps.step(2, [&engine]() { engine.undo(); });
  steps.step(4, [&engine, door]() {
    const glm::vec3 anchor = engine.getComponentManager().get<Joint>(door->id()).anchor;
    CHECK_NEAR(anchor.x, 0.0f, 1e-5f);
    CHECK_NEAR(anchor.y, 0.0f, 1e-5f);
  });
}
