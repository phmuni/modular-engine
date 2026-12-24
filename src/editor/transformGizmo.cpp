#include "editor/transformGizmo.h"

#include "components/camera.h"
#include "components/decal.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/parent.h"
#include "components/transform.h"
#include "editor/editorShared.h"
#include "editor/editorUISystem.h"
#include "editor/hierarchyBounds.h"
#include "editor/surfacePlacement.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "rendering/resources/mesh.h"
#include "systems/app/cameraSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/transformSystem.h"

#include <ImGuizmo.h> // after imgui.h, which it does not include itself
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <limits>
#include <utility>
#include <vector>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>

using namespace EditorShared;

void TransformGizmo::drawControls() {
  auto option = [&](const char *label, Operation operation) {
    if (ImGui::RadioButton(label, m_operation == operation))
      m_operation = operation;
  };
  option("Move##gizmo", Operation::Move);
  ImGui::SameLine();
  option("Rotate##gizmo", Operation::Rotate);
  ImGui::SameLine();
  option("Scale##gizmo", Operation::Scale);
  ImGui::SameLine();
  option("Resize##gizmo", Operation::Resize);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A handle on each face: dragging one moves that face alone, the opposite face stays put");
  ImGui::SameLine();
  ImGui::TextDisabled("[WERT]");
  ImGui::Checkbox("Local axes##gizmo", &m_local);
  ImGui::SameLine();
  ImGui::Checkbox("Snap##gizmo", &m_snap);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("0.5 units, 15 degrees, 0.1 scale; holding Ctrl snaps too");
  ImGui::SameLine();
  ImGui::Checkbox("Solid##gizmo", &m_solid);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Moving stops where it touches another model (by their triangles) and slides along it;\n"
                      "a rotation or scale that would cut into one is not applied. It can still leave or slide\n"
                      "along a model it already cuts into, but not sink deeper.");
  ImGui::Checkbox("Align to surface##gizmo", &m_align);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Dragging the object itself (by the spot you grab, with Move) slides it over the surfaces, the\n"
        "grabbed spot under the cursor: grab a tall object near its base to keep it on the floor by a wall.\n"
        "Off, dragging the object moves it like the gizmo's center: on the screen's plane, keeping its\n"
        "rotation.\n"
        "Dragging the move gizmo's center (the white circle) slides the entity over the surfaces under the\n"
        "cursor: its bottom on the one you point at, the circle on the cursor (held back at the surface's\n"
        "edge; on a small top it follows the spot you point at). The arrows and squares still move it\n"
        "along their axis or plane. With Snap on, its place goes to the 0.5 grid of the surface's model\n"
        "and its heading to 15 degrees; the rotate gizmo then turns it around the surface's normal.\n"
        "While dragging: R turns it 90 degrees around the surface's normal; T (without Tilt) tips it 90\n"
        "degrees towards the camera's side.");
  ImGui::SameLine();
  // Only means something with Align on: greyed out (its choice kept) while Align is off
  ImGui::BeginDisabled(!m_align);
  ImGui::Checkbox("Tilt to surface##gizmo", &m_alignTilt);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(
        "Needs Align to surface on. For dragging the object and the gizmo's center over surfaces.\n"
        "On: its up axis follows the surface's slope, keeping its heading. Off: it keeps its rotation (a box\n"
        "on its side stays on its side) and rests on whichever part of it points down.");
}

namespace {
constexpr float kSnapStep = 0.5f, kSnapAngle = 15.0f; // the Snap option: units and degrees
// The turn around +Y left in a rotation once its tilt (the shortest turn taking +Y to where its up went) is taken
// out: the heading it keeps on a slope, in degrees. The twist of a swing-twist split.
float headingAround(const glm::quat &rotation) { return glm::degrees(2.0f * std::atan2(rotation.y, rotation.w)); }
} // namespace

bool TransformGizmo::snapping() const { return m_snap || ImGui::GetIO().KeyCtrl; }

// Drawn over the game view, behind the editor's windows
void TransformGizmo::place(const EditorView &view) {
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  // It takes the mouse only over its draw list's window or this one: the Game panel is what lies under the cursor
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(view.rect.x, view.rect.y, view.rect.z, view.rect.w);
  m_shown = true;
}

void TransformGizmo::begin(const EditorView &view) {
  place(view);
  ImGuizmo::Enable(view.forEditor);
}

bool TransformGizmo::hovered() const { return (m_shown && ImGuizmo::IsOver()) || m_resizeHovered; }

bool TransformGizmo::takesPress() const {
  return (m_shown && (ImGuizmo::IsOver() || ImGuizmo::IsUsing())) || m_resizeHovered || resizing();
}

void TransformGizmo::letGo() {
  m_resize.axis = -1;
  m_resizeHovered = false;
}

void TransformGizmo::letGoOfAll() {
  m_bodyGrab = {};
  letGo();
}

void TransformGizmo::pressBody(const glm::vec3 &point, Entity collapseTo) {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  m_bodyGrab = {true, false, false, collapseTo, glm::vec2(mouse.x, mouse.y), point, glm::vec3(0.0f)};
}

// Dragging by the body (Move): a press on a model followed by a drag of a few pixels grabs the model at the spot
// pressed and moves it like the gizmo's center does (alignToSurface), the grabbed spot under the cursor. Without the
// drag it is the plain click it was (the press already selected). One undo step for the drag.
void TransformGizmo::updateBodyGrab(Engine &engine, bool forEditor) {
  if (!m_bodyGrab.pending)
    return;
  const ImGuiIO &io = ImGui::GetIO();
  const bool allowed = forEditor && m_operation == Operation::Move;
  if (!allowed || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (allowed && !m_bodyGrab.active && m_bodyGrab.collapseTo != -1 && engine.entity(m_bodyGrab.collapseTo).valid())
      m_editor.selectAndReveal(m_bodyGrab.collapseTo);
    m_bodyGrab = {};
    return;
  }
  if (!m_bodyGrab.active && glm::distance(glm::vec2(io.MousePos.x, io.MousePos.y), m_bodyGrab.start) > 6.0f) {
    m_bodyGrab.active = m_bodyGrab.fresh = true;
    m_bodyGrab.collapseTo = -1;
    engine.editing().endCheckpoint(); // the scene as it is before the drag is the undo step's start
    engine.editing().beginCheckpoint();
  }
}

void TransformGizmo::draw(SystemManager &systemManager, ComponentManager &componentManager, const EditorView &view) {
  m_view = view;
  // The gizmo sits on the primary; when an ancestor of it is selected too, on the topmost such ancestor, which
  // carries the primary along
  m_entity = m_editor.selectedEntity;
  Entity at = m_editor.selectedEntity;
  for (int guard = 0; guard < 256; ++guard) {
    const Parent *parent = componentManager.tryGet<Parent>(at);
    if (!parent)
      break;
    at = parent->entity;
    if (m_editor.isSelected(at))
      m_entity = at;
  }
  const Transform *transform = componentManager.tryGet<Transform>(m_entity);
  const Transform before = transform ? *transform : Transform();
  drawOn(systemManager, componentManager);
  // What it did to that entity is done to the others, except resizing a face: that is for one entity
  transform = componentManager.tryGet<Transform>(m_entity);
  if (m_editor.selection().size() > 1 && transform && *transform != before && m_operation != Operation::Resize)
    follow(componentManager, before, *transform);
}

// The roots of the selection other than the gizmo's entity move, turn and scale as it did, around its place: the
// whole selection acts as one body with the pivot at the primary's (the gizmo)
void TransformGizmo::follow(ComponentManager &componentManager, const Transform &before, const Transform &after) {
  const glm::quat turnBefore = rotationOf(before);
  const bool turned = after.rotation != before.rotation, scaled = after.scale != before.scale;
  const glm::quat turn = turned ? rotationOf(after) * glm::inverse(turnBefore) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  const glm::vec3 ratio = after.scale / glm::max(before.scale, glm::vec3(1e-6f));
  for (Entity entity : m_editor.selectionRoots(componentManager)) {
    Transform *transform = componentManager.tryGet<Transform>(entity);
    if (entity == m_entity || !transform || componentManager.has<Camera>(entity))
      continue;
    glm::vec3 offset = transform->position - before.position;
    if (scaled) // along the gizmo entity's own axes, where scaling happens
      offset = turnBefore * (ratio * (glm::inverse(turnBefore) * offset));
    if (turned) {
      offset = turn * offset;
      transform->rotation = eulerOf(turn * rotationOf(*transform));
    }
    if (scaled)
      transform->scale *= ratio;
    transform->position = after.position + offset;
  }
}

void TransformGizmo::drawOn(SystemManager &systemManager, ComponentManager &componentManager) {
  // Cameras place themselves from their Camera component, not the Transform the gizmo would move
  auto *transform = componentManager.tryGet<Transform>(m_entity);
  if (!transform || componentManager.has<Camera>(m_entity))
    return;
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;

  ImGuiIO &io = ImGui::GetIO();
  // Shortcuts, unless a text field has the keyboard, or the camera is being flown: W is forward there, not Move
  if (!io.WantTextInput && !ImGuizmo::IsUsing() && m_resize.axis < 0 &&
      !systemManager.getSystem<CameraSystem>().isNavigating()) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
      m_operation = Operation::Move;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false))
      m_operation = Operation::Rotate;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false))
      m_operation = Operation::Scale;
    if (ImGui::IsKeyPressed(ImGuiKey_T, false))
      m_operation = Operation::Resize;
  }

  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  if (m_operation == Operation::Resize) {
    if (m_view.forEditor) {
      drawResizeHandles(systemManager, componentManager, *transform, view, projection);
    } else { // nothing grabbed while the game has the clicks
      m_resizeHovered = false;
      m_resize.axis = -1;
    }
    return;
  }
  m_resize.axis = -1;
  m_resizeHovered = false;
  glm::mat4 model = systemManager.getSystem<TransformSystem>().calculateModelMatrix(*transform);

  const ImGuizmo::OPERATION operation = m_operation == Operation::Move     ? ImGuizmo::TRANSLATE
                                        : m_operation == Operation::Rotate ? ImGuizmo::ROTATE
                                                                           : ImGuizmo::SCALE;
  // Scaling is always along the entity's own axes; so is rotating while aligning to surfaces, where its up axis is
  // the surface's normal and the ring around it turns the heading
  const ImGuizmo::MODE mode = m_local || operation == ImGuizmo::SCALE || (operation == ImGuizmo::ROTATE && m_align)
                                  ? ImGuizmo::LOCAL
                                  : ImGuizmo::WORLD;
  const float snapStep = operation == ImGuizmo::TRANSLATE ? kSnapStep
                         : operation == ImGuizmo::ROTATE  ? kSnapAngle
                                                          : 0.1f;
  const float snap[3] = {snapStep, snapStep, snapStep};

  place(m_view);
  // The heading kept while aligning to surfaces is the one the entity had when the drag started
  const bool bodyGrab = m_bodyGrab.active && operation == ImGuizmo::TRANSLATE;
  if (!ImGuizmo::IsUsing() && (!bodyGrab || m_bodyGrab.fresh)) {
    m_alignHeading = componentManager.has<Decal>(m_entity) ? surfacePlacement::pictureHeading(rotationOf(*transform))
                                                           : headingAround(rotationOf(*transform));
    m_alignSurface = -1;
    m_alignRotation = rotationOf(*transform);
    m_alignTurned = false;
    m_dragStartRotation = rotationOf(*transform);
    m_dragStartAngles = transform->rotation;
    m_dragRotation = m_dragStartRotation;
  }
  // The rotate gizmo turns the matrix it is given a little every frame. Given the snapped entity, it would be turned
  // back to the step it was on every frame and never get to the next one: it is given the unsnapped rotation of the
  // drag instead, and only what is applied to the entity is snapped.
  if (operation == ImGuizmo::ROTATE)
    model = glm::translate(glm::mat4(1.0f), transform->position) * glm::mat4_cast(m_dragRotation) *
            glm::scale(glm::mat4(1.0f), transform->scale);
  const bool snapping = this->snapping();
  if (ImGuizmo::IsUsing())
    cameraSystem.editorTookCamera();
  // Rotations are snapped here, not by the gizmo (which only steps from where the drag started): see below
  ImGuizmo::Enable(m_view.forEditor); // shown while the game plays, but its clicks are the game's (Alt: the gizmo's)
  const bool gizmoMoved =
      ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation, mode, glm::value_ptr(model),
                           nullptr, snapping && operation != ImGuizmo::ROTATE ? snap : nullptr);
  // Align to surface: dragging the gizmo's center (its free move) follows the cursor over surfaces (off any surface,
  // the gizmo moves it as usual). Only the center: an arrow or a plane square is a request to keep to that axis or
  // plane, and following the surface there would carry the entity somewhere the handle does not point (the cursor's
  // ray passes through the entity, onto whatever is behind it). Every frame of the drag, not only those the gizmo
  // reports a change: a snapped gizmo moves in steps, and the entity would stand still between them while the cursor
  // slid along the surface. The same by the body: the grabbed spot (not the center) stays under the cursor; off any
  // surface, it moves on the plane facing the camera
  if (bodyGrab && !ImGuizmo::IsUsing()) {
    if (m_bodyGrab.fresh) {
      m_bodyGrab.local = glm::inverse(rotationOf(*transform)) * (m_bodyGrab.point - transform->position);
      m_bodyGrab.fresh = false;
    }
    cameraSystem.editorTookCamera();
    // Align on: it rests on the surfaces under the cursor. Off: it moves like the gizmo's center does, the grabbed spot
    // on the plane through it facing the camera, keeping its rotation, stopped by other models when Solid is on
    if (!m_align) {
      Transform wanted = *transform;
      moveGrabFreely(systemManager, componentManager, wanted, m_bodyGrab.point, m_bodyGrab.local, snapping);
      apply(systemManager, componentManager, *transform, wanted, true);
    } else if (!alignToSurface(systemManager, componentManager, *transform, snapping, m_bodyGrab.local)) {
      moveGrabFreely(systemManager, componentManager, *transform, m_bodyGrab.point, m_bodyGrab.local);
    }
    m_bodyGrab.point = transform->position + rotationOf(*transform) * m_bodyGrab.local;
    return;
  }
  if (operation == ImGuizmo::TRANSLATE && m_align && ImGuizmo::IsUsing() &&
      ImGuizmo::GetActiveHandleType() == ImGuizmo::MT_MOVE_SCREEN &&
      alignToSurface(systemManager, componentManager, *transform, snapping))
    return;
  if (!gizmoMoved)
    return;

  // Back to position, rotation and scale. TransformSystem rotates by Y, then X, then Z (qy * qx * qz), which is the
  // order extractEulerAngleYXZ undoes.
  const glm::vec3 scale(glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])),
                        glm::length(glm::vec3(model[2])));
  if (scale.x <= 0.0f || scale.y <= 0.0f || scale.z <= 0.0f)
    return;
  glm::mat4 rotation(1.0f);
  rotation[0] = glm::vec4(glm::vec3(model[0]) / scale.x, 0.0f);
  rotation[1] = glm::vec4(glm::vec3(model[1]) / scale.y, 0.0f);
  rotation[2] = glm::vec4(glm::vec3(model[2]) / scale.z, 0.0f);

  // Only what this operation changes, so moving never nudges the rotation through float round-off
  Transform wanted = *transform;
  if (operation == ImGuizmo::TRANSLATE)
    wanted.position = glm::vec3(model[3]);
  else if (operation == ImGuizmo::ROTATE) {
    m_dragRotation = glm::normalize(glm::quat_cast(rotation));
    wanted.rotation = snapping ? snappedRotation(m_dragRotation)
                               : eulerOf(m_dragRotation); // steady at 90 degrees of pitch, no round-off
  } else
    wanted.scale = scale;
  // The gizmo snaps how far it moved, from where the drag started: an entity at 1.3 went to 1.8 and 2.3, never onto
  // the grid. The axes that changed go onto it instead (world axes: along local ones the grid has no meaning), and a
  // scale that changed to the 0.1 steps (angles: snappedRotation).
  if (snapping) {
    const auto onto = [](float value, float step) {
      const float snapped = std::round(value / step) * step;
      return snapped == 0.0f ? 0.0f : snapped; // not -0
    };
    for (int axis = 0; axis < 3; ++axis) {
      if (operation == ImGuizmo::TRANSLATE && mode == ImGuizmo::WORLD &&
          std::abs(wanted.position[axis] - transform->position[axis]) > 1e-5f)
        wanted.position[axis] = onto(wanted.position[axis], kSnapStep);
      if (operation == ImGuizmo::SCALE && std::abs(wanted.scale[axis] - transform->scale[axis]) > 1e-5f)
        wanted.scale[axis] = std::max(onto(wanted.scale[axis], snapStep), snapStep);
    }
  }
  apply(systemManager, componentManager, *transform, wanted, operation == ImGuizmo::TRANSLATE);
}

namespace {
// The world box of a model as placed (its bounds, rotated and scaled, boxed again along the world axes)
struct WorldBox {
  glm::vec3 min, max;
};

WorldBox worldBox(const Mesh &mesh, const glm::mat4 &matrix) {
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  WorldBox box{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(-std::numeric_limits<float>::max())};
  for (int i = 0; i < 8; ++i) {
    const glm::vec3 corner(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z);
    const glm::vec3 world = glm::vec3(matrix * glm::vec4(corner, 1.0f));
    box.min = glm::min(box.min, world);
    box.max = glm::max(box.max, world);
  }
  return box;
}

bool boxesOverlap(const WorldBox &a, const WorldBox &b) {
  return glm::all(glm::lessThan(a.min, b.max)) && glm::all(glm::lessThan(b.min, a.max));
}

WorldBox merged(const WorldBox &a, const WorldBox &b) { return {glm::min(a.min, b.min), glm::max(a.max, b.max)}; }
} // namespace

bool TransformGizmo::apply(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                           const Transform &wanted, bool translating) {
  // Flattened to nothing on an axis, there is no frame to carry the parts by
  if (!m_solid || glm::any(glm::lessThan(glm::abs(transform.scale), glm::vec3(1e-6f)))) {
    transform = wanted;
    return true;
  }
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const ModelQueries queries(componentManager, resourceSystem, transformSystem);

  // What moves: its model and the models below it (a character selected by its root), carried along as it moves
  std::vector<Entity> parts;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &) {
    if (isHierarchyPart(componentManager, transformSystem, entity, m_entity))
      parts.push_back(entity);
  });
  if (parts.empty()) {
    transform = wanted;
    return true;
  }
  const auto isPart = [&](Entity entity) { return std::find(parts.begin(), parts.end(), entity) != parts.end(); };
  const glm::mat4 fromStart = glm::inverse(transformSystem.calculateModelMatrix(transform));
  // A part's pose with the entity at `pose`
  const auto partPose = [&](Entity part, const Transform &pose) {
    if (part == m_entity)
      return pose;
    return TransformSystem::decompose(transformSystem.calculateModelMatrix(pose) * fromStart *
                                      transformSystem.calculateModelMatrix(componentManager.get<Transform>(part)));
  };
  // The world box of all of it with the entity at `pose`
  const auto boxAt = [&](const Transform &pose) {
    WorldBox box{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(-std::numeric_limits<float>::max())};
    for (Entity part : parts)
      box = merged(box, worldBox(resourceSystem.getMesh(componentManager.get<Model>(part).meshHandle),
                                 transformSystem.calculateModelMatrix(partPose(part, pose))));
    return box;
  };
  const auto touches = [&](const Transform &pose, Entity other) {
    for (Entity part : parts)
      if (queries.intersects(part, partPose(part, pose), other))
        return true;
    return false;
  };

  // Models it already cuts into (a floor it is sunk into a little) cannot block every move, or it would be stuck:
  // it may leave them or slide along them, just not sink deeper. Their boxes judge "deeper".
  std::vector<Entity> alreadyIn;
  std::vector<WorldBox> alreadyInBoxes;
  const WorldBox startBox = boxAt(transform);
  componentManager.forEachComponent<Model>([&](Entity entity, Model &other) {
    const auto *otherTransform = componentManager.tryGet<Transform>(entity);
    if (isPart(entity) || !otherTransform || componentManager.has<Hidden>(entity))
      return;
    const WorldBox box =
        worldBox(resourceSystem.getMesh(other.meshHandle), transformSystem.calculateModelMatrix(*otherTransform));
    if (boxesOverlap(startBox, box) && touches(transform, entity)) {
      alreadyIn.push_back(entity);
      alreadyInBoxes.push_back(box);
    }
  });
  const auto blocks = [&](Entity entity) {
    return !isPart(entity) && std::find(alreadyIn.begin(), alreadyIn.end(), entity) == alreadyIn.end();
  };

  if (!translating) {
    // Whether a pose cuts into another model, or deeper into one it already cuts into (by their boxes: sticking out
    // past one side of it at the start, it may not reach further in on that side)
    // What could be in the way, with its box: only those its box reaches are tested triangle by triangle
    std::vector<std::pair<Entity, WorldBox>> others;
    componentManager.forEachComponent<Model>([&](Entity entity, Model &other) {
      const auto *otherTransform = componentManager.tryGet<Transform>(entity);
      if (otherTransform && blocks(entity) && !componentManager.has<Hidden>(entity))
        others.emplace_back(entity, worldBox(resourceSystem.getMesh(other.meshHandle),
                                             transformSystem.calculateModelMatrix(*otherTransform)));
    });
    const auto collidesAt = [&](const Transform &pose) {
      const WorldBox now = boxAt(pose);
      for (const auto &[entity, box] : others)
        if (boxesOverlap(now, box) && touches(pose, entity))
          return true;
      for (const WorldBox &box : alreadyInBoxes)
        for (int axis = 0; axis < 3; ++axis) {
          const bool fromAbove = startBox.max[axis] > box.max[axis] && startBox.min[axis] > box.min[axis];
          const bool fromBelow = startBox.min[axis] < box.min[axis] && startBox.max[axis] < box.max[axis];
          if ((fromAbove && now.min[axis] < startBox.min[axis] - 1e-4f) ||
              (fromBelow && now.max[axis] > startBox.max[axis] + 1e-4f))
            return true;
        }
      return false;
    };

    // Rotation and scale: all or nothing
    if (collidesAt(wanted))
      return false;
    transform = wanted;
    return true;
  }

  // Moving: one axis at a time, each stopped where its triangles first touch another model's, so the rest of the
  // move still happens and the entity slides along what it hits. The whole path is swept: a big (snapped) step
  // cannot jump through a thin wall.
  Transform pose = transform;
  for (int axis = 0; axis < 3; ++axis) {
    glm::vec3 delta(0.0f);
    delta[axis] = wanted.position[axis] - pose.position[axis];
    if (delta[axis] == 0.0f)
      continue;
    float fraction = 1.0f;
    for (Entity part : parts)
      fraction = std::min(fraction, queries.sweep(part, partPose(part, pose), delta, blocks).fraction);

    // Not deeper into what it already cuts into: sticking out past its top (resting on a floor), no further down,
    // and so on for each side. Within it (a room) or across it on this axis there is nothing to sink into.
    const WorldBox here = boxAt(pose);
    for (const WorldBox &box : alreadyInBoxes) {
      const bool inside = here.min[axis] >= box.min[axis] && here.max[axis] <= box.max[axis];
      const bool around = here.min[axis] <= box.min[axis] && here.max[axis] >= box.max[axis];
      if (inside || around)
        continue;
      if ((here.max[axis] > box.max[axis] && delta[axis] < 0.0f) ||
          (here.min[axis] < box.min[axis] && delta[axis] > 0.0f))
        fraction = 0.0f;
    }
    pose.position[axis] += delta[axis] * fraction;
  }
  transform.position = pose.position;
  return true;
}

namespace {
// Where the entity goes when scaled to newScale with one point of its own frame (before scale) kept in place
glm::vec3 oneSidedScalePosition(SystemManager &systemManager, const Transform &transform, const glm::vec3 &newScale,
                                const glm::vec3 &fixedPoint) {
  // The entity's own axes (unit length): its rotation alone
  Transform rotationOnly = transform;
  rotationOnly.position = glm::vec3(0.0f);
  rotationOnly.scale = glm::vec3(1.0f);
  const glm::mat3 axes(systemManager.getSystem<TransformSystem>().calculateModelMatrix(rotationOnly));
  // The fixed point stays put: position + axes * (scale * point) is the same before and after
  glm::vec3 position = transform.position;
  for (int axis = 0; axis < 3; ++axis)
    position += axes[axis] * ((transform.scale[axis] - newScale[axis]) * fixedPoint[axis]);
  return position;
}
} // namespace

Transform TransformGizmo::resizedTransform(SystemManager &systemManager, float offset) const {
  Transform result = m_resize.start;
  const int axis = m_resize.axis;
  const float localSize = m_resize.high[axis] - m_resize.low[axis];
  if (axis < 0 || localSize <= 0.0f)
    return result;
  // The face moves `offset` outward: the size along the axis changes by that much, at least a sliver remaining
  const float startSize = localSize * m_resize.start.scale[axis];
  if (std::abs(startSize) < 1e-6f) // flattened: no size to grow from
    return result;
  const float size = std::max(startSize + offset, 0.01f);
  glm::vec3 scale = m_resize.start.scale;
  scale[axis] = m_resize.start.scale[axis] * size / startSize;
  result.scale = scale;
  // The opposite face stays: the low one when dragging the high face, and the other way round
  result.position =
      oneSidedScalePosition(systemManager, m_resize.start, scale, m_resize.side > 0.0f ? m_resize.low : m_resize.high);
  return result;
}

void TransformGizmo::drawResizeHandles(SystemManager &systemManager, ComponentManager &componentManager,
                                       Transform &transform, const glm::mat4 &view, const glm::mat4 &projection) {
  ImGuiIO &io = ImGui::GetIO();
  // The faces of what scales with it: its model and those below it (a character selected by its root), not the
  // capsule, which keeps its size. Kept from the start while a face is dragged.
  glm::vec3 low = m_resize.low, high = m_resize.high;
  const bool boxed = m_resize.axis >= 0 || hierarchyBounds(systemManager, componentManager, m_entity, low, high, false);
  if (!boxed || m_view.rect.z <= 0.0f || m_view.rect.w <= 0.0f) {
    m_resize.axis = -1;
    m_resizeHovered = false;
    return;
  }
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const glm::mat4 toWorld = transformSystem.calculateModelMatrix(transform);
  const glm::mat4 toClip = projection * view;
  const glm::vec3 center = (low + high) * 0.5f;
  Transform rotationOnly = transform;
  rotationOnly.position = glm::vec3(0.0f);
  rotationOnly.scale = glm::vec3(1.0f);
  const glm::mat3 axes(transformSystem.calculateModelMatrix(rotationOnly));

  auto toScreen = [&](const glm::vec3 &world, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(world, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = m_view.fromClip(clip);
    return true;
  };

  // The six handles: each face's center, the cursor's nearest one within reach
  constexpr float kRadius = 7.0f;
  struct Handle {
    int axis;
    float side;
    glm::vec3 world;
    ImVec2 screen;
  };
  std::vector<Handle> handles;
  int hovered = -1;
  float hoveredDistance = kRadius + 3.0f;
  for (int axis = 0; axis < 3; ++axis)
    for (float side : {1.0f, -1.0f}) {
      glm::vec3 local = center;
      local[axis] = side > 0.0f ? high[axis] : low[axis];
      Handle handle{axis, side, glm::vec3(toWorld * glm::vec4(local, 1.0f)), ImVec2()};
      if (!toScreen(handle.world, handle.screen))
        continue;
      const float distance = std::hypot(io.MousePos.x - handle.screen.x, io.MousePos.y - handle.screen.y);
      if (distance < hoveredDistance && !m_view.mouseOnPanels) {
        hoveredDistance = distance;
        hovered = static_cast<int>(handles.size());
      }
      handles.push_back(handle);
    }
  m_resizeHovered = hovered >= 0;

  // Grab
  if (m_resize.axis < 0 && hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    m_resize.axis = handles[hovered].axis;
    m_resize.side = handles[hovered].side;
    m_resize.start = transform;
    m_resize.faceStart = handles[hovered].world;
    m_resize.direction = glm::normalize(axes[m_resize.axis] * m_resize.side);
    m_resize.applied = 0.0f;
    m_resize.low = low;
    m_resize.high = high;
    systemManager.getSystem<CameraSystem>().editorTookCamera();
  }

  // Drag: the face follows the point of its line nearest to the cursor's ray
  if (m_resize.axis >= 0) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      m_resize.axis = -1;
    } else {
      const glm::vec2 ndc = m_view.toNdc(io.MousePos);
      const glm::mat4 inverse = glm::inverse(toClip);
      glm::vec4 nearPoint = inverse * glm::vec4(ndc, 0.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
      nearPoint /= nearPoint.w;
      farPoint /= farPoint.w;
      const glm::vec3 rayOrigin(nearPoint), rayDir = glm::normalize(glm::vec3(farPoint - nearPoint));
      // Closest points of the face's line (faceStart + direction * t) and the ray
      const glm::vec3 w0 = m_resize.faceStart - rayOrigin;
      const float b = glm::dot(m_resize.direction, rayDir), d = glm::dot(m_resize.direction, w0),
                  e = glm::dot(rayDir, w0);
      const float denominator = 1.0f - b * b;
      if (denominator > 1e-4f) { // not looking straight along the line
        float offset = (b * e - d) / denominator;
        if (snapping())
          offset = std::round(offset / 0.5f) * 0.5f;
        Transform wanted = resizedTransform(systemManager, offset);
        Transform result = transform;
        if (apply(systemManager, componentManager, result, wanted, false)) {
          m_resize.applied = offset;
        } else {
          // Solid refused it: grow as far as it fits between where it is and where the cursor wants it
          float fits = m_resize.applied, blocked = offset;
          for (int step = 0; step < 12; ++step) {
            const float middle = (fits + blocked) * 0.5f;
            Transform candidate = transform;
            if (apply(systemManager, componentManager, candidate, resizedTransform(systemManager, middle), false))
              fits = middle;
            else
              blocked = middle;
          }
          m_resize.applied = fits;
          result = resizedTransform(systemManager, fits);
        }
        transform = result;
      }
    }
  }

  // Drawn last, at the faces as they are now
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const ImU32 colors[3] = {IM_COL32(230, 70, 70, 255), IM_COL32(80, 200, 90, 255), IM_COL32(70, 120, 240, 255)};
  for (size_t i = 0; i < handles.size(); ++i) {
    const Handle &handle = handles[i];
    const bool active = m_resize.axis == handle.axis && m_resize.side == handle.side;
    ImVec2 screen = handle.screen;
    if (active) { // the dragged face has moved since the handles were placed
      glm::vec3 local = center;
      local[handle.axis] = handle.side > 0.0f ? high[handle.axis] : low[handle.axis];
      toScreen(glm::vec3(transformSystem.calculateModelMatrix(transform) * glm::vec4(local, 1.0f)), screen);
    }
    drawList->AddCircleFilled(screen, kRadius, colors[handle.axis]);
    if (active || static_cast<int>(i) == hovered)
      drawList->AddCircle(screen, kRadius + 2.5f, IM_COL32(255, 255, 255, 230), 0, 2.0f);
  }
}

glm::vec3 TransformGizmo::snappedRotation(const glm::quat &dragged) const {
  // A turn that changed one angle only (about the world's up: the heading, whatever the entity's tilt; or one axis of
  // an entity that is not tilted otherwise) puts that angle on the 15 degree steps: a crate at 7 degrees goes to 0 or
  // 15, not 22. Wrapped, so 179 to -179 is a change of 2.
  const glm::vec3 angles = eulerOf(dragged);
  int changed = -1, count = 0;
  for (int axis = 0; axis < 3; ++axis) {
    const float difference = std::remainder(angles[axis] - m_dragStartAngles[axis], 360.0f);
    if (std::abs(difference) > 1e-3f) {
      changed = axis;
      ++count;
    }
  }
  if (count == 0)
    return m_dragStartAngles;
  if (count == 1) {
    glm::vec3 snapped = angles;
    snapped[changed] = std::round(angles[changed] / kSnapAngle) * kSnapAngle;
    if (snapped[changed] == 0.0f || std::abs(snapped[changed]) == 360.0f)
      snapped[changed] = 0.0f;
    return snapped;
  }
  // A turn that moved several angles at once (a ring tilted with the entity): rounding each would not be the turn the
  // ring made, so the turn itself goes to 15 degree steps, around its own axis, from where the drag started
  const glm::quat turn = glm::normalize(dragged * glm::inverse(m_dragStartRotation));
  const float angle = 2.0f * std::acos(std::clamp(std::abs(turn.w), 0.0f, 1.0f));
  if (angle < 1e-5f)
    return m_dragStartAngles;
  const glm::vec3 axis = glm::normalize(glm::vec3(turn.x, turn.y, turn.z) * (turn.w < 0.0f ? -1.0f : 1.0f));
  const float stepped = glm::radians(std::round(glm::degrees(angle) / kSnapAngle) * kSnapAngle);
  return eulerOf(glm::angleAxis(stepped, axis) * m_dragStartRotation);
}

bool TransformGizmo::alignToSurface(SystemManager &systemManager, ComponentManager &componentManager,
                                    Transform &transform, bool snapped, const glm::vec3 &grab) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  const ImGuiIO &io = ImGui::GetIO();
  glm::vec3 boundsMin, boundsMax; // the whole of it: a character selected by its root rests on its feet
  if (!camera || m_view.rect.z <= 0.0f || m_view.rect.w <= 0.0f)
    return false;
  // Without a model (a light, an empty, a sound) its origin goes on the surface, and it keeps its rotation; a picture
  // (Decal) lies on it
  const bool picture = componentManager.has<Decal>(m_entity);
  const bool point = picture || !hierarchyBounds(systemManager, componentManager, m_entity, boundsMin, boundsMax);
  if (point)
    boundsMin = boundsMax = glm::vec3(0.0f);

  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const glm::mat4 viewProjection = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);

  // The cursor's ray
  const glm::vec2 ndc = m_view.toNdc(io.MousePos);
  const glm::mat4 inverse = glm::inverse(viewProjection);
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, 0.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  const glm::vec3 origin(nearPoint);
  const glm::vec3 direction = glm::normalize(glm::vec3(farPoint - nearPoint));

  // Surfaces of anything but what is being moved: the entity, the other selected ones, and their children (a
  // prefab's parts), which it would otherwise climb onto
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const auto other = [&](Entity entity) {
    for (int guard = 0; guard < 256 && entity != -1; ++guard) {
      if (entity == m_entity || m_editor.isSelected(entity))
        return false;
      entity = transformSystem.getParent(componentManager, entity);
    }
    return true;
  };
  const ModelQueries queries(componentManager, resourceSystem, transformSystem);
  const auto hit = queries.raycast(origin, direction, std::numeric_limits<float>::max(), other);
  if (!hit)
    return false;
  const glm::vec3 normal = hit->normal;

  // R and T while dragging (not while a text field has the keyboard). R turns it 90 degrees around the surface's
  // normal; T, without Tilt, tips it 90 degrees around the surface axis nearest the camera's right.
  if (!io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
      if (m_alignTilt)
        m_alignHeading += 90.0f;
      else
        m_alignRotation = glm::angleAxis(glm::radians(90.0f), normal) * m_alignRotation;
      m_alignTurned = true;
    }
    if (!m_alignTilt && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
      const glm::vec3 right(glm::inverse(cameraSystem.getViewMatrix(*camera))[0]);
      const glm::vec3 axis = right - normal * glm::dot(right, normal);
      if (glm::length(axis) > 1e-4f) {
        m_alignRotation = glm::angleAxis(glm::radians(90.0f), glm::normalize(axis)) * m_alignRotation;
        m_alignTurned = true;
      }
    }
  }

  // Tilt: its up (+Y) along the surface's normal, keeping the heading it had when the drag started (to 15 degrees
  // when snapping: the rotation around the normal). Otherwise the rotation it has, which only R and T change.
  glm::quat rotation = m_alignRotation;
  if (m_alignTilt) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float headingDegrees = snapped ? std::round(m_alignHeading / kSnapAngle) * kSnapAngle : m_alignHeading;
    rotation = picture ? surfacePlacement::pictureRotation(normal, headingDegrees)
                       : glm::rotation(up, normal) * glm::angleAxis(glm::radians(headingDegrees), up);
  }

  // The gizmo's center (the origin) stays under the cursor: on the cursor's ray, as high above the surface it points
  // at as the entity's base is below its origin, while that surface is under the center. Whether it can be is decided
  // when the cursor comes onto a surface (with a ray not along it). On one too small for it (a pillar's top or a head
  // seen from low, where the held center is in front of it), or with the ray running along the surface, the entity
  // follows the spot pointed at instead, its origin over it, so it moves freely there. Near the edge of a surface it
  // holds on, it is slid back towards that spot, the least that puts the center over the surface again: it always rests
  // on the surface you point at, without jumping.
  const float height = surfacePlacement::supportDistance(boundsMin, boundsMax, transform.scale, rotation, normal);
  // The grabbed spot as the entity will rest (its own frame turned by that rotation); zero for the gizmo's center
  const glm::vec3 grabbed = rotation * grab;
  const glm::vec3 grabbedAlong = normal * glm::dot(grabbed, normal);
  constexpr float kLift = 0.01f; // the ray down starts a little above the center, for an entity whose base is it
  const auto onSurface = [&](const glm::vec3 &at) {
    const auto below = queries.raycast(at + normal * kLift, -normal, std::numeric_limits<float>::max(), other);
    // The surface pointed at, or another in its plane (a floor of several tiles)
    return below && glm::dot(below->normal, normal) > 0.99f &&
           std::abs(below->distance - kLift - height) < 0.01f + 0.01f * height;
  };
  glm::vec3 center;
  const bool canHold = surfacePlacement::grabbedOrigin(origin, direction, hit->point, normal, height, grabbed, center);
  if (canHold && hit->entity != m_alignSurface) { // with the ray along the surface, decided once it is not
    m_alignSurface = hit->entity;
    m_alignHeld = onSurface(center);
  }
  const glm::vec3 overHit = hit->point + normal * height - (grabbed - grabbedAlong); // the grabbed spot over the hit
  glm::vec3 position = canHold && m_alignHeld ? surfacePlacement::slideToSupport(center, overHit, onSurface) : overHit;
  if ((m_alignTilt && (picture || !point)) || m_alignTurned)
    transform.rotation = eulerOf(rotation);

  // When snapping, the spot under its origin goes to the grid of the model it rests on, and the origin follows
  if (snapped) {
    glm::quat frameRotation(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 frameOrigin(0.0f);
    if (const Transform *surface = componentManager.tryGet<Transform>(hit->entity)) {
      const glm::mat4 world = transformSystem.calculateModelMatrix(*surface);
      frameRotation = glm::quat_cast(glm::mat3(glm::normalize(glm::vec3(world[0])), glm::normalize(glm::vec3(world[1])),
                                               glm::normalize(glm::vec3(world[2]))));
      frameOrigin = glm::vec3(world[3]);
    }
    position =
        surfacePlacement::snapInFrame(position - normal * height, normal, frameRotation, frameOrigin, kSnapStep) +
        normal * height;
  }
  transform.position = position;
  return true;
}

// No surface under the cursor: the grabbed spot goes where the cursor's ray meets the plane facing the camera through
// where the spot was
void TransformGizmo::moveGrabFreely(SystemManager &systemManager, ComponentManager &componentManager,
                                    Transform &transform, const glm::vec3 &point, const glm::vec3 &local,
                                    bool snapped) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera || m_view.rect.z <= 0.0f || m_view.rect.w <= 0.0f)
    return;
  const glm::mat4 cameraToWorld = glm::inverse(cameraSystem.getViewMatrix(*camera));
  const glm::vec3 forward = -glm::normalize(glm::vec3(cameraToWorld[2]));
  const glm::mat4 inverse =
      glm::inverse(cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera));
  const glm::vec2 ndc = m_view.toNdc(ImGui::GetIO().MousePos);
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, 0.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  const glm::vec3 origin(nearPoint), direction = glm::normalize(glm::vec3(farPoint - nearPoint));
  // Absurdly far along the ray, the entity just stays where it was
  const float facing = glm::dot(direction, forward);
  if (std::abs(facing) < 1e-4f)
    return;
  const float along = glm::dot(point - origin, forward) / facing;
  constexpr float kFarthest = 500.0f;
  if (along <= 0.0f || along > kFarthest)
    return;
  transform.position = origin + direction * along - rotationOf(transform) * local;
  if (snapped) // onto the grid, like the gizmo's snapped moves
    transform.position = glm::round(transform.position / kSnapStep) * kSnapStep;
}
