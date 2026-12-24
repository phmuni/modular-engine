#pragma once
// Pressing the editor's widgets by where they are in its windows, for the tests of its panels: no mouse, and it does
// not matter where a panel is scrolled to. The window has to be large enough for the panel to be drawn at all.

#include "testing.h"
#include <cstring>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <string>
#include <variant>
#include <vector>

namespace testing::widgets {

// The ids from the window down to a widget: the labels of the tree rows and PushID's strings and numbers
using Path = std::vector<std::variant<std::string, int>>;

// The ImGui window with `part` in its name (a child's has its parent's in it: the shortest is the one meant)
inline ImGuiWindow *window(const char *part) {
  ImGuiWindow *found = nullptr;
  for (ImGuiWindow *each : ImGui::GetCurrentContext()->Windows)
    if (std::strstr(each->Name, part) && (!found || std::strlen(each->Name) < std::strlen(found->Name)))
      found = each;
  CHECK(found != nullptr);
  return found;
}

inline ImGuiID id(const char *windowPart, const Path &path) {
  const ImGuiWindow *in = window(windowPart);
  ImGuiID result = in ? in->ID : 0;
  for (const auto &step : path)
    if (const std::string *text = std::get_if<std::string>(&step))
      result = ImHashStr(text->c_str(), 0, result);
    else
      result = ImHashData(&std::get<int>(step), sizeof(int), result);
  return result;
}

// ImGui does it in the next frame: a button is pressed, a checkbox flips, a tree row opens or closes
inline void press(const char *windowPart, const Path &path) { ImGui::ActivateItemByID(id(windowPart, path)); }

// Whether a tree row is open: 1, 0, or -1 for one that was never opened, closed or drawn
inline int opened(const char *windowPart, const Path &path) {
  const ImGuiWindow *in = window(windowPart);
  return in ? in->StateStorage.GetInt(id(windowPart, path), -1) : -1;
}

} // namespace testing::widgets
