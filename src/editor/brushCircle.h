#pragma once
// The circle a brush draws in the view, on the ground under the mouse.

#include <functional>
#include <glm/glm.hpp>
#include <optional>

class ComponentManager;
class SystemManager;
struct EditorView;

// World to clip space, of the camera the view shows; nothing without one
std::optional<glm::mat4> viewToClip(SystemManager &systemManager, ComponentManager &componentManager);

// `at` gives the circle's point at an angle (radians), in world space; `color` is an ImU32
void drawBrushCircle(const EditorView &view, const std::optional<glm::mat4> &toClip,
                     const std::function<glm::vec3(float)> &at, unsigned color);
