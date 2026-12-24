#include "editor/componentHandles.h"

#include "editor/transformGizmo.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>
#include <imgui/imgui_internal.h>
#include <tuple>

namespace {
constexpr float kDot = 5.0f, kReach = 10.0f; // pixels: a dot's radius, and how near the cursor has to be
constexpr float kDragStart = 2.0f;           // pixels the mouse moves before a press is a drag
constexpr float kMinStep = 0.001f, kMaxStep = 10.0f, kMinAngle = 0.5f, kMaxAngle = 90.0f;

float distanceTo(const ImVec2 &point) {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  return std::hypot(mouse.x - point.x, mouse.y - point.y);
}

void drawDot(const ImVec2 &at, unsigned color, const char *label) {
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  drawList->AddCircleFilled(at, kDot, color);
  drawList->AddCircle(at, kDot + 1.0f, IM_COL32(20, 20, 20, 255), 0, 1.5f);
  if (label) {
    const ImVec2 text(at.x + kReach + 2.0f, at.y - ImGui::GetTextLineHeight() * 0.5f);
    drawList->AddText(ImVec2(text.x + 1.0f, text.y + 1.0f), IM_COL32(0, 0, 0, 220), label);
    drawList->AddText(text, IM_COL32(255, 255, 255, 255), label);
  }
}

const unsigned kDotColor = IM_COL32(240, 240, 240, 230), kHoveredColor = IM_COL32(255, 200, 60, 255);
} // namespace

glm::vec3 snappedDirection(const glm::vec3 &direction, float degrees) {
  const float length = glm::length(direction);
  if (!(length > 1e-6f) || !(degrees > 0.0f))
    return direction;
  const glm::vec3 unit = direction / length;
  const auto onto = [degrees](float radians) {
    return glm::radians(std::round(glm::degrees(radians) / degrees) * degrees);
  };
  const float pitch = onto(std::asin(glm::clamp(unit.y, -1.0f, 1.0f)));
  const float heading = std::hypot(unit.x, unit.z) > 1e-5f ? onto(std::atan2(unit.x, unit.z)) : 0.0f;
  return glm::normalize(
      glm::vec3(std::cos(pitch) * std::sin(heading), std::sin(pitch), std::cos(pitch) * std::cos(heading)));
}

std::optional<float> rayHitsCapsule(const glm::vec3 &origin, const glm::vec3 &direction, const glm::vec3 &a,
                                    const glm::vec3 &b, float radius) {
  const auto sphere = [&](const glm::vec3 &center) -> std::optional<float> {
    const glm::vec3 to = origin - center;
    const float half = glm::dot(to, direction), c = glm::dot(to, to) - radius * radius;
    if (c <= 0.0f)
      return 0.0f;
    const float root = half * half - c;
    return root >= 0.0f && half <= 0.0f ? std::optional<float>(-half - std::sqrt(root)) : std::nullopt;
  };
  std::optional<float> nearest;
  const auto take = [&nearest](const std::optional<float> &hit) {
    if (hit && (!nearest || *hit < *nearest))
      nearest = hit;
  };
  take(sphere(a));
  take(sphere(b));
  const glm::vec3 axis = b - a;
  const float length = glm::length(axis);
  if (length > 1e-6f) { // the side: a circle, seen along the axis
    const glm::vec3 along = axis / length, to = origin - a;
    const float toAlong = glm::dot(to, along), directionAlong = glm::dot(direction, along);
    const glm::vec3 across = to - along * toAlong, moving = direction - along * directionAlong;
    const float qa = glm::dot(moving, moving), qb = glm::dot(across, moving),
                qc = glm::dot(across, across) - radius * radius;
    if (qc <= 0.0f && toAlong >= 0.0f && toAlong <= length)
      return 0.0f;
    const float root = qb * qb - qa * qc;
    if (qa > 1e-12f && root >= 0.0f) {
      const float t = (-qb - std::sqrt(root)) / qa, at = toAlong + directionAlong * t;
      if (t >= 0.0f && at >= 0.0f && at <= length)
        take(t);
    }
  }
  return nearest;
}

void ComponentHandles::begin(const EditorView &view, const glm::mat4 &viewMatrix, const glm::mat4 &projection) {
  m_view = view;
  m_viewMatrix = viewMatrix;
  m_projection = projection;
  m_toClip = projection * viewMatrix;
  m_onDot = false;
  m_onSlider = -1;
  const glm::vec2 mouse(ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y);
  std::tie(m_rayOrigin, m_rayDirection) = rayAt(mouse);
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
    release();
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    m_press = mouse;
    m_dragged = false;
  }
  m_gizmoOff = m_grab.active;
  m_dragged = m_dragged || glm::distance(mouse, m_press) >= kDragStart;
}

void ComponentHandles::release() {
  m_slide.index = -1;
  m_grab.active = false;
}

std::pair<glm::vec3, glm::vec3> ComponentHandles::rayAt(const glm::vec2 &mouse) const {
  const glm::vec2 ndc = m_view.toNdc(ImVec2(mouse.x, mouse.y));
  const glm::mat4 inverse = glm::inverse(m_toClip);
  const glm::vec4 from = inverse * glm::vec4(ndc, 0.0f, 1.0f), to = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  const glm::vec3 origin = glm::vec3(from) / from.w, ahead = glm::vec3(to) / to.w - origin;
  return {origin, glm::length(ahead) > 1e-9f ? glm::normalize(ahead) : glm::vec3(0.0f, 0.0f, -1.0f)};
}

std::optional<ImVec2> ComponentHandles::toScreen(const glm::vec3 &world) const {
  const glm::vec4 clip = m_toClip * glm::vec4(world, 1.0f);
  return clip.w > 0.01f ? std::optional<ImVec2>(m_view.fromClip(clip)) : std::nullopt;
}

bool ComponentHandles::free() const {
  return m_view.forEditor && m_view.mouseInside() && m_slide.index < 0 && !m_grab.active && !ImGuizmo::IsUsing();
}

glm::vec3 ComponentHandles::across(const glm::vec3 &from, const glm::vec3 &axis) const {
  const glm::mat4 eye = glm::inverse(m_viewMatrix);
  const glm::vec3 side = glm::cross(glm::length(axis) > 1e-6f ? axis : glm::vec3(eye[1]), glm::vec3(eye[3]) - from);
  return glm::normalize(glm::length(side) > 1e-6f ? side : glm::vec3(eye[0])); // seen along its axis: to the right
}

ComponentHandles::Slider ComponentHandles::thickness(const Capsule &capsule) const {
  // Not at the middle, where the dot that moves the whole capsule is: a thin one would have both under the cursor
  const glm::vec3 from = glm::mix(capsule.a, capsule.b, 0.25f);
  return {from, across(from, capsule.b - capsule.a), capsule.radius, "Radius"};
}

int ComponentHandles::points(const std::vector<Point> &points, int active, const std::vector<Slider> &sliders) {
  int hovered = -1;
  if (free()) {
    const auto away = [this](const glm::vec3 &world) {
      const std::optional<ImVec2> at = toScreen(world);
      return at ? distanceTo(*at) : kReach;
    };
    // The nearest has the press. The picked one, whose dot is the gizmo's own center, counts as nearer than it is: on
    // top of each other, it stays
    float nearest = kReach;
    if (active >= 0 && active < static_cast<int>(points.size()))
      if (const float own = away(points[static_cast<size_t>(active)].at); own < kReach) {
        nearest = own - kDot;
        m_onDot = true;
      }
    for (size_t i = 0; i < points.size(); ++i)
      if (const float distance = away(points[i].at); static_cast<int>(i) != active && distance < nearest) {
        nearest = distance;
        hovered = static_cast<int>(i);
      }
    for (size_t i = 0; i < sliders.size(); ++i)
      if (const float distance = away(sliders[i].from + sliders[i].side * sliders[i].value); distance < nearest) {
        nearest = distance;
        m_onSlider = static_cast<int>(i);
        hovered = -1;
      }
    m_onDot = m_onDot || m_onSlider >= 0 || hovered >= 0;
    if (m_onDot) // the picked one too: a direction's is away from its gizmo
      m_gizmo.claimPress();
  }
  const int picked = hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? hovered : active;
  for (size_t i = 0; i < points.size(); ++i)
    if (const std::optional<ImVec2> at = toScreen(points[i].at);
        at && (static_cast<int>(i) != picked || points[i].turns)) {
      const bool under = static_cast<int>(i) == hovered, lit = under || static_cast<int>(i) == picked;
      drawDot(*at, lit ? kHoveredColor : kDotColor, under ? points[i].name : nullptr);
    }
  return picked;
}

std::optional<ComponentHandles::Slid> ComponentHandles::slide(const std::vector<Slider> &sliders) {
  if (m_slide.index >= static_cast<int>(sliders.size()))
    m_slide.index = -1; // it is gone
  // Where the cursor is along the line from the slider's start out through its dot
  const auto along = [this](const glm::vec3 &from, const glm::vec3 &side) -> std::optional<float> {
    const glm::vec3 apart = from - m_rayOrigin;
    const float across = glm::dot(side, m_rayDirection), denominator = 1.0f - across * across;
    if (!(denominator > 1e-4f))
      return std::nullopt;
    return (across * glm::dot(m_rayDirection, apart) - glm::dot(side, apart)) / denominator;
  };
  if (m_onSlider >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    const Slider &pressed = sliders[static_cast<size_t>(m_onSlider)];
    if (const std::optional<float> at = along(pressed.from, pressed.side))
      m_slide = {m_onSlider, pressed.side, pressed.value - *at};
  }
  std::optional<Slid> result;
  if (m_slide.index >= 0 && m_dragged) {
    const Slider &dragged = sliders[static_cast<size_t>(m_slide.index)];
    if (const std::optional<float> at = along(dragged.from, m_slide.side)) {
      float wanted = *at + m_slide.offset;
      if (m_gizmo.snapping() && dragged.snaps)
        wanted = std::max(std::round(wanted / m_step), 1.0f) * m_step; // never down to nothing
      wanted = std::max(wanted, 0.001f);
      if (std::isfinite(wanted) && wanted != dragged.value)
        result = Slid{m_slide.index, wanted};
    }
  }
  const int lit = m_slide.index >= 0 ? m_slide.index : m_onSlider;
  if (lit >= 0) {
    m_onDot = m_gizmoOff = true;
    m_gizmo.claimPress();
  }
  for (size_t i = 0; i < sliders.size(); ++i) {
    const Slider &slider = sliders[i];
    const bool dragged = static_cast<int>(i) == m_slide.index, bright = static_cast<int>(i) == lit;
    const float value = result && dragged ? result->value : slider.value;
    if (const std::optional<ImVec2> at = toScreen(slider.from + (dragged ? m_slide.side : slider.side) * value))
      drawDot(*at, bright ? kHoveredColor : IM_COL32(120, 220, 255, 230), bright ? slider.name : nullptr);
  }
  return result;
}

void ComponentHandles::grab(const glm::vec3 &point) {
  m_grab = {true, point, std::nullopt};
  m_press = glm::vec2(ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y);
  m_dragged = false;
}

std::optional<glm::vec3> ComponentHandles::grabbed(const glm::vec3 &place, float step) {
  if (!m_grab.active)
    return std::nullopt;
  if (!m_grab.origin)
    m_grab.origin = place;
  // From where the press was to where the cursor is, both on that plane
  const glm::vec3 forward = -glm::vec3(glm::inverse(m_viewMatrix)[2]);
  const auto onPlane = [&](const glm::vec2 &mouse) -> std::optional<glm::vec3> {
    const auto [origin, direction] = rayAt(mouse);
    const float facing = glm::dot(direction, forward);
    const float along = std::abs(facing) > 1e-4f ? glm::dot(m_grab.point - origin, forward) / facing : -1.0f;
    return along > 0.0f ? std::optional<glm::vec3>(origin + direction * along) : std::nullopt;
  };
  const std::optional<glm::vec3> from = onPlane(m_press);
  const std::optional<glm::vec3> now = onPlane(glm::vec2(ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y));
  if (!m_dragged || !from || !now)
    return std::nullopt;
  glm::vec3 moved = *now - *from;
  if (m_gizmo.snapping()) {
    const float by = step > 0.0f ? step : m_step;
    moved = glm::round(moved / by) * by;
  }
  const glm::vec3 to = *m_grab.origin + moved;
  return to != place ? std::optional<glm::vec3>(to) : std::nullopt;
}

int ComponentHandles::capsuleUnderCursor(const std::vector<Capsule> &capsules) {
  if (!free() || m_onDot || ImGuizmo::IsOver())
    return -1;
  int nearest = -1;
  float distance = 0.0f;
  for (size_t i = 0; i < capsules.size(); ++i)
    if (const std::optional<float> hit =
            rayHitsCapsule(m_rayOrigin, m_rayDirection, capsules[i].a, capsules[i].b, capsules[i].radius);
        hit && (nearest < 0 || *hit < distance)) {
      nearest = static_cast<int>(i);
      distance = *hit;
    }
  if (nearest >= 0) {
    m_hitPoint = m_rayOrigin + m_rayDirection * distance;
    m_gizmo.claimPress();
  }
  return nearest;
}

std::optional<glm::vec3> ComponentHandles::move(const glm::mat4 &place) {
  m_gizmo.begin(m_view);
  if (m_gizmoOff)
    ImGuizmo::Enable(false);
  if (!ImGuizmo::IsUsing())
    m_held = place;
  glm::mat4 matrix = m_held;
  matrix[3] = place[3];
  const float snap[3] = {m_step, m_step, m_step};
  ImGuizmo::Manipulate(glm::value_ptr(m_viewMatrix), glm::value_ptr(m_projection), ImGuizmo::TRANSLATE,
                       m_gizmo.local() ? ImGuizmo::LOCAL : ImGuizmo::WORLD, glm::value_ptr(matrix), nullptr,
                       m_gizmo.snapping() ? snap : nullptr);
  return m_dragged && glm::vec3(matrix[3]) != glm::vec3(place[3]) ? std::optional<glm::vec3>(glm::vec3(matrix[3]))
                                                                  : std::nullopt;
}

std::optional<glm::vec3> ComponentHandles::turn(const glm::mat4 &place) {
  m_gizmo.begin(m_view);
  if (m_gizmoOff)
    ImGuizmo::Enable(false);
  if (!ImGuizmo::IsUsing())
    m_held = place;
  glm::mat4 matrix = m_held; // not `place`: snapped back every frame it would never get to the next step
  matrix[3] = place[3];
  const glm::mat4 before = matrix;
  ImGuizmo::Manipulate(glm::value_ptr(m_viewMatrix), glm::value_ptr(m_projection), ImGuizmo::ROTATE, ImGuizmo::WORLD,
                       glm::value_ptr(matrix), nullptr, nullptr);
  if (!m_dragged || matrix == before)
    return std::nullopt;
  m_held = matrix;
  const glm::vec3 direction = glm::normalize(glm::vec3(matrix[1]));
  return m_gizmo.snapping() ? snappedDirection(direction, m_angle) : direction;
}

std::optional<glm::mat4> ComponentHandles::turnFrame(const glm::mat4 &place) {
  m_gizmo.begin(m_view);
  glm::mat4 matrix = place;
  const float snap[3] = {m_angle, m_angle, m_angle};
  ImGuizmo::Manipulate(glm::value_ptr(m_viewMatrix), glm::value_ptr(m_projection), ImGuizmo::ROTATE, ImGuizmo::LOCAL,
                       glm::value_ptr(matrix), nullptr, m_gizmo.snapping() ? snap : nullptr);
  return m_dragged && matrix != place ? std::optional<glm::mat4>(matrix) : std::nullopt;
}

void ComponentHandles::setSteps(float step, float angle) {
  m_step = std::isfinite(step) ? std::clamp(step, kMinStep, kMaxStep) : 0.05f;
  m_angle = std::isfinite(angle) ? std::clamp(angle, kMinAngle, kMaxAngle) : 15.0f;
}

void ComponentHandles::drawSteps(bool turns) {
  float step = m_step, angle = m_angle;
  bool changed = ImGui::DragFloat("Snap step##handles", &step, 0.002f, kMinStep, kMaxStep, "%.3f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far these handles go at a time with Snap on (the gizmo's option) or Ctrl held.\n"
                      "The same for every component's handles, and kept with the editor's settings.");
  if (turns)
    changed |= ImGui::DragFloat("Snap angle##handles", &angle, 0.25f, kMinAngle, kMaxAngle, "%.1f deg");
  if (changed) {
    setSteps(step, angle);
    ImGui::MarkIniSettingsDirty();
  }
}
