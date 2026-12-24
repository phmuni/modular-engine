#pragma once
// The markers of what has no model to click in the view (lights, cameras, emitters, sounds, zones, empty entities): a
// small wireframe over each, the same size from any distance, which a click selects and a drag moves. A light or an
// emitter that is kept off the model it is on has one at its own place, which moves it alone ("Edit in viewport").
// Which there are is worked out here from the components; the editor draws and presses them (viewportMarkers.cpp).

#include "components/transform.h"
#include "editor/offsetHandles.h"
#include <glm/glm.hpp>
#include <optional>
#include <vector>

struct Camera;

enum class MarkerKind {
  PointLight,
  SpotLight,
  Sun,
  Camera,
  Emitter,
  Sound,
  ReverbZone,
  Cubemap,
  LightProbes,
  NavLink,
  Empty
};

struct ViewportMarker {
  Entity entity = -1;
  MarkerKind kind = MarkerKind::Empty;
  glm::vec3 at{0.0f}; // world
  // For one of a component on a model: the handle it stands for. None: the entity itself
  OffsetHandle handle = OffsetHandle::None;
};

// In the order of the entities. `viewed`: the camera the view looks through, which has none
std::vector<ViewportMarker> viewportMarkers(ComponentManager &components, const Camera *viewed);
