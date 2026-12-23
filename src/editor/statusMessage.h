#pragma once
// A short message in the editor's menu bar (what was done, or why it was not), gone after a while or at a click.

#include <imgui/imgui.h>
#include <string>

class StatusMessage {
public:
  void set(const std::string &text, bool isError) {
    m_text = text;
    m_error = isError;
    m_left = 6.0f;
  }
  const std::string &text() const { return m_text; }

  void draw() {
    if (m_text.empty())
      return;
    m_left -= ImGui::GetIO().DeltaTime;
    if (m_left <= 0.0f) {
      m_text.clear();
      return;
    }
    ImGui::Separator();
    const ImVec4 color = m_error ? ImVec4(1.0f, 0.45f, 0.45f, 1.0f) : ImVec4(1.0f, 0.85f, 0.4f, 1.0f);
    ImGui::TextColored(color, "%s", m_text.c_str());
    if (ImGui::IsItemClicked())
      m_text.clear();
  }

private:
  std::string m_text;
  bool m_error = false;
  float m_left = 0.0f; // seconds
};
