// The editor's Profiler panel: a graph of the last frames' CPU and GPU times and a table of the stages of the frame.
// Part of EditorUISystem, kept apart from editorUISystem.cpp.

#include "systems/editorUISystem.h"

#include "foundation/core/engine.h"
#include <algorithm>
#include <imgui/imgui.h>

namespace {
const ImU32 kCpuColor = IM_COL32(255, 170, 60, 255);
const ImU32 kGpuColor = IM_COL32(90, 200, 255, 255);

void drawGraph(const std::vector<ProfileFrame> &frames, float height) {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = std::max(ImGui::GetContentRegionAvail().x, 50.0f);
  ImGui::InvisibleButton("##profileGraph", ImVec2(width, height));
  ImDrawList *draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), IM_COL32(20, 20, 20, 200));

  // A scale that holds still while the numbers wobble: the next step up of 2, 4, 8, 16, 33 ms over the worst frame
  float worst = 1.0f;
  for (const ProfileFrame &frame : frames)
    worst = std::max({worst, frame.cpu, frame.gpu});
  float scale = 2.0f;
  while (scale < worst && scale < 1000.0f)
    scale *= 2.0f;

  if (frames.size() >= 2) {
    const float step = width / static_cast<float>(Profiler::kHistory - 1);
    // The newest frame at the right edge; the line grows from the right while the history fills
    const float left = origin.x + width - step * static_cast<float>(frames.size() - 1);
    auto line = [&](ImU32 color, auto value) {
      ImVec2 previous(0.0f, 0.0f);
      bool havePrevious = false;
      for (size_t i = 0; i < frames.size(); ++i) {
        const float v = value(frames[i]);
        if (v < 0.0f) {
          havePrevious = false;
          continue;
        }
        const ImVec2 point(left + step * static_cast<float>(i),
                           origin.y + height - std::min(v / scale, 1.0f) * (height - 2.0f) - 1.0f);
        if (havePrevious)
          draw->AddLine(previous, point, color, 1.5f);
        previous = point;
        havePrevious = true;
      }
    };
    line(kGpuColor, [](const ProfileFrame &f) { return f.gpu; });
    line(kCpuColor, [](const ProfileFrame &f) { return f.cpu; });
  }
  // Reference lines at 60 and 30 frames a second, when the scale shows them
  for (float ms : {16.67f, 33.33f}) {
    if (ms > scale)
      continue;
    const float y = origin.y + height - ms / scale * (height - 2.0f) - 1.0f;
    draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + width, y), IM_COL32(255, 255, 255, 40));
  }
  char label[32];
  std::snprintf(label, sizeof label, "%g ms", scale);
  draw->AddText(ImVec2(origin.x + 4.0f, origin.y + 2.0f), IM_COL32(200, 200, 200, 255), label);
  if (ImGui::IsItemHovered() && !frames.empty()) {
    const float step = width / static_cast<float>(Profiler::kHistory - 1);
    const int back = static_cast<int>((origin.x + width - ImGui::GetMousePos().x) / step + 0.5f);
    const int index = static_cast<int>(frames.size()) - 1 - back;
    if (index >= 0 && index < static_cast<int>(frames.size())) {
      const ProfileFrame &frame = frames[static_cast<size_t>(index)];
      if (frame.gpu >= 0.0f)
        ImGui::SetTooltip("%d frames ago\ncpu %.2f ms\ngpu %.2f ms", back, frame.cpu, frame.gpu);
      else
        ImGui::SetTooltip("%d frames ago\ncpu %.2f ms\ngpu n/a", back, frame.cpu);
    }
  }
}
} // namespace

void EditorUISystem::renderProfilerPanel(Engine &engine) {
  bool open = true;
  // Opened from the menu or Settings: it comes to the front of the tab it sits in (the window exists after its first
  // Begin, even as a hidden tab)
  // The first frames after it opens: the dock settles its tabs over the first one
  if (!m_profilerWasOpen)
    m_profilerFocusFrames = 4;
  const bool justOpened = m_profilerFocusFrames > 0;
  if (justOpened)
    --m_profilerFocusFrames;
  m_profilerWasOpen = true;
  if (!ImGui::Begin("Profiler", &open)) {
    ImGui::End();
    if (justOpened)
      ImGui::SetWindowFocus("Profiler");
    if (!open)
      engine.setState(Toggle::ShowProfiler, false);
    return;
  }
  if (!open)
    engine.setState(Toggle::ShowProfiler, false);
  if (justOpened)
    ImGui::SetWindowFocus();

  if (!m_profilerFrozen) {
    m_profilerRows = engine.profile();
    m_profilerFrames = Profiler::global().history();
  }
  ImGui::Checkbox("Freeze", &m_profilerFrozen);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Keeps what is shown, to read a spike; the game goes on");
  ImGui::SameLine();
  bool gpuTiming = Profiler::global().gpuTiming();
  if (ImGui::Checkbox("GPU timers", &gpuTiming))
    Profiler::global().setGpuTiming(gpuTiming);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Off times the CPU only. The queries cost time of their own on some drivers (about 0.8 ms a frame\n"
                      "on macOS), so turn them off to see what the frame costs without them.");
  ImGui::SameLine();
  ImGui::TextColored(ImColor(kCpuColor).Value, "CPU work");
  ImGui::SameLine();
  if (Profiler::global().gpuSupported() && gpuTiming)
    ImGui::TextColored(ImColor(kGpuColor).Value, "GPU (render)");
  else
    ImGui::TextDisabled(gpuTiming ? "GPU: n/a (no timer queries)" : "GPU: off");

  drawGraph(m_profilerFrames, ui(90.0f));

  const ProfileEntry *frame = Profiler::find(m_profilerRows, "frame");
  const ProfileEntry *swap = Profiler::find(m_profilerRows, "swap");
  const double work = frame ? std::max(frame->cpuMs - (swap ? swap->cpuMs : 0.0), 1e-6) : 1.0;
  if (ImGui::BeginTable("##stages", 6,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                            ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("CPU ms");
    ImGui::TableSetupColumn("CPU max");
    ImGui::TableSetupColumn("GPU ms");
    ImGui::TableSetupColumn("GPU max");
    ImGui::TableSetupColumn("% work");
    ImGui::TableHeadersRow();
    for (const ProfileEntry &row : m_profilerRows) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::Indent(ui(12.0f) * static_cast<float>(row.depth));
      ImGui::TextUnformatted(row.name.c_str());
      ImGui::Unindent(ui(12.0f) * static_cast<float>(row.depth));
      ImGui::TableNextColumn();
      ImGui::Text("%.3f", row.cpuMs);
      ImGui::TableNextColumn();
      ImGui::Text("%.3f", row.cpuMax);
      ImGui::TableNextColumn();
      if (row.hasGpu())
        ImGui::Text("%.3f", row.gpuMs);
      else
        ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      if (row.hasGpu())
        ImGui::Text("%.3f", row.gpuMax);
      else
        ImGui::TextDisabled("-");
      ImGui::TableNextColumn();
      if (row.name == "swap")
        ImGui::TextDisabled("(waits)");
      else if (row.depth == 0)
        ImGui::TextDisabled("-");
      else
        ImGui::Text("%.0f%%", row.cpuMs / work * 100.0);
    }
    ImGui::EndTable();
  }
  ImGui::End();
}
