#pragma once
// "Edit in viewport", as every component's section has it (lights, emitters, hitboxes, hurtboxes, joints, nav links):
// the component's points over the scene, each a dot to click or drag; the gizmo on the one picked; the dots that slide
// to change a length (a capsule's radius, a light's range); and the drag of a capsule by its body. What a point is and
// how it is written back is each section's own.

#include "editor/editorView.h"
#include <glm/glm.hpp>
#include <optional>
#include <utility>
#include <vector>

class TransformGizmo;

// A direction with its heading (about +Y) and its pitch on steps of `degrees`
glm::vec3 snappedDirection(const glm::vec3 &direction, float degrees);
// How far along the ray (`direction` unit) a capsule is hit, 0 from inside it; nothing when it is missed
std::optional<float> rayHitsCapsule(const glm::vec3 &origin, const glm::vec3 &direction, const glm::vec3 &a,
                                    const glm::vec3 &b, float radius);

class ComponentHandles {
public:
  explicit ComponentHandles(TransformGizmo &gizmo) : m_gizmo(gizmo) {}

  struct Point {
    glm::vec3 at{0.0f}; // world
    const char *name = "";
    bool turns = false; // a direction: its dot is at the end of its arrow, its gizmo where the arrow starts
  };

  // Each frame, before the rest
  void begin(const EditorView &view, const glm::mat4 &viewMatrix, const glm::mat4 &projection);
  // A dot that slides along a line and stands for a length: `value` from `from` along `side` (unit)
  struct Slider {
    glm::vec3 from{0.0f};
    glm::vec3 side{1.0f, 0.0f, 0.0f};
    float value = 0.0f;
    const char *name = "";
    bool snaps = true; // to the snap step (false: the caller snaps what the length means, an angle)
  };
  struct Capsule { // world
    glm::vec3 a{0.0f}, b{0.0f};
    float radius = 0.0f;
  };
  Slider thickness(const Capsule &capsule) const; // the one on a capsule's outline that makes it thicker
  // A direction from `from` across `axis` and across the view, so what is there is seen from the side
  glm::vec3 across(const glm::vec3 &from, const glm::vec3 &axis) const;

  // Draws the dots and returns the one picked: `active`, or another that was pressed in this frame, which the gizmo
  // then takes, so one press picks a point and drags it. `sliders`: those slide() is called with next; the nearest dot
  // of them all has the press
  int points(const std::vector<Point> &points, int active, const std::vector<Slider> &sliders = {});
  // Draws the sliders' dots and returns the one being dragged, and its new value. After points(), before the gizmo
  struct Slid {
    int index;
    float value;
  };
  std::optional<Slid> slide(const std::vector<Slider> &sliders);
  // The capsule under the cursor (its index, -1 for none), when neither a dot nor the gizmo is; a press on it is then
  // the caller's
  int capsuleUnderCursor(const std::vector<Capsule> &capsules);
  glm::vec3 hitPoint() const { return m_hitPoint; } // where on that capsule

  // Dragging by the body: from a press on `point` until the button is up, the point follows the cursor on the plane
  // through it that faces the camera, and the gizmo waits
  void grab(const glm::vec3 &point);
  bool grabbing() const { return m_grab.active; }
  // The button is up: whatever was dragged is let go, even if it is gone and begin() is not called for it again
  void release();
  std::optional<glm::vec3> grabbed(const glm::vec3 &place, float step = 0.0f);

  // The gizmo at `place`, whose axes are the component's own (used with Local axes on), and what it was dragged to
  std::optional<glm::vec3> move(const glm::mat4 &place);
  // Turns the Y axis of `place`: the direction it has now, unit
  std::optional<glm::vec3> turn(const glm::mat4 &place);
  // Turns all of its axes, about themselves
  std::optional<glm::mat4> turnFrame(const glm::mat4 &place);

  // How far a snapped handle goes at a time (the gizmo's own steps are for whole objects): world units and degrees
  void drawSteps(bool turns);
  float step() const { return m_step; }
  float angle() const { return m_angle; }
  void setSteps(float step, float angle);

private:
  std::optional<ImVec2> toScreen(const glm::vec3 &world) const;
  std::pair<glm::vec3, glm::vec3> rayAt(const glm::vec2 &mouse) const; // from where, and which way (unit)
  bool free() const; // the mouse is the editor's, over the view, and nothing is being dragged

  TransformGizmo &m_gizmo;
  EditorView m_view;
  glm::mat4 m_viewMatrix{1.0f}, m_projection{1.0f}, m_toClip{1.0f};
  glm::vec3 m_rayOrigin{0.0f}, m_rayDirection{0.0f, 0.0f, -1.0f};
  float m_step = 0.05f, m_angle = 15.0f;
  bool m_onDot = false;    // a dot, or the point the gizmo is on, is under the cursor
  int m_onSlider = -1;     // the slider whose dot is, and nearer than the points
  bool m_gizmoOff = false; // this frame the mouse is a slider's or drags a body
  // While the gizmo is dragged: the axes it started with (a capsule's turn as its end moves), or the turn as dragged
  // (what is written back is snapped)
  glm::mat4 m_held{1.0f};
  // The press that is held: until the mouse moves it only picks, and changes nothing
  glm::vec2 m_press{0.0f};
  bool m_dragged = false;
  struct SlideDrag {
    int index = -1;       // of the slider, -1 for none
    glm::vec3 side{0.0f}; // as it was pressed: seen from elsewhere it may be another
    float offset = 0.0f;  // from the spot grabbed to the value
  } m_slide;
  struct Grab {
    bool active = false;
    glm::vec3 point{0.0f};           // the spot pressed
    std::optional<glm::vec3> origin; // where what it moves was
  } m_grab;
  glm::vec3 m_hitPoint{0.0f};
};
