#include "editor/viewportMarkers.h"

#include "components/audioSource.h"
#include "components/camera.h"
#include "components/cubemap.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hidden.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/model.h"
#include "components/navLink.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/reverbZone.h"
#include "components/skybox.h"
#include "components/terrain.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include <algorithm>
#include <cmath>
#include <imgui/imgui.h>
#include <iterator>
#include <unordered_set>

namespace {
// Nothing where the entity is not a place: the sky, the ground, the scene's baked light; a decal is clicked on the
// surface it is on
std::optional<MarkerKind> kindOf(ComponentManager &components, Entity entity) {
  if (const Light *light = components.tryGet<Light>(entity))
    return light->type == LightType::Directional ? MarkerKind::Sun
           : light->type == LightType::Spot      ? MarkerKind::SpotLight
                                                 : MarkerKind::PointLight;
  if (components.has<Camera>(entity))
    return MarkerKind::Camera;
  if (components.has<ParticleEmitter>(entity))
    return MarkerKind::Emitter;
  if (components.has<AudioSource>(entity))
    return MarkerKind::Sound;
  if (components.has<ReverbZone>(entity))
    return MarkerKind::ReverbZone;
  if (components.has<Cubemap>(entity))
    return MarkerKind::Cubemap;
  if (components.has<LightProbeVolume>(entity))
    return MarkerKind::LightProbes;
  if (components.has<NavLink>(entity))
    return MarkerKind::NavLink;
  if (components.has<Skybox>(entity) || components.has<Terrain>(entity) || components.has<Lightmap>(entity) ||
      components.has<Decal>(entity) || components.has<FarModel>(entity))
    return std::nullopt;
  return MarkerKind::Empty;
}

// The entities a click on a model can get to: those with one, or with one somewhere below
std::unordered_set<Entity> withModels(ComponentManager &components) {
  std::unordered_set<Entity> found;
  components.forEachComponent<Model>([&](Entity entity, Model &) {
    for (int hops = 0; entity >= 0 && hops < 256 && found.insert(entity).second; ++hops) {
      const Parent *parent = components.tryGet<Parent>(entity);
      entity = parent ? parent->entity : -1;
    }
  });
  return found;
}

glm::vec3 placeOf(ComponentManager &components, Entity entity, MarkerKind kind) {
  const Transform *transform = components.tryGet<Transform>(entity);
  const glm::vec3 own = transform ? transform->position : glm::vec3(0.0f);
  switch (kind) {
  case MarkerKind::PointLight:
  case MarkerKind::SpotLight:
    return lightWorldPosition(components.get<Light>(entity), transform);
  case MarkerKind::Camera: {
    const Camera &camera = components.get<Camera>(entity);
    return camera.position + (camera.isRelative ? own : glm::vec3(0.0f));
  }
  case MarkerKind::Emitter:
    return own + components.get<ParticleEmitter>(entity).offset;
  default:
    return own;
  }
}
} // namespace

std::vector<ViewportMarker> viewportMarkers(ComponentManager &components, const Camera *viewed) {
  const std::unordered_set<Entity> clickable = withModels(components);
  std::vector<ViewportMarker> markers;
  const auto add = [&](Entity entity) {
    if (components.has<Hidden>(entity))
      return;
    if (clickable.count(entity) == 0) {
      const std::optional<MarkerKind> kind = kindOf(components, entity);
      if (kind && !(*kind == MarkerKind::Camera && components.tryGet<Camera>(entity) == viewed))
        markers.push_back({entity, *kind, placeOf(components, entity, *kind), OffsetHandle::None});
      return;
    }
    // On a model: only what is kept off it, since a click there gets the model
    const float kApart = 1e-3f;
    if (const Light *light = components.tryGet<Light>(entity);
        light && light->type != LightType::Directional && glm::length(light->position) > kApart) {
      const MarkerKind kind = light->type == LightType::Spot ? MarkerKind::SpotLight : MarkerKind::PointLight;
      markers.push_back({entity, kind, placeOf(components, entity, kind), OffsetHandle::LightOffset});
    }
    if (const ParticleEmitter *emitter = components.tryGet<ParticleEmitter>(entity);
        emitter && glm::length(emitter->offset) > kApart)
      markers.push_back(
          {entity, MarkerKind::Emitter, placeOf(components, entity, MarkerKind::Emitter), OffsetHandle::EmitterOffset});
  };
  components.forEachComponent<Transform>([&](Entity entity, Transform &) { add(entity); });
  components.forEachComponent<Camera>([&](Entity entity, Camera &) {
    if (!components.has<Transform>(entity))
      add(entity);
  });
  markers.erase(std::remove_if(markers.begin(), markers.end(),
                               [](const ViewportMarker &marker) {
                                 return !std::isfinite(marker.at.x) || !std::isfinite(marker.at.y) ||
                                        !std::isfinite(marker.at.z);
                               }),
                markers.end());
  std::stable_sort(markers.begin(), markers.end(),
                   [](const ViewportMarker &a, const ViewportMarker &b) { return a.entity < b.entity; });
  return markers;
}

namespace {
// The wireframes, in a square of 2 x 2 around `at` that is `size` pixels from its middle to its side
class Pen {
public:
  Pen(const ImVec2 &at, float size, unsigned color, float thickness)
      : m_at(at), m_size(size), m_color(color), m_thickness(thickness) {}
  void line(float ax, float ay, float bx, float by) const {
    ImGui::GetBackgroundDrawList()->AddLine(at(ax, ay), at(bx, by), m_color, m_thickness);
  }
  void circle(float x, float y, float radius) const {
    ImGui::GetBackgroundDrawList()->AddCircle(at(x, y), radius * m_size, m_color, 0, m_thickness);
  }
  void arc(float x, float y, float radius, float from, float to) const { // radians, clockwise from the right
    ImDrawList *drawList = ImGui::GetBackgroundDrawList();
    drawList->PathArcTo(at(x, y), radius * m_size, from, to);
    drawList->PathStroke(m_color, ImDrawFlags_None, m_thickness);
  }
  void box(float ax, float ay, float bx, float by) const {
    ImGui::GetBackgroundDrawList()->AddRect(at(ax, ay), at(bx, by), m_color, 0.0f, 0, m_thickness);
  }

private:
  ImVec2 at(float x, float y) const { return {m_at.x + x * m_size, m_at.y + y * m_size}; }
  ImVec2 m_at;
  float m_size;
  unsigned m_color;
  float m_thickness;
};

void drawShape(MarkerKind kind, const Pen &pen) {
  constexpr float kEighth = 0.7853982f;
  switch (kind) {
  case MarkerKind::PointLight:
  case MarkerKind::Sun: // rays all around, the sun's longer
    pen.circle(0, 0, kind == MarkerKind::Sun ? 0.4f : 0.5f);
    for (int i = 0; i < 8; ++i) {
      const float x = std::cos(kEighth * static_cast<float>(i)), y = std::sin(kEighth * static_cast<float>(i));
      const float from = kind == MarkerKind::Sun ? 0.55f : 0.72f;
      pen.line(x * from, y * from, x, y);
    }
    break;
  case MarkerKind::SpotLight: // a lamp and its cone
    pen.circle(0, -0.65f, 0.3f);
    pen.line(-0.25f, -0.45f, -0.85f, 0.9f);
    pen.line(0.25f, -0.45f, 0.85f, 0.9f);
    pen.line(-0.85f, 0.9f, 0.85f, 0.9f);
    break;
  case MarkerKind::Camera:
    pen.box(-0.95f, -0.5f, 0.35f, 0.55f);
    pen.line(0.35f, -0.05f, 0.95f, -0.45f);
    pen.line(0.95f, -0.45f, 0.95f, 0.5f);
    pen.line(0.95f, 0.5f, 0.35f, 0.15f);
    pen.circle(-0.6f, -0.72f, 0.22f);
    pen.circle(-0.05f, -0.72f, 0.22f);
    break;
  case MarkerKind::Emitter: // a fountain of dots
    pen.line(-0.3f, 0.9f, 0.3f, 0.9f);
    for (const auto &[x, y] :
         {std::pair{0.0f, 0.4f}, std::pair{-0.35f, 0.05f}, std::pair{0.35f, 0.05f}, std::pair{0.0f, -0.3f},
          std::pair{-0.65f, -0.5f}, std::pair{0.65f, -0.5f}, std::pair{-0.2f, -0.85f}, std::pair{0.3f, -0.8f}})
      pen.circle(x, y, 0.12f);
    break;
  case MarkerKind::Sound: // a speaker
    pen.line(-0.9f, -0.3f, -0.5f, -0.3f);
    pen.line(-0.5f, -0.3f, 0.0f, -0.75f);
    pen.line(0.0f, -0.75f, 0.0f, 0.75f);
    pen.line(0.0f, 0.75f, -0.5f, 0.3f);
    pen.line(-0.5f, 0.3f, -0.9f, 0.3f);
    pen.line(-0.9f, 0.3f, -0.9f, -0.3f);
    pen.arc(0, 0, 0.45f, -kEighth, kEighth);
    pen.arc(0, 0, 0.85f, -kEighth, kEighth);
    break;
  case MarkerKind::ReverbZone: // echoes
    for (const float radius : {0.25f, 0.6f, 0.95f})
      pen.circle(0, 0, radius);
    break;
  case MarkerKind::Cubemap: // a cube
    pen.box(-0.9f, -0.4f, 0.4f, 0.9f);
    pen.box(-0.4f, -0.9f, 0.9f, 0.4f);
    for (const auto &[x, y] :
         {std::pair{-0.9f, -0.4f}, std::pair{0.4f, -0.4f}, std::pair{-0.9f, 0.9f}, std::pair{0.4f, 0.9f}})
      pen.line(x, y, x + 0.5f, y - 0.5f);
    break;
  case MarkerKind::LightProbes: // points in a grid
    for (int y = -1; y <= 1; ++y)
      for (int x = -1; x <= 1; ++x)
        pen.circle(static_cast<float>(x) * 0.7f, static_cast<float>(y) * 0.7f, 0.17f);
    break;
  case MarkerKind::NavLink: // a jump from one end to the other
    pen.circle(-0.75f, 0.6f, 0.2f);
    pen.circle(0.75f, 0.6f, 0.2f);
    pen.arc(0, 0.4f, 0.75f, -4.0f * kEighth, 0.0f);
    break;
  case MarkerKind::Empty: // a cross in a diamond
    pen.line(-0.4f, 0, 0.4f, 0);
    pen.line(0, -0.4f, 0, 0.4f);
    pen.line(-0.8f, 0, 0, -0.8f);
    pen.line(0, -0.8f, 0.8f, 0);
    pen.line(0.8f, 0, 0, 0.8f);
    pen.line(0, 0.8f, -0.8f, 0);
    break;
  }
}

glm::vec3 colorOf(ComponentManager &components, const ViewportMarker &marker) {
  switch (marker.kind) {
  case MarkerKind::PointLight:
  case MarkerKind::SpotLight:
  case MarkerKind::Sun: { // the light's own, bright whatever its intensity
    const glm::vec3 color = glm::max(components.get<Light>(marker.entity).color, glm::vec3(0.0f));
    const float highest = std::max({color.x, color.y, color.z});
    return std::isfinite(highest) && highest > 1e-3f ? glm::mix(glm::vec3(1.0f), color / highest, 0.7f)
                                                     : glm::vec3(0.6f);
  }
  case MarkerKind::Camera:
    return {0.9f, 0.9f, 0.95f};
  case MarkerKind::Emitter:
    return {1.0f, 0.67f, 0.3f};
  case MarkerKind::Sound:
  case MarkerKind::ReverbZone:
    return {0.5f, 0.7f, 1.0f};
  case MarkerKind::Cubemap:
    return {0.4f, 0.9f, 0.95f};
  case MarkerKind::LightProbes:
    return {1.0f, 0.86f, 0.43f};
  case MarkerKind::NavLink:
    return {0.35f, 0.75f, 1.0f};
  default:
    return {0.75f, 0.75f, 0.75f};
  }
}
} // namespace

std::vector<EditorUISystem::PlacedMarker> EditorUISystem::placedMarkers(Engine &engine) {
  std::vector<PlacedMarker> placed;
  auto &cameraSystem = engine.getSystemManager().getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!m_showMarkers || !m_viewForEditor || engine.editing().isTesting() || !camera || m_viewRect.z <= 0.0f)
    return placed;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  for (const ViewportMarker &marker : viewportMarkers(engine.getComponentManager(), camera)) {
    if (marker.entity == selectedEntity && viewportEditOn())
      continue; // its handles are there
    const glm::vec4 clip = toClip * glm::vec4(marker.at, 1.0f);
    if (clip.w <= 0.01f || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w || clip.z > clip.w)
      continue;
    const ImVec2 at = fromClip(clip);
    placed.push_back({marker, glm::vec2(at.x, at.y)});
  }
  return placed;
}

bool EditorUISystem::markerBehind(Engine &engine, const ViewportMarker &marker) const {
  if (marker.kind == MarkerKind::Sun)
    return false; // where it is does not matter to its light, and it is often left at the origin, in the floor
  const auto &cameraSystem = engine.getSystemManager().getSystem<CameraSystem>();
  const Camera *camera = cameraSystem.viewCamera();
  if (!camera)
    return false;
  const glm::vec3 eye(glm::inverse(cameraSystem.getViewMatrix(*camera))[3]);
  const float distance = glm::distance(eye, marker.at);
  constexpr float kMargin = 0.05f; // lying on a surface is not behind it
  return distance > kMargin && engine.physics()
                                   .raycastModels(eye, (marker.at - eye) / distance, distance - kMargin,
                                                  // Its own model does not hide it: a bulb is inside its lamp
                                                  [&marker](Entity entity) { return entity != marker.entity; })
                                   .has_value();
}

void EditorUISystem::updateMarkers(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  m_markerHovered.reset();
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
    m_handles.release();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  if (const Camera *view = cameraSystem.viewCamera(); view && m_markerCamera != -1) {
    // A camera has no gizmo: its place is its own, not its Transform's
    m_handles.begin(toolView(), cameraSystem.getViewMatrix(*view), cameraSystem.getProjectionMatrix(*view));
    Camera *camera = componentManager.tryGet<Camera>(m_markerCamera);
    if (!m_handles.grabbing() || !camera)
      m_markerCamera = -1;
    else if (const std::optional<glm::vec3> to = m_handles.grabbed(camera->position, TransformGizmo::kSnapStep)) {
      cameraSystem.editorTookCamera(); // a rig would take it back
      camera->position = *to;
    }
  }

  const std::vector<PlacedMarker> markers = placedMarkers(engine);
  // What is behind something is found a few at a time: a ray each
  constexpr size_t kRaysPerFrame = 12;
  if (markers.empty())
    m_markersBehind.clear();
  for (size_t i = 0; i < std::min(kRaysPerFrame, markers.size()); ++i) {
    const ViewportMarker &marker = markers[++m_markerRay % markers.size()].marker;
    if (markerBehind(engine, marker))
      m_markersBehind.insert({marker.entity, marker.handle});
    else
      m_markersBehind.erase({marker.entity, marker.handle});
  }

  const EditorView view = toolView();
  const float size = ui(11.0f);
  if (view.mouseInside() && !view.mouseOnGizmo && !m_terrain.brushOut() && !m_handles.grabbing() &&
      !cameraSystem.isNavigating() && !systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock) &&
      (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
    const glm::vec2 mouse(ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y);
    std::vector<const PlacedMarker *> near;
    for (const PlacedMarker &each : markers)
      if (glm::distance(mouse, each.screen) < size)
        near.push_back(&each);
    std::stable_sort(near.begin(), near.end(), [&](const PlacedMarker *a, const PlacedMarker *b) {
      return glm::distance(mouse, a->screen) < glm::distance(mouse, b->screen);
    });
    for (const PlacedMarker *each : near)
      if (!markerBehind(engine, each->marker)) {
        m_markerHovered = each->marker;
        break;
      }
    // These are dragged at once, with no gizmo: the press opens their undo step (see beginEditTracking)
    if (m_markerHovered &&
        (m_markerHovered->handle != OffsetHandle::None || m_markerHovered->kind == MarkerKind::Camera))
      m_gizmo.claimPress();
  }

  for (const PlacedMarker &each : markers) {
    const bool hovered = m_markerHovered && m_markerHovered->entity == each.marker.entity &&
                         m_markerHovered->handle == each.marker.handle;
    const bool selected = isSelected(each.marker.entity);
    const bool behind = !hovered && m_markersBehind.count({each.marker.entity, each.marker.handle}) > 0;
    const glm::vec3 color =
        hovered || selected ? glm::vec3(1.0f, 0.78f, 0.24f) : colorOf(componentManager, each.marker);
    const float alpha = behind ? 0.25f : hovered ? 1.0f : 0.85f;
    const ImVec2 at(each.screen.x, each.screen.y);
    drawShape(each.marker.kind, Pen(at, size, ImGui::GetColorU32(ImVec4(0.0f, 0.0f, 0.0f, alpha * 0.7f)), ui(3.5f)));
    drawShape(each.marker.kind, Pen(at, size, ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, alpha)), ui(1.5f)));
    if (hovered) {
      const std::string name = engine.entity(each.marker.entity).name();
      ImDrawList *drawList = ImGui::GetBackgroundDrawList();
      const ImVec2 text(at.x + size * 1.3f, at.y - ImGui::GetTextLineHeight() * 0.5f);
      drawList->AddText(ImVec2(text.x + 1.0f, text.y + 1.0f), IM_COL32(0, 0, 0, 220), name.c_str());
      drawList->AddText(text, IM_COL32(255, 255, 255, 255), name.c_str());
    }
  }
}

void EditorUISystem::pressMarker(const ViewportMarker &marker) {
  m_marquee.active = false;
  if (ImGui::GetIO().KeyCtrl) {
    toggleSelected(marker.entity); // Ctrl/Cmd adds or removes
    m_scrollToSelection = isSelected(marker.entity);
    return;
  }
  // One of several selected: they stay until the button is up without a drag, so the drag moves all
  const bool together = marker.handle == OffsetHandle::None && marker.kind != MarkerKind::Camera &&
                        isSelected(marker.entity) && selection().size() > 1;
  if (!together)
    selectOnly(marker.entity);
  m_scrollToSelection = true;
  if (marker.handle != OffsetHandle::None) {
    editOffset(marker.handle);
    m_handles.grab(marker.at);
  } else if (marker.kind == MarkerKind::Camera) {
    m_markerCamera = marker.entity;
    m_handles.grab(marker.at);
  } else if (m_gizmo.operation() == TransformGizmo::Operation::Move) {
    m_gizmo.pressBody(marker.at, together ? marker.entity : -1);
  }
}
