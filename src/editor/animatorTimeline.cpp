// The Animator window's timeline: the selected state's events on its clip.

#include "editor/animatorPanels.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
// The selected state's events on its clip, one row a name. A click selects an event
// (the inspector shows its fields); a drag moves it, snapped to frames (Alt moves freely); a click on the ruler moves
// the playhead when the state is not running; a double-click adds an event of that row's name at that time, and below
// the rows opens the add popup (at the playhead); right-click opens the event's menu; Delete removes the selected
// event.
class AnimatorTimeline : AnimatorPanel {
public:
  AnimatorTimeline(AnimatorFrame &frame, const std::string &owner, json &state)
      : AnimatorPanel(frame), owner(owner), state(state), blend(state.contains("blend")),
        empty(!state.contains("clip") && !blend),
        duration(!blend && !empty && view.preview >= 0 ? animation.clipDuration(view.preview, clipOf(state)) : 0.0f),
        list(state.contains("events") && state["events"].is_array() ? state["events"] : kNoArray) {}

  void draw() {
    if (view.event >= static_cast<int>(list.size()))
      view.event = -1;
    drawHeader();
    readRows();
    layout();
    readPlayhead();
    drawTrack();
    drawEvents();
    drawPlayhead();

    doubleClick();
    click();
    drag();
    pose();
    openEventMenu();
    if (eventMenu())
      ImGui::OpenPopup("animator-rename-event");
    renamePopup();
    addPopup();
    deleteKey();
  }

private:
  const std::string &owner; // the layer and the state, as AnimatorView::eventOwner
  json &state;
  const bool blend, empty;
  const float duration; // of its clip, 0 when not known
  const json &list;     // the events
  std::vector<std::string> rowNames;

  const float rulerHeight = 18.0f * scale, rowHeight = 22.0f * scale, labelWidth = 110.0f * scale;
  const float edge = 5.0f * scale;
  const float fontSize = ImGui::GetFontSize();
  ImFont *const labelFont = ImGui::GetFont();
  ImDrawList *const track = ImGui::GetWindowDrawList();
  size_t rows = 1;
  ImVec2 top, mouse;
  float left = 0.0f, right = 0.0f, width = 0.0f, rowsTop = 0.0f, rowsBottom = 0.0f;
  bool areaHovered = false, inRuler = false, inRows = false;
  bool running = false;
  float playAt = 0.0f; // where the playhead is

  float xOf(float time) const { return animatorTimeline::xAt(time, left, width); }
  float tOf(float x) const { return animatorTimeline::timeAt(x, left, width); }
  size_t rowOf(const std::string &name) const {
    return static_cast<size_t>(std::find(rowNames.begin(), rowNames.end(), name) - rowNames.begin());
  }

  float rowMid(size_t row) const { return rowsTop + rowHeight * (static_cast<float>(row) + 0.5f); }

  // The header: the clip and its length (a blend has a cycle, so its time is only normalized), and the add button
  void drawHeader() {
    if (duration > 0.0f)
      ImGui::Text("%s %.2f s, %d frames at %g fps", clipOf(state).c_str(), duration,
                  static_cast<int>(std::round(duration * animatorTimeline::kFrameRate)), animatorTimeline::kFrameRate);
    else
      ImGui::TextUnformatted(empty   ? "plays nothing"
                             : blend ? "blend cycle (normalized time)"
                                     : "clip length unknown (normalized time)");
    if (!empty) {
      ImGui::SameLine();
      if (ImGui::SmallButton("+ Event")) {
        view.eventAsWindow = false;
        view.eventText[0] = '\0';
        ImGui::OpenPopup("animator-add-event");
      }
    }
  }

  // The rows: one per distinct name, in order of first appearance
  void readRows() {
    for (const json &event : list) {
      const std::string name = event.value("name", std::string());
      if (std::find(rowNames.begin(), rowNames.end(), name) == rowNames.end())
        rowNames.push_back(name);
    }
  }

  void layout() {
    rows = std::max<size_t>(1, rowNames.size());
    const ImVec2 area(std::max(1.0f, ImGui::GetContentRegionAvail().x),
                      rulerHeight + rowHeight * static_cast<float>(rows) + 4.0f * scale);
    ImGui::InvisibleButton("timeline-area", area);
    areaHovered = ImGui::IsItemHovered();
    top = ImGui::GetItemRectMin();
    left = top.x + labelWidth;
    right = top.x + area.x;
    width = std::max(40.0f * scale, area.x - labelWidth - 8.0f * scale);
    rowsTop = top.y + rulerHeight;
    rowsBottom = rowsTop + rowHeight * static_cast<float>(rows);
    mouse = io.MousePos;
    inRuler = mouse.y >= top.y && mouse.y < rowsTop;
    inRows = mouse.y >= rowsTop && mouse.y < rowsBottom;
  }

  // The event under the mouse, and what a drag from there moves: its point, its whole window, or one of its edges
  struct Hit {
    int index = -1;
    AnimatorView::EventDrag kind = AnimatorView::EventDrag::None;
  };

  Hit hitTest() const {
    if (!inRows)
      return Hit();
    for (size_t i = 0; i < list.size(); ++i) {
      const json &event = list[i];
      if (std::abs(mouse.y - rowMid(rowOf(event.value("name", std::string())))) > rowHeight * 0.5f)
        continue;
      if (event.contains("from")) {
        const float x0 = xOf(event.value("from", 0.0f)), x1 = xOf(event.value("to", 1.0f));
        if (std::abs(mouse.x - x0) <= edge)
          return Hit{static_cast<int>(i), AnimatorView::EventDrag::From};
        if (std::abs(mouse.x - x1) <= edge)
          return Hit{static_cast<int>(i), AnimatorView::EventDrag::To};
        if (mouse.x > x0 && mouse.x < x1)
          return Hit{static_cast<int>(i), AnimatorView::EventDrag::Whole};
      } else if (std::abs(mouse.x - xOf(event.value("at", 0.0f))) <= 7.0f * scale) {
        return Hit{static_cast<int>(i), AnimatorView::EventDrag::Point};
      }
    }
    return Hit();
  }

  // The playhead: the running state's time (when the clip's length is known and the game runs), else the ruler's
  void readPlayhead() {
    running = machine && live.state == view.name && duration > 0.0f && !engine.editing().isFrozen();
    playAt = view.scrub;
    if (running)
      playAt =
          state.value("loop", true) ? std::fmod(live.time, duration) / duration : std::min(1.0f, live.time / duration);
  }

  // The background, the ruler (quarters, and frames when they have room) and the row names
  void drawTrack() {
    track->AddRectFilled(top, ImVec2(right, rowsBottom), IM_COL32(28, 30, 34, 255));
    track->AddRectFilled(top, ImVec2(right, rowsTop), IM_COL32(40, 42, 48, 255));
    for (size_t r = 1; r < rows; r += 2)
      track->AddRectFilled(ImVec2(left, rowsTop + rowHeight * static_cast<float>(r)),
                           ImVec2(right, rowsTop + rowHeight * static_cast<float>(r + 1)), IM_COL32(34, 36, 42, 255));
    for (int k = 0; k <= 10; ++k)
      track->AddLine(ImVec2(xOf(k * 0.1f), top.y + rulerHeight * (k % 5 == 0 ? 0.4f : 0.7f)),
                     ImVec2(xOf(k * 0.1f), rowsTop), IM_COL32(120, 125, 135, 255));
    if (duration > 0.0f) {
      const float frames = duration * animatorTimeline::kFrameRate;
      if (width / frames >= 4.0f * scale)
        for (int f = 0; f <= static_cast<int>(std::ceil(frames)); ++f)
          track->AddLine(ImVec2(xOf(f / frames), top.y + rulerHeight * 0.8f), ImVec2(xOf(f / frames), rowsTop),
                         IM_COL32(90, 95, 105, 255));
    }
    char label[64];
    for (int q = 0; q <= 4; ++q) {
      if (duration > 0.0f)
        std::snprintf(label, sizeof(label), "%.2f (%.2f s)", q * 0.25f, q * 0.25f * duration);
      else
        std::snprintf(label, sizeof(label), "%.2f", q * 0.25f);
      track->AddText(labelFont, fontSize * 0.85f, ImVec2(xOf(q * 0.25f) + 2.0f * scale, top.y),
                     IM_COL32(170, 175, 185, 255), label);
    }
    track->PushClipRect(top, ImVec2(left - 4.0f * scale, rowsBottom), true);
    if (rowNames.empty())
      track->AddText(labelFont, fontSize, ImVec2(top.x + 4.0f * scale, rowMid(0) - fontSize * 0.5f),
                     IM_COL32(150, 155, 165, 255), "no events: double-click here or + Event");
    for (size_t r = 0; r < rowNames.size(); ++r)
      track->AddText(labelFont, fontSize, ImVec2(top.x + 4.0f * scale, rowMid(r) - fontSize * 0.5f),
                     IM_COL32(210, 215, 225, 255), rowNames[r].c_str());
    track->PopClipRect();
  }

  void drawEvents() {
    for (size_t i = 0; i < list.size(); ++i) {
      const json &event = list[i];
      const float y = rowMid(rowOf(event.value("name", std::string())));
      const bool chosen = static_cast<int>(i) == view.event;
      if (event.contains("from")) {
        const float x0 = xOf(event.value("from", 0.0f)), x1 = std::max(xOf(event.value("to", 1.0f)), x0 + 2.0f * scale);
        track->AddRectFilled(ImVec2(x0, y - 5.0f * scale), ImVec2(x1, y + 5.0f * scale),
                             chosen ? IM_COL32(255, 210, 110, 255) : IM_COL32(80, 130, 190, 255), 3.0f * scale);
      } else {
        const float x = xOf(event.value("at", 0.0f)), h = 6.0f * scale;
        track->AddQuadFilled(ImVec2(x, y - h), ImVec2(x + h, y), ImVec2(x, y + h), ImVec2(x - h, y),
                             chosen ? IM_COL32(255, 210, 110, 255) : IM_COL32(120, 200, 240, 255));
      }
    }
  }

  void drawPlayhead() {
    char label[64];
    const float playX = xOf(playAt);
    track->AddLine(ImVec2(playX, top.y), ImVec2(playX, rowsBottom),
                   running ? IM_COL32(90, 230, 120, 255) : IM_COL32(245, 245, 245, 255), 1.5f * scale);
    if (duration > 0.0f)
      std::snprintf(label, sizeof(label), "%.2f s", playAt * duration);
    else
      std::snprintf(label, sizeof(label), "%.2f", playAt);
    track->AddText(labelFont, fontSize * 0.85f, ImVec2(playX + 3.0f * scale, rowsBottom - fontSize),
                   IM_COL32(245, 245, 245, 255), label);
  }

  // Double-click: a point of that row's name at the time; on the empty space below the rows, the add popup
  void doubleClick() {
    if (areaHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !inRuler) {
      if (inRows && !rowNames.empty() && hitTest().index < 0) {
        const size_t row = std::min(rowNames.size() - 1, static_cast<size_t>((mouse.y - rowsTop) / rowHeight));
        int added = -1;
        std::string error;
        if (report(doc.addEvent(layer, view.name, rowNames[row], false,
                                animatorTimeline::snapTime(tOf(mouse.x), duration, io.KeyAlt), error, &added),
                   error)) {
          view.event = added;
          view.eventOwner = owner;
        }
      } else if (!inRows || rowNames.empty()) {
        view.eventAsWindow = false;
        view.eventText[0] = '\0';
        ImGui::OpenPopup("animator-add-event");
      }
    }
  }

  // Click: the ruler scrubs (when not running), an event is selected and may be dragged, empty space clears the
  // selection
  void click() {
    if (areaHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      if (inRuler) {
        if (!running) {
          view.eventDrag = AnimatorView::EventDrag::Scrub;
          view.posing = true;
          view.posingOwner = owner;
        }
      } else {
        const Hit hit = hitTest();
        if (hit.index >= 0) {
          const json &event = list[static_cast<size_t>(hit.index)];
          view.event = hit.index;
          view.eventOwner = owner;
          view.eventDrag = hit.kind;
          // A point's moment, for its drag; kept to the clip (a file edited by hand may say otherwise), the end not
          // before the start, so the drag's limits below are in order
          view.dragFrom = std::clamp(event.value("from", event.value("at", 0.0f)), 0.0f, 1.0f);
          view.dragTo = std::clamp(event.value("to", 0.0f), view.dragFrom, 1.0f);
          view.dragStart = tOf(mouse.x);
        } else {
          view.event = -1;
        }
      }
    }
  }

  // A drag: every frame it writes the document (one undo step, closed when the button is released)
  void drag() {
    if (view.eventDrag != AnimatorView::EventDrag::None) {
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        view.eventDrag = AnimatorView::EventDrag::None;
      } else {
        const float time = animatorTimeline::snapTime(tOf(mouse.x), duration, io.KeyAlt);
        // A window keeps at least a frame (a hundredth when the clip is shorter than a couple of frames); moved
        // whole, it keeps its own width even when narrower than that
        const float step = animatorTimeline::snapStep(duration);
        const float minWidth = step >= 0.5f ? 0.01f : step;
        const bool chosen = view.event >= 0;
        std::string error;
        int moved = view.event;
        switch (view.eventDrag) {
        case AnimatorView::EventDrag::Scrub:
          view.scrub = time;
          break;
        case AnimatorView::EventDrag::Point: {
          // Moved by the frames the mouse moved, so a press beside the diamond does not make it jump
          const float at =
              animatorTimeline::snapTime(view.dragFrom + tOf(mouse.x) - view.dragStart, duration, io.KeyAlt);
          if (chosen && report(doc.setEventAt(layer, view.name, view.event, at, error, &moved), error))
            view.event = moved;
          break;
        }
        case AnimatorView::EventDrag::Whole: {
          // The whole window moves by the frames the mouse moved, kept inside the clip
          const float delta = std::clamp(time - animatorTimeline::snapTime(view.dragStart, duration, io.KeyAlt),
                                         -view.dragFrom, 1.0f - view.dragTo);
          if (chosen &&
              report(doc.setEventWindow(layer, view.name, view.event, view.dragFrom + delta, view.dragTo + delta,
                                        std::min(minWidth, view.dragTo - view.dragFrom), error, &moved),
                     error))
            view.event = moved;
          break;
        }
        case AnimatorView::EventDrag::From:
        case AnimatorView::EventDrag::To:
          if (chosen) {
            const json &event = list[static_cast<size_t>(view.event)];
            const bool fromEdge = view.eventDrag == AnimatorView::EventDrag::From;
            const float from = fromEdge ? time : event.value("from", 0.0f);
            const float to = fromEdge ? event.value("to", 1.0f) : time;
            if (report(doc.setEventWindow(layer, view.name, view.event, from, to, minWidth, error, &moved), error))
              view.event = moved;
          }
          break;
        default:
          break;
        }
      }
    }
  }

  // The preview character at the playhead, while the game is frozen (editing or paused) and the ruler was used for
  // this state; a blend shows its first clip at that point of the cycle
  void pose() {
    if (view.posing && (view.posingOwner != owner || !engine.editing().isFrozen() || empty || view.preview < 0))
      view.posing = false;
    if (view.posing) {
      const std::string clip = clipOf(state);
      const float length = duration > 0.0f ? duration : animation.clipDuration(view.preview, clip);
      animation.setPreviewPose(view.preview, clip, playAt * length);
    }
  }

  // Right-click on an event: its menu
  void openEventMenu() {
    if (areaHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !inRuler) {
      const Hit hit = hitTest();
      if (hit.index >= 0) {
        view.event = hit.index;
        view.eventOwner = owner;
        ImGui::OpenPopup("animator-event-menu");
      }
    }
  }

  // Whether it asked for the rename popup, opened after the menu closes: one opened from inside another has another ID
  bool eventMenu() {
    bool openRename = false;
    if (ImGui::BeginPopup("animator-event-menu")) {
      if (view.event >= 0) {
        const json &event = list[static_cast<size_t>(view.event)];
        const std::string name = event.value("name", std::string());
        const bool window = event.contains("from");
        if (ImGui::MenuItem("Rename")) {
          std::snprintf(view.eventText, sizeof(view.eventText), "%s", name.c_str());
          view.eventRename = 1;
          openRename = true;
        }
        if (ImGui::MenuItem(("Rename all \"" + name + "\" in this state").c_str())) {
          std::snprintf(view.eventText, sizeof(view.eventText), "%s", name.c_str());
          view.eventRename = 2;
          openRename = true;
        }
        if (ImGui::MenuItem(window ? "Convert to point" : "Convert to window")) {
          std::string error;
          int moved = view.event;
          if (report(doc.convertEvent(layer, view.name, view.event, !window, error, &moved), error))
            view.event = moved;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Delete")) {
          std::string error;
          if (report(doc.deleteEvent(layer, view.name, view.event, error), error))
            view.event = -1;
        }
      }
      ImGui::EndPopup();
    }
    return openRename;
  }

  void renamePopup() {
    if (ImGui::BeginPopup("animator-rename-event")) {
      ImGui::TextUnformatted(view.eventRename == 2 ? "Rename every event of this name in the state"
                                                   : "Rename this event");
      ImGui::SetNextItemWidth(180.0f * scale);
      const bool enter = ImGui::InputText("##eventrename", view.eventText, sizeof(view.eventText),
                                          ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine();
      if ((ImGui::Button("OK") || enter) && view.event >= 0) {
        std::string error;
        const std::string from = list[static_cast<size_t>(view.event)].value("name", std::string());
        const bool ok = view.eventRename == 2
                            ? report(doc.renameEvents(layer, view.name, from, view.eventText, error), error)
                            : report(doc.renameEvent(layer, view.name, view.event, view.eventText, error), error);
        if (ok)
          ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
  }

  void addPopup() {
    if (ImGui::BeginPopup("animator-add-event")) {
      ImGui::TextUnformatted("New event at the playhead");
      ImGui::SetNextItemWidth(180.0f * scale);
      const bool enter = ImGui::InputText("Name##newevent", view.eventText, sizeof(view.eventText),
                                          ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::Checkbox("Window##newevent", &view.eventAsWindow);
      ImGui::SameLine();
      if (ImGui::Button("Add") || enter) {
        std::string error;
        int added = -1;
        if (report(doc.addEvent(layer, view.name, view.eventText, view.eventAsWindow, playAt, error, &added), error)) {
          view.event = added;
          view.eventOwner = owner;
          ImGui::CloseCurrentPopup();
        }
      }
      ImGui::EndPopup();
    }
  }

  // Delete removes the selected event (the canvas's Delete leaves the state alone while one is selected)
  void deleteKey() {
    if (view.event >= 0 && (areaHovered || windowFocused) && ImGui::IsKeyPressed(ImGuiKey_Delete, false) &&
        !io.WantTextInput) {
      std::string error;
      if (report(doc.deleteEvent(layer, view.name, view.event, error), error))
        view.event = -1;
    }
  }
};
} // namespace

void drawAnimatorTimeline(AnimatorFrame &frame, float height) {
  AnimatorView &view = frame.view;
  const std::string owner = frame.layer + '\n' + view.name;
  const bool stateSelected = view.selection == AnimatorView::Selection::State;
  if (!stateSelected || view.eventOwner != owner || !view.timelineOpen)
    view.event = -1;
  if (!view.timelineOpen)
    return;
  ImGui::BeginChild("animator-timeline", ImVec2(0, height), true);
  if (nlohmann::ordered_json *state = stateSelected ? frame.doc.state(frame.layer, view.name) : nullptr)
    AnimatorTimeline(frame, owner, *state).draw();
  else
    ImGui::TextDisabled("Select a state on the canvas to see the events of its clip here.");
  ImGui::EndChild();
}
