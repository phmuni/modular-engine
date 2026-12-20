// Edit in viewport (the Joint section): while it is on, the selected entity's transform gizmo is replaced by handles on
// its joint. A translate handle on the anchor (or, for a distance joint, on the target anchor) and a rotate handle that
// sets the hinge's or slider's axis, or turns a configurable joint's whole frame (its axis and secondary axis together). The values are written as the joint's own, so the constraint is built again the way
// changing its fields does. Each drag is one undo step (the gizmo's click opens it, see beginEditTracking).

#include "systems/editorUISystem.h"

#include "components/camera.h"
#include "components/joint.h"
#include "components/name.h"
#include "components/transform.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/editor/jointHandles.h"
#include "systems/transformSystem.h"
#include <ImGuizmo.h>
#include <imgui/imgui_internal.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {
constexpr const char *kGamePanel = "Game"; // the docked view ImGuizmo may take the mouse from (see renderGizmoOn)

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
  return m_jointEdit && selectedEntity != -1 && !engine.isTesting() && componentManager.has<Joint>(selectedEntity) &&
         componentManager.has<Transform>(selectedEntity);
}

void EditorUISystem::renderJointGizmo(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  (void)engine;
  const Entity entity = selectedEntity;
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  auto &transforms = systemManager.getSystem<TransformSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const Joint joint = componentManager.get<Joint>(entity); // read now; written below only when a handle moved
  const glm::mat4 model = transforms.calculateModelMatrix(componentManager.get<Transform>(entity));
  const bool distance = joint.type == JointType::Distance;
  const bool configurable = joint.type == JointType::Configurable;
  const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider || configurable;
  const JointHandle handle = (m_jointHandle == JointHandle::TargetAnchor && !distance) ||
                                     (m_jointHandle == JointHandle::Axis && !moves)
                                 ? JointHandle::Anchor
                                 : m_jointHandle;

  // The handle's place in the world, and the matrix it is drawn with
  glm::mat4 matrix(1.0f);
  Entity targetEntity = -1;
  glm::mat4 targetModel(1.0f);
  if (handle == JointHandle::Anchor) {
    matrix = glm::translate(glm::mat4(1.0f), glm::vec3(model * glm::vec4(joint.anchor, 1.0f)));
  } else if (handle == JointHandle::TargetAnchor) {
    targetEntity = jointTargetOf(componentManager, joint);
    if (targetEntity != -1) {
      targetModel = transforms.calculateModelMatrix(componentManager.get<Transform>(targetEntity));
      matrix = glm::translate(glm::mat4(1.0f), glm::vec3(targetModel * glm::vec4(joint.targetAnchor, 1.0f)));
    } else {
      matrix = glm::translate(glm::mat4(1.0f), joint.targetAnchor); // the world
    }
  } else {
    // Directions turn with the entity's rotation alone, as the physics turns them
    const glm::vec3 origin = glm::vec3(model * glm::vec4(joint.anchor, 1.0f));
    const glm::mat3 rotation = jointRotation(model);
    glm::vec3 axis = rotation * joint.axis;
    axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
    matrix = configurable ? jointFrameHandle(origin, axis, rotation * joint.secondaryAxis) : jointAxisHandle(origin, axis);
  }

  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  ImGuiIO &io = ImGui::GetIO();
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(m_viewRect.x, m_viewRect.y, m_viewRect.z, m_viewRect.w);
  ImGuizmo::Enable(m_viewForEditor);
  m_gizmoShown = true;
  const glm::mat4 before = matrix;
  const ImGuizmo::OPERATION operation = handle == JointHandle::Axis ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
  const float snap[3] = {0.1f, 0.1f, 0.1f};
  // A frame turns about its own axes (the rings line up with X, Y and Z of the joint); the rest in world axes
  const ImGuizmo::MODE mode = handle == JointHandle::Axis && configurable ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
  ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation, mode,
                       glm::value_ptr(matrix), nullptr, (m_gizmoSnap || io.KeyCtrl) && operation == ImGuizmo::TRANSLATE ? snap : nullptr);
  if (matrix == before)
    return;

  // The change, back into the joint's own space: the point through the frame it belongs to, the axis through the entity
  Joint &edited = componentManager.get<Joint>(entity);
  if (handle == JointHandle::Anchor) {
    edited.anchor = jointLocalPoint(model, glm::vec3(matrix[3]));
  } else if (handle == JointHandle::TargetAnchor) {
    edited.targetAnchor = targetEntity != -1 ? jointLocalPoint(targetModel, glm::vec3(matrix[3]))
                                             : glm::vec3(matrix[3]);
  } else if (configurable) {
    edited.axis = jointLocalAxis(model, glm::normalize(glm::vec3(matrix[0])));
    edited.secondaryAxis = jointLocalAxis(model, glm::normalize(glm::vec3(matrix[1])));
  } else {
    edited.axis = jointLocalAxis(model, glm::normalize(glm::vec3(matrix[1])));
  }
}
