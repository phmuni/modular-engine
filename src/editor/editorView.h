#pragma once
// The editor's view of the scene (the Game panel) this frame, as the tools that work in it need it: where it is, and
// whether the mouse is theirs.

#include <glm/glm.hpp>
#include <imgui/imgui.h>

struct EditorView {
  glm::vec4 rect{0.0f};         // its corner and size, in ImGui's window units
  bool toolsHaveClicks = false; // the view's clicks and drags are the editor's tools', not the game's nor a pick's
  bool mouseOnPanels = false;   // a panel has the mouse
  bool mouseOnGizmo = false;    // a press would grab the gizmo or a resize handle

  // The mouse measured from the view's corner, as Engine::screenRay and pickModel take it
  glm::vec2 mouse() const {
    const ImVec2 at = ImGui::GetIO().MousePos;
    return glm::vec2(at.x - rect.x, at.y - rect.y);
  }
  // The mouse is over the view itself
  bool mouseInside() const {
    const glm::vec2 at = mouse();
    return !mouseOnPanels && at.x >= 0.0f && at.y >= 0.0f && at.x < rect.z && at.y < rect.w;
  }
  // A clip space point in ImGui's window units
  ImVec2 fromClip(const glm::vec4 &clip) const {
    return ImVec2(rect.x + (clip.x / clip.w * 0.5f + 0.5f) * rect.z, rect.y + (0.5f - clip.y / clip.w * 0.5f) * rect.w);
  }
};
