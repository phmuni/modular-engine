#pragma once
// The gizmo that moves, turns, scales and resizes the selection, with Snap, Solid and Align to surface, and the drag of
// an object by its body. The editor's other gizmos (a scene, an area, a joint, a Nav Link) are placed through it too,
// so it knows when a click is a gizmo's.

#include "components/transform.h"
#include "editor/editorView.h"
#include "foundation/ecs/entityManager.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

class ComponentManager;
class EditorUISystem;
class Engine;
class SystemManager;

class TransformGizmo {
public:
  enum class Operation { Move, Rotate, Scale, Resize };

  explicit TransformGizmo(EditorUISystem &editor) : m_editor(editor) {}

  Operation operation() const { return m_operation; }
  void setOperation(Operation operation) { m_operation = operation; }
  void drawControls();                     // in the Properties panel
  static constexpr float kSnapStep = 0.5f; // of the Snap option, in units
  bool snapping() const;                   // the Snap option, or Ctrl held
  bool local() const { return m_local; }   // the Local axes option
  void setLocal(bool local) { m_local = local; }
  void setSnap(bool snap) { m_snap = snap; }
  // Moving, turning and resizing stop against other models
  void setSolid(bool enabled) { m_solid = enabled; }
  bool align() const { return m_align; }
  void setAlign(bool enabled) { m_align = enabled; }

  // Once a frame, before any gizmo is drawn
  void newFrame() { m_shown = m_claimed = false; }
  // A handle drawn beside the gizmo (ComponentHandles) is under the cursor: a press there is not for what is behind it
  void claimPress() { m_claimed = true; }
  // Makes the ImGuizmo calls that follow draw in the view, taking the mouse only while its clicks are the editor's
  void begin(const EditorView &view);
  // The selection's gizmo: move (W), rotate (E), scale (R) or resize (T), in world or local axes. It acts on one entity
  // (the primary, or its topmost selected ancestor); what it does to that entity's transform is then done to the rest
  // of the selection around it, so they move, turn and scale together.
  void draw(SystemManager &systemManager, ComponentManager &componentManager, const EditorView &view);

  bool hovered() const;    // the cursor is on a gizmo or a resize handle
  bool takesPress() const; // likewise, or one is being dragged: a press is not for what is behind it
  bool resizing() const { return m_resize.axis >= 0; }
  void hideHandles() { m_resizeHovered = false; } // not drawn this frame
  void letGo();                                   // of a face being resized: the selection changed
  void letGoOfAll();                              // of the body too: the selected entity is gone

  // Dragging by the body (Move, whatever the Align toggle says): pressing on a model and dragging it keeps the grabbed
  // point under the cursor (not the entity's center, which for a tall one is far from the floor it should rest on).
  // `point` is the spot pressed (world); released without a drag, the selection becomes `collapseTo` (-1: stays)
  void pressBody(const glm::vec3 &point, Entity collapseTo);
  // Starts, ends and cancels the body grab from the mouse; begins the undo step of a drag
  void updateBodyGrab(Engine &engine, bool forEditor);

private:
  void place(const EditorView &view);
  void drawOn(SystemManager &systemManager, ComponentManager &componentManager);
  // Carries the change that took `before` to `after` (the gizmo entity's transform) over to the other selected roots
  void follow(ComponentManager &componentManager, const Transform &before, const Transform &after);
  // Applies a change to the transform: as is, or kept out of other models when Solid is on. Returns false when Solid
  // refused a rotation or scale
  bool apply(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
             const Transform &wanted, bool translating);
  // The rotate gizmo's result with Snap on, as angles: on the 15 degree steps when the turn changed one angle, else
  // the turn itself in 15 degree steps from where the drag started
  glm::vec3 snappedRotation(const glm::quat &dragged) const;

  // Places the entity on the surface under the cursor; false if there is none. With `snapped`, its place on the surface
  // goes to the grid of the model under it (0.5 units along the surface) and its heading to 15 degrees. `grab`: the
  // point of the entity held under the cursor, an offset from its origin in its own frame (zero: the origin)
  bool alignToSurface(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                      bool snapped, const glm::vec3 &grab = glm::vec3(0.0f));
  // The grabbed spot onto the cursor's ray, on the plane through it facing the camera; `snapped` puts it on the Snap
  // grid. `point` is the grabbed spot now (world), `local` the same in the entity's own frame
  void moveGrabFreely(SystemManager &systemManager, Transform &transform, const glm::vec3 &point,
                      const glm::vec3 &local, bool snapped = false);

  void drawResizeHandles(SystemManager &systemManager, ComponentManager &componentManager, Transform &transform,
                         const glm::mat4 &view, const glm::mat4 &projection);
  // The transform with the dragged face moved `offset` outward from where it started
  Transform resizedTransform(SystemManager &systemManager, float offset) const;

  EditorUISystem &m_editor;
  EditorView m_view; // as of this frame's draw
  Operation m_operation = Operation::Move;
  Entity m_entity = -1; // what it sits on
  bool m_shown = false; // one was drawn this frame, so ImGuizmo::IsOver means something
  bool m_local = false;
  bool m_snap = false;
  bool m_solid = false;
  // On by default: dragging an object by its body rests it on what is under the cursor (off, it moves on the screen
  // plane through the grabbed spot, and a drag down and towards the camera would take it through the floor)
  bool m_align = true;
  bool m_alignTilt = true; // tilt the entity to the slope (else it keeps its rotation)

  // The entity's rotation and angles when the gizmo drag started: snapped rotations are measured from it
  glm::quat m_dragStartRotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 m_dragStartAngles{0.0f};
  glm::quat m_dragRotation{1.0f, 0.0f, 0.0f, 0.0f}; // the rotate gizmo's unsnapped rotation during the drag

  float m_alignHeading = 0.0f; // degrees around +Y, from when the drag started; R adds 90 in Tilt mode
  // The rotation the entity keeps without Tilt: from when the drag started, turned by R and T
  glm::quat m_alignRotation{1.0f, 0.0f, 0.0f, 0.0f};
  bool m_alignTurned = false; // R or T changed m_alignRotation during this drag
  // The surface the cursor points at, and whether the gizmo's center is held on the cursor over it (decided when the
  // cursor comes onto it: true when the held center is over it then; else the entity follows the spot pointed at)
  Entity m_alignSurface = -1;
  bool m_alignHeld = false;

  struct BodyGrab {
    bool pending = false;   // pressed on a model; a drag past a few pixels starts the grab
    bool active = false;    // dragging
    bool fresh = false;     // the first frame of the drag: the grab point is taken from the entity as it is
    Entity collapseTo = -1; // released without a drag, the selection becomes this one (a click on a selected one)
    glm::vec2 start{0.0f};  // where the press was (window units)
    glm::vec3 point{0.0f};  // the spot pressed, world space; then the grabbed point as last placed
    glm::vec3 local{0.0f};  // the grab: the pressed spot from the entity's origin, in its own frame
  } m_bodyGrab;

  // Resize (T): a handle on each face of the model; dragging one moves that face alone, the opposite one stays
  struct ResizeDrag {
    int axis = -1;                   // the entity's own axis of the face being dragged, -1 when none
    float side = 1.0f;               // +1: the face at the high end of that axis, -1: the low end
    Transform start;                 // the transform when the drag began
    glm::vec3 faceStart;             // the face's center then, world space
    glm::vec3 direction;             // the face's outward normal, world space
    float applied = 0.0f;            // how far the face has moved so far (world units, outward)
    glm::vec3 low{0.0f}, high{0.0f}; // the box resized (its models, hierarchyBounds) when the drag began
  } m_resize;
  bool m_claimed = false;       // see claimPress
  bool m_resizeHovered = false; // the cursor is on a handle this frame (a click there drags, not selects)
};
