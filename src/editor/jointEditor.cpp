// Edit in viewport (the Joint section): while it is on, the selected entity's transform gizmo is replaced by handles on
// its joint. A translate handle on the anchor (or, for a distance joint, on the target anchor) and a rotate handle that
// sets the hinge's or slider's axis, or turns a configurable joint's whole frame (its axis and secondary axis
// together). The values are written as the joint's own, so the constraint is built again the way changing its fields
// does. The dots, the gizmo and the snap are ComponentHandles'. Each drag is one undo step (see beginEditTracking).

#include "editor/editorUISystem.h"

#include "components/camera.h"
#include "components/joint.h"
#include "components/name.h"
#include "components/transform.h"
#include "editor/jointHandles.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/scene/transformSystem.h"
#include <glm/gtc/matrix_transform.hpp>
#include <imgui/imgui_internal.h>

namespace {
constexpr float kAxisDot = 1.0f; // how far along its axis the dot that picks it is

// The entity a joint is joined to: the lowest one with that name that has a transform, -1 for the world
Entity jointTargetOf(ComponentManager &componentManager, const Joint &joint) {
  if (joint.target.empty())
    return -1;
  Entity found = -1;
  componentManager.forEachComponent<Name>([&](Entity candidate, Name &name) {
    if (name.name == joint.target && (found == -1 || candidate < found) && componentManager.has<Transform>(candidate))
      found = candidate;
  });
  return found;
}
} // namespace

bool EditorUISystem::jointEditActive(Engine &engine, ComponentManager &componentManager) {
  return m_jointEdit && selectedEntity != -1 && !engine.editing().isTesting() &&
         componentManager.has<Joint>(selectedEntity) && componentManager.has<Transform>(selectedEntity);
}

void EditorUISystem::renderJointGizmo(Engine &engine, SystemManager &systemManager,
                                      ComponentManager &componentManager) {
  (void)engine;
  const Entity entity = selectedEntity;
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  auto &transforms = systemManager.getSystem<TransformSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return;
  const Joint joint = componentManager.get<Joint>(entity); // read now; written below only when a handle moved
  const glm::mat4 model = transforms.calculateModelMatrix(componentManager.get<Transform>(entity));
  const bool distance = joint.type == JointType::Distance;
  const bool configurable = joint.type == JointType::Configurable;
  const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider || configurable;
  JointHandle handle =
      (m_jointHandle == JointHandle::TargetAnchor && !distance) || (m_jointHandle == JointHandle::Axis && !moves)
          ? JointHandle::Anchor
          : m_jointHandle;

  // Where each handle is in the world. Directions turn with the entity's rotation alone, as the physics turns them
  const glm::mat3 rotation = jointRotation(model);
  const glm::vec3 anchor(model * glm::vec4(joint.anchor, 1.0f));
  const Entity targetEntity = distance ? jointTargetOf(componentManager, joint) : -1;
  const glm::mat4 targetModel = targetEntity != -1
                                    ? transforms.calculateModelMatrix(componentManager.get<Transform>(targetEntity))
                                    : glm::mat4(1.0f); // the world
  const glm::vec3 targetAnchor(targetModel * glm::vec4(joint.targetAnchor, 1.0f));
  glm::vec3 axis = rotation * joint.axis;
  axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);

  m_handles.begin(toolView(), cameraSystem.getViewMatrix(*camera), cameraSystem.getProjectionMatrix(*camera));
  std::vector<JointHandle> handles{JointHandle::Anchor};
  std::vector<ComponentHandles::Point> points{{anchor, "Anchor"}};
  if (distance) {
    handles.push_back(JointHandle::TargetAnchor);
    points.push_back({targetAnchor, "Target anchor"});
  }
  if (moves) {
    handles.push_back(JointHandle::Axis);
    points.push_back({anchor + axis * kAxisDot, configurable ? "Frame" : "Axis", true});
  }
  const int active = handle == JointHandle::Anchor ? 0 : 1;
  if (const int picked = m_handles.points(points, active); picked != active)
    m_jointHandle = handle = handles[static_cast<size_t>(picked)];

  const auto frame = [](const glm::mat3 &axes, const glm::vec3 &at) {
    glm::mat4 place(axes);
    place[3] = glm::vec4(at, 1.0f);
    return place;
  };
  // The change, back into the joint's own space: the point through the frame it belongs to, the axis through the entity
  Joint &edited = componentManager.get<Joint>(entity);
  if (handle == JointHandle::Anchor) {
    if (const std::optional<glm::vec3> to = m_handles.move(frame(rotation, anchor)))
      edited.anchor = jointLocalPoint(model, *to);
  } else if (handle == JointHandle::TargetAnchor) {
    if (const std::optional<glm::vec3> to = m_handles.move(frame(jointRotation(targetModel), targetAnchor)))
      edited.targetAnchor = targetEntity != -1 ? jointLocalPoint(targetModel, *to) : *to;
  } else if (configurable) {
    if (const std::optional<glm::mat4> to =
            m_handles.turnFrame(jointFrameHandle(anchor, axis, rotation * joint.secondaryAxis))) {
      edited.axis = jointLocalAxis(model, glm::normalize(glm::vec3((*to)[0])));
      edited.secondaryAxis = jointLocalAxis(model, glm::normalize(glm::vec3((*to)[1])));
    }
  } else if (const std::optional<glm::vec3> to = m_handles.turn(jointAxisHandle(anchor, axis))) {
    edited.axis = jointLocalAxis(model, *to);
  }
}
