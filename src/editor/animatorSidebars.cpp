// The Animator window's sidebars: the file's parameters, and the fields of what is selected (a state, a transition or
// the layer).

#include "editor/animatorPanels.h"
#include "systems/animation/animationGraph.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <imgui/imgui_stdlib.h>
#include <utility>

namespace {
const std::vector<std::string> kFloatOps = {">", "<", ">=", "<=", "==", "!="};
const std::vector<std::string> kBoolOps = {"true", "false"};
const std::vector<std::string> kTriggerOps = {"trigger"};

// The operators a parameter of this type takes (the parser accepts any, the editor offers these)
const std::vector<std::string> &opsOf(const std::string &type) {
  if (type == "bool")
    return kBoolOps;
  if (type == "trigger")
    return kTriggerOps;
  return kFloatOps;
}

// The operator a new condition starts with, for a parameter's type
std::string firstOp(const std::string &type) { return opsOf(type).front(); }

bool needsValue(const std::string &op) {
  return op == ">" || op == "<" || op == ">=" || op == "<=" || op == "==" || op == "!=";
}

// Shows a combo of names; true when the user picked another one
bool pickName(const char *label, std::string &value, const std::vector<std::string> &names) {
  bool changed = false;
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::BeginCombo(label, value.c_str())) {
    for (const std::string &name : names)
      if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
        value = name;
        changed = true;
      }
    ImGui::EndCombo();
  }
  return changed;
}

// A name you type, applied on Enter or when the field is left (a rename of a state, layer or parameter). The buffer is
// the editor's own copy, so the field keeps what was typed until the name it shows changes.
bool nameField(AnimatorView &view, const char *label, const std::string &key, const std::string &current,
               const std::function<bool(const std::string &)> &apply) {
  if (view.nameFor != key) {
    std::strncpy(view.nameBuffer, current.c_str(), sizeof(view.nameBuffer) - 1);
    view.nameBuffer[sizeof(view.nameBuffer) - 1] = '\0';
    view.nameFor = key;
  }
  ImGui::SetNextItemWidth(-1.0f);
  const bool done =
      ImGui::InputText(label, view.nameBuffer, sizeof(view.nameBuffer), ImGuiInputTextFlags_EnterReturnsTrue) ||
      ImGui::IsItemDeactivatedAfterEdit();
  if (!done)
    return false;
  const std::string text = view.nameBuffer;
  view.nameFor.clear(); // shown again from the file next frame (a rename that works moves the key)
  return text != current && apply(text);
}

class AnimatorParams : AnimatorPanel {
public:
  explicit AnimatorParams(AnimatorFrame &frame) : AnimatorPanel(frame) {}

  void draw(ImVec2 size) {
    ImGui::BeginChild("animator-params", size, true);
    ImGui::TextUnformatted("Parameters");
    if (ImGui::SmallButton("+ Parameter"))
      ImGui::OpenPopup("animator-add-param");
    if (ImGui::BeginPopup("animator-add-param")) {
      for (const char *type : {"float", "bool", "trigger"})
        if (ImGui::MenuItem(type)) {
          std::string error;
          const std::string name = freeName();
          if (report(doc.addParam(name, type, error), error)) {
            view.selection = AnimatorView::Selection::Param;
            view.name = name;
          }
        }
      ImGui::EndPopup();
    }
    for (auto it = params().begin(); it != params().end(); ++it) {
      const std::string name = it.key();
      const std::string label = name + "  (" + typeOf(it.value()) + ")";
      if (ImGui::Selectable(label.c_str(), view.selection == AnimatorView::Selection::Param && view.name == name)) {
        view.selection = AnimatorView::Selection::Param;
        view.name = name;
      }
    }
    if (view.selection == AnimatorView::Selection::Param)
      drawSelected();
    ImGui::EndChild();
  }

private:
  // The first name "param N" that the file's parameters do not use
  std::string freeName() const {
    for (int n = 1;; ++n) {
      std::string name = "param " + std::to_string(n);
      if (!params().contains(name))
        return name;
    }
  }

  // The selected one's fields and its live value
  void drawSelected() {
    json *spec = doc.param(view.name);
    if (!spec) {
      view.selection = AnimatorView::Selection::None;
      return;
    }
    ImGui::Separator();
    const std::string type = typeOf(*spec);
    nameField(view, "Name##param", "param:" + view.name, view.name, [&](const std::string &to) {
      const std::string from = view.name;
      std::string error;
      const bool ok = report(doc.renameParam(from, to, error), error);
      if (ok) {
        view.name = to;
        animation.renameParameter(doc.asset(), from, to); // the running machines keep the value
      }
      return ok;
    });
    spec = doc.param(view.name); // a rename moves them all in memory
    std::string next = type;
    std::string error;
    if (pickName("Type##param", next, {"float", "bool", "trigger"}) &&
        report(doc.setParamType(view.name, next, error), error))
      spec = doc.param(view.name);
    if (spec && type == "float") {
      float value = spec->value("default", 0.0f);
      if (ImGui::DragFloat("Default##param", &value, 0.01f) && value != spec->value("default", 0.0f)) {
        (*spec)["default"] = value;
        doc.touch();
      }
    } else if (spec && type == "bool") {
      bool flag = spec->value("default", 0.0f) != 0.0f;
      if (ImGui::Checkbox("Default##param", &flag)) {
        (*spec)["default"] = flag;
        doc.touch();
      }
    }
    if (spec) {
      std::string source = spec->value("source", std::string("none"));
      if (pickName("Source##param", source,
                   {"none", "speed", "forwardSpeed", "sideSpeed", "verticalSpeed", "grounded"})) {
        if (source == "none")
          spec->erase("source");
        else
          (*spec)["source"] = source;
        doc.touch();
      }
    }
    if (machine && machine->params.count(view.name)) {
      float &live = machine->params[view.name];
      if (type == "trigger") {
        if (ImGui::Button("Raise##live"))
          live = 1.0f;
      } else if (type == "bool") {
        bool flag = live != 0.0f;
        if (ImGui::Checkbox("Live value##live", &flag))
          live = flag ? 1.0f : 0.0f;
      } else {
        ImGui::DragFloat("Live value##live", &live, 0.02f);
      }
    }
    if (ImGui::SmallButton("Delete##param") && report(doc.deleteParam(view.name, error), error))
      view.selection = AnimatorView::Selection::None;
  }
};

class AnimatorInspector : AnimatorPanel {
public:
  explicit AnimatorInspector(AnimatorFrame &frame) : AnimatorPanel(frame) {}

  void draw(ImVec2 size) {
    ImGui::BeginChild("animator-inspector", size, true);
    if (view.selection == AnimatorView::Selection::State) {
      drawState();
    } else if (view.selection == AnimatorView::Selection::Transition) {
      drawTransition();
    } else if (layer != AnimationGraph::kBaseLayer) {
      drawLayer();
    } else {
      ImGui::TextWrapped(
          "Select a state or a transition. Right-click the canvas for New state. Middle-drag or Alt+drag "
          "pans, the wheel zooms, Shift+drag from a state makes a transition.");
    }
    ImGui::EndChild();
  }

private:
  void drawState() {
    json *state = doc.state(layer, view.name);
    if (!state) {
      view.selection = AnimatorView::Selection::None;
      return;
    }
    ImGui::TextUnformatted("State");
    nameField(view, "Name##state", "state:" + layer + ":" + view.name, view.name, [&](const std::string &to) {
      const std::string from = view.name;
      std::string error;
      const bool ok = report(doc.renameState(layer, from, to, error), error);
      if (ok)
        view.name = to;
      return ok;
    });
    state = doc.state(layer, view.name);
    bool isDefault = doc.defaultOf(layer) == view.name;
    std::string error;
    if (ImGui::Checkbox("Default state##state", &isDefault) && isDefault) {
      report(doc.setDefault(layer, view.name, error), error);
      state = doc.state(layer, view.name); // a file with no default gets one: its states may move in memory
    }
    chooseBlend(*state);
    if (state->contains("blend"))
      drawBlend((*state)["blend"]);
    else
      drawClip(*state);
    drawTime(*state);
    float speed = state->value("speed", 1.0f);
    if (!state->contains("time") && ImGui::DragFloat("Speed##state", &speed, 0.01f) &&
        speed != state->value("speed", 1.0f)) {
      (*state)["speed"] = speed;
      doc.touch();
    }
    bool loop = state->value("loop", true);
    if (ImGui::Checkbox("Loop##state", &loop)) {
      if (loop)
        state->erase("loop");
      else
        (*state)["loop"] = false;
      doc.touch();
    }
    if (layer == AnimationGraph::kBaseLayer) {
      drawRootMotion(*state);
      drawFootIK(*state);
    }
    drawEvents(*state);
    ImGui::Separator();
    if (ImGui::SmallButton("Delete state##state") && report(doc.deleteState(layer, view.name, error), error))
      view.selection = AnimatorView::Selection::None;
  }

  // What moves the clip on: the clock, or a parameter that says where in it to be
  void drawTime(json &state) {
    const std::string now = state.value("time", std::string());
    if (ImGui::BeginCombo("Time##state", now.empty() ? "(the clock)" : now.c_str())) {
      std::vector<std::string> choices = floatParams();
      choices.insert(choices.begin(), std::string());
      for (const std::string &name : choices)
        if (ImGui::Selectable(name.empty() ? "(the clock)" : name.c_str(), name == now) && name != now) {
          if (name.empty())
            state.erase("time");
          else
            state["time"] = name;
          doc.touch();
        }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "A float parameter that says where in the clip it is, in clips: 0.5 is halfway, 1.5 the same\n"
          "a lap later. For what follows a distance: a ladder, a door, a lever. Speed does not count then.");
  }

  void chooseBlend(json &state) {
    bool blend = state.contains("blend");
    if (ImGui::Checkbox("Blend by parameters##state", &blend)) {
      if (blend) {
        const std::vector<std::string> floats = floatParams();
        const std::string clip = state.value("clip", std::string());
        state.erase("clip");
        state["blend"] = json{{"param", floats.empty() ? std::string() : floats.front()}, {"clips", json::array()}};
        if (!clip.empty())
          state["blend"]["clips"].push_back(json{{"clip", clip}, {"at", 0.0f}});
      } else {
        const json clipsNow = state["blend"].value("clips", kNoArray);
        state.erase("blend");
        if (!clipsNow.empty() && clipsNow[0].is_object())
          state["clip"] = clipsNow[0].value("clip", std::string());
      }
      doc.touch();
    }
  }

  void drawBlend(json &blendSpec) {
    std::vector<std::string> names = AnimatorDocument::blendParams(blendSpec);
    names.resize(2);
    if (pickName("Parameter##blend", names[0], floatParams())) {
      AnimatorDocument::setBlendParams(blendSpec, names[0], names[1]);
      doc.touch();
    }
    // A second one puts the clips on a plane: walking forward and back by one, to the sides by the other
    if (ImGui::BeginCombo("And by##blend", names[1].empty() ? "(one parameter)" : names[1].c_str())) {
      std::vector<std::string> choices = floatParams();
      choices.insert(choices.begin(), std::string());
      for (const std::string &name : choices)
        if (ImGui::Selectable(name.empty() ? "(one parameter)" : name.c_str(), name == names[1])) {
          names[1] = name;
          AnimatorDocument::setBlendParams(blendSpec, names[0], names[1]);
          doc.touch();
        }
      ImGui::EndCombo();
    }
    if (!blendSpec.contains("clips") || !blendSpec["clips"].is_array())
      blendSpec["clips"] = json::array();
    const bool plane = !names[1].empty();
    if (plane)
      drawPlane(blendSpec["clips"], names);
    int remove = -1;
    for (size_t i = 0; i < blendSpec["clips"].size(); ++i) {
      json &point = blendSpec["clips"][i];
      ImGui::PushID(static_cast<int>(i));
      std::string clip = point.value("clip", std::string());
      ImGui::SetNextItemWidth(-60.0f * scale);
      if (clips.empty() ? ImGui::InputText("##clip", &clip) : pickName("##clip", clip, clips)) {
        point["clip"] = clip;
        doc.touch();
      }
      glm::vec2 at = AnimatorDocument::blendPlace(point);
      ImGui::SetNextItemWidth(-30.0f * scale);
      if (plane ? ImGui::DragFloat2("at##at", &at.x, 0.01f) : ImGui::DragFloat("at##at", &at.x, 0.01f)) {
        AnimatorDocument::setBlendPlace(point, at, plane);
        doc.touch();
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("x"))
        remove = static_cast<int>(i);
      float speed = point.value("speed", 1.0f);
      ImGui::SetNextItemWidth(-60.0f * scale);
      if (ImGui::DragFloat("speed##speed", &speed, 0.01f, 0.05f, 10.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
        if (speed == 1.0f)
          point.erase("speed");
        else
          point["speed"] = AnimatorDocument::tidy(speed);
        doc.touch();
      }
      ImGui::PopID();
    }
    if (remove >= 0) {
      blendSpec["clips"].erase(blendSpec["clips"].begin() + remove);
      doc.touch();
    }
    if (ImGui::SmallButton("+ Clip")) {
      const glm::vec2 last =
          blendSpec["clips"].empty() ? glm::vec2(-1.0f, 0.0f) : AnimatorDocument::blendPlace(blendSpec["clips"].back());
      json point{{"clip", clips.empty() ? std::string() : clips.front()}};
      AnimatorDocument::setBlendPlace(point, last + glm::vec2(1.0f, 0.0f), plane);
      blendSpec["clips"].push_back(point);
      doc.touch();
    }
  }

  // The clips of a blend by two parameters where they are, to drag; while the game plays, also where the parameters
  // are, with each clip as solid as it shows in the pose
  void drawPlane(json &points, const std::vector<std::string> &names) {
    const float side = std::min(ImGui::GetContentRegionAvail().x, 240.0f * scale);
    if (side < 40.0f * scale)
      return;
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##plane", ImVec2(side, side));
    // Room around the farthest one, the same both ways; it holds still while one is dragged
    ImGuiStorage *kept = ImGui::GetStateStorage();
    const ImGuiID reachKey = ImGui::GetID("plane-reach"), dragKey = ImGui::GetID("plane-drag");
    float reach = kept->GetFloat(reachKey, 1.0f);
    int dragged = kept->GetInt(dragKey, -1);
    if (dragged < 0) {
      reach = 0.0f;
      for (const json &point : points) {
        const glm::vec2 at = glm::abs(AnimatorDocument::blendPlace(point));
        reach = std::max({reach, at.x, at.y});
      }
      reach = reach > 0.0f ? reach * 1.25f : 1.0f;
      kept->SetFloat(reachKey, reach);
    }
    const auto toScreen = [&](glm::vec2 at) {
      return ImVec2(corner.x + (at.x / reach * 0.5f + 0.5f) * side, corner.y + (0.5f - at.y / reach * 0.5f) * side);
    };
    const auto toPlace = [&](ImVec2 at) {
      return glm::vec2(((at.x - corner.x) / side - 0.5f) * 2.0f, (0.5f - (at.y - corner.y) / side) * 2.0f) * reach;
    };

    AnimationGraph::State shown;
    for (const json &point : points)
      shown.blend.push_back({std::string(), 1.0f, AnimatorDocument::blendPlace(point)});
    std::vector<float> shares(points.size(), 1.0f);
    glm::vec2 now{0.0f};
    if (machine) {
      for (int axis = 0; axis < 2; ++axis)
        if (const auto value = machine->params.find(names[axis]); value != machine->params.end())
          now[axis] = value->second;
      shown.blendShares(now, shares);
    }

    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 end(corner.x + side, corner.y + side), middle = toScreen(glm::vec2(0.0f));
    draw->PushClipRect(corner, end, true);
    draw->AddRectFilled(corner, end, IM_COL32(24, 26, 30, 255), 4.0f * scale);
    draw->AddLine(ImVec2(corner.x, middle.y), ImVec2(end.x, middle.y), IM_COL32(70, 74, 82, 255));
    draw->AddLine(ImVec2(middle.x, corner.y), ImVec2(middle.x, end.y), IM_COL32(70, 74, 82, 255));
    const float line = ImGui::GetTextLineHeight();
    // The axes are named in corners, away from the clips that lie on them
    const float gap = 4.0f * scale;
    draw->AddText(ImVec2(end.x - ImGui::CalcTextSize(names[0].c_str()).x - gap, end.y - line - gap),
                  IM_COL32(150, 155, 165, 255), names[0].c_str());
    draw->AddText(ImVec2(corner.x + gap, corner.y + gap), IM_COL32(150, 155, 165, 255), names[1].c_str());
    const float radius = 5.0f * scale;
    int under = -1;
    for (size_t i = 0; i < points.size(); ++i) {
      const ImVec2 at = toScreen(shown.blend[i].at);
      if (std::hypot(io.MousePos.x - at.x, io.MousePos.y - at.y) <= radius * 1.8f)
        under = static_cast<int>(i);
      const int solid = 70 + static_cast<int>(185.0f * shares[i]);
      draw->AddCircleFilled(at, radius, IM_COL32(110, 170, 255, solid));
      draw->AddCircle(at, radius, IM_COL32(190, 215, 255, 255));
      const std::string clip = points[i].value("clip", std::string());
      const float width = ImGui::CalcTextSize(clip.c_str()).x;
      const float left = std::max(corner.x + gap, std::min(at.x - width * 0.5f, end.x - gap - width));
      draw->AddText(ImVec2(left, at.y - radius - line),
                    IM_COL32(215, 218, 224, 80 + static_cast<int>(175.0f * shares[i])), clip.c_str());
    }
    if (machine)
      draw->AddCircleFilled(toScreen(glm::clamp(now, glm::vec2(-reach), glm::vec2(reach))), radius * 0.7f,
                            IM_COL32(255, 180, 70, 255));
    draw->PopClipRect();

    if (ImGui::IsItemActivated())
      dragged = under;
    if (!ImGui::IsItemActive())
      dragged = -1;
    kept->SetInt(dragKey, dragged);
    if (dragged >= 0 && dragged < static_cast<int>(points.size()) && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      const glm::vec2 to = glm::clamp(toPlace(io.MousePos), glm::vec2(-reach), glm::vec2(reach));
      AnimatorDocument::setBlendPlace(points[dragged], glm::round(to * 100.0f) / 100.0f, true);
      doc.touch();
    }
  }

  void drawClip(json &state) {
    std::string clip = state.value("clip", std::string());
    if (clips.empty() ? ImGui::InputText("Clip##state", &clip) : pickName("Clip##state", clip, clips)) {
      state["clip"] = clip;
      doc.touch();
    }
  }

  // Off, or on with a scale and the rotation the clip's root bone turns
  void drawRootMotion(json &state) {
    bool rootMotion = state.contains("rootMotion") && state["rootMotion"] != false;
    if (ImGui::Checkbox("Root motion##state", &rootMotion)) {
      if (rootMotion)
        state["rootMotion"] = true;
      else
        state.erase("rootMotion");
      doc.touch();
    }
    if (rootMotion) {
      const json motion = state["rootMotion"];
      float rootScale = motion.is_object() ? motion.value("scale", 1.0f) : 1.0f;
      bool rotation = motion.is_object() && motion.value("rotation", false);
      bool changed = ImGui::DragFloat("Scale##motion", &rootScale, 0.05f, 0.0f, 0.0f, "%.2f");
      changed = ImGui::Checkbox("Rotation##motion", &rotation) || changed;
      if (changed) {
        json next = json::object();
        if (rootScale != 1.0f)
          next["scale"] = rootScale;
        if (rotation)
          next["rotation"] = true;
        state["rootMotion"] = next.empty() ? json(true) : next;
        doc.touch();
      }
    }
  }

  // The graph's setting, or on or off for this state
  void drawFootIK(json &state) {
    std::string ikText = !state.contains("footIK") ? "inherit" : state["footIK"].get<bool>() ? "on" : "off";
    if (pickName("Foot IK##state", ikText, {"inherit", "on", "off"})) {
      if (ikText == "inherit")
        state.erase("footIK");
      else
        state["footIK"] = ikText == "on";
      doc.touch();
    }
  }

  // Events: a row each, a click selects it (as on the timeline); the selected one's fields below, every change
  // through the document's event edits (times in 0..1, a window's from before its to, the list kept in order)
  void drawEvents(json &state) {
    ImGui::TextDisabled("Events");
    const std::string eventOwner = layer + '\n' + view.name;
    const json &events = state.contains("events") && state["events"].is_array() ? state["events"] : kNoArray;
    if (view.eventOwner != eventOwner || view.event >= static_cast<int>(events.size()))
      view.event = -1;
    for (size_t i = 0; i < events.size(); ++i) {
      const json &event = events[i];
      char row[160];
      if (event.contains("from"))
        std::snprintf(row, sizeof(row), "%s  %.2f-%.2f##event%zu", event.value("name", std::string()).c_str(),
                      event.value("from", 0.0f), event.value("to", 1.0f), i);
      else
        std::snprintf(row, sizeof(row), "%s  %.2f##event%zu", event.value("name", std::string()).c_str(),
                      event.value("at", 0.0f), i);
      if (ImGui::Selectable(row, static_cast<int>(i) == view.event)) {
        view.event = static_cast<int>(i);
        view.eventOwner = eventOwner;
      }
    }
    std::string eventError;
    if (view.event >= 0) {
      ImGui::PushID(1000);
      const json &event = events[static_cast<size_t>(view.event)];
      std::string eventName = event.value("name", std::string());
      ImGui::SetNextItemWidth(-1.0f);
      if (ImGui::InputText("##eventname", &eventName) && !eventName.empty())
        report(doc.renameEvent(layer, view.name, view.event, eventName, eventError), eventError);
      bool window = event.contains("from");
      int moved = view.event;
      if (ImGui::Checkbox("window##event", &window) &&
          report(doc.convertEvent(layer, view.name, view.event, window, eventError, &moved), eventError))
        view.event = moved;
      const json &current = events[static_cast<size_t>(view.event)];
      if (current.contains("from")) {
        float from = current.value("from", 0.0f), to = current.value("to", 1.0f);
        const bool a = ImGui::DragFloat("from##event", &from, 0.005f, 0.0f, 1.0f, "%.4f");
        const bool b = ImGui::DragFloat("to##event", &to, 0.005f, 0.0f, 1.0f, "%.4f");
        if ((a || b) &&
            report(doc.setEventWindow(layer, view.name, view.event, from, to, 0.0001f, eventError, &moved), eventError))
          view.event = moved;
      } else {
        float at = current.value("at", 0.0f);
        if (ImGui::DragFloat("at##event", &at, 0.005f, 0.0f, 1.0f, "%.4f") &&
            report(doc.setEventAt(layer, view.name, view.event, at, eventError, &moved), eventError))
          view.event = moved;
      }
      if (ImGui::SmallButton("Delete event##event") &&
          report(doc.deleteEvent(layer, view.name, view.event, eventError), eventError))
        view.event = -1;
      ImGui::PopID();
    }
    if (ImGui::SmallButton("+ Event##inspector")) {
      int added = -1;
      if (report(doc.addEvent(layer, view.name, "event", false, 0.5f, eventError, &added), eventError)) {
        view.event = added;
        view.eventOwner = eventOwner;
      }
    }
  }

  void drawTransition() {
    json &transitionList = doc.transitionsOf(layer);
    if (view.transition < 0 || view.transition >= static_cast<int>(transitionList.size())) {
      view.selection = AnimatorView::Selection::None;
      return;
    }
    json &t = transitionList[view.transition];
    ImGui::Text("Transition %d", view.transition);
    const std::vector<std::string> stateNames = stateNamesOf(states());
    std::vector<std::string> fromNames = stateNames;
    fromNames.insert(fromNames.begin(), kAnyState);
    std::string from = t.value("from", std::string(kAnyState));
    if (pickName("From##transition", from, fromNames)) {
      t["from"] = from;
      doc.touch();
    }
    std::string to = t.value("to", std::string());
    if (pickName("To##transition", to, stateNames)) {
      t["to"] = to;
      doc.touch();
    }
    float fade = t.contains("fade") ? t["fade"].get<float>() : 0.2f;
    if (ImGui::DragFloat("Fade (s)##transition", &fade, 0.01f, 0.0f, 10.0f) &&
        (!t.contains("fade") || fade != t["fade"].get<float>())) {
      t["fade"] = fade;
      doc.touch();
    }
    bool waits = t.contains("exitTime");
    if (ImGui::Checkbox("Wait for exit time##transition", &waits)) {
      if (waits)
        t["exitTime"] = 0.9f;
      else
        t.erase("exitTime");
      doc.touch();
    }
    if (waits) {
      float exit = t.value("exitTime", 0.9f);
      if (ImGui::DragFloat("Exit time (share)##transition", &exit, 0.01f, 0.0f, 1.0f)) {
        t["exitTime"] = exit;
        doc.touch();
      }
    }
    drawConditions(t);
    ImGui::Separator();
    int moved = view.transition;
    std::string error;
    if (ImGui::SmallButton("Move up##transition") && doc.moveTransition(layer, view.transition, -1, &moved))
      view.transition = moved;
    ImGui::SameLine();
    if (ImGui::SmallButton("Move down##transition") && doc.moveTransition(layer, view.transition, 1, &moved))
      view.transition = moved;
    ImGui::TextWrapped("The first transition that holds wins, among those from the same state.");
    if (ImGui::SmallButton("Delete transition##transition") &&
        report(doc.deleteTransition(layer, view.transition), "no such transition"))
      view.selection = AnimatorView::Selection::None;
  }

  void drawConditions(json &t) {
    ImGui::TextDisabled("Conditions (all must hold)");
    if (!t.contains("when") || !t["when"].is_array())
      t["when"] = json::array();
    std::vector<std::string> paramNames;
    for (auto it = params().begin(); it != params().end(); ++it)
      paramNames.push_back(it.key());
    int removeCondition = -1;
    for (size_t i = 0; i < t["when"].size(); ++i) {
      json &condition = t["when"][i];
      ImGui::PushID(static_cast<int>(i) + 2000);
      std::string param = condition.value("param", std::string());
      ImGui::SetNextItemWidth(-30.0f * scale);
      if (pickName("##param", param, paramNames)) {
        condition["param"] = param;
        condition["op"] = firstOp(params().contains(param) ? typeOf(params()[param]) : std::string("float"));
        doc.touch();
      }
      const std::string type = params().contains(param) ? typeOf(params()[param]) : std::string("float");
      std::string op = condition.value("op", firstOp(type));
      ImGui::SetNextItemWidth(70.0f * scale);
      if (pickName("##op", op, opsOf(type))) {
        condition["op"] = op;
        doc.touch();
      }
      if (needsValue(op) && type == "float") {
        ImGui::SameLine();
        float value = condition.value("value", 0.0f);
        ImGui::SetNextItemWidth(60.0f * scale);
        if (ImGui::DragFloat("##value", &value, 0.01f)) {
          condition["value"] = value;
          doc.touch();
        }
      }
      if (ImGui::SmallButton("x##condition"))
        removeCondition = static_cast<int>(i);
      ImGui::PopID();
    }
    if (removeCondition >= 0) {
      t["when"].erase(t["when"].begin() + removeCondition);
      doc.touch();
    }
    if (ImGui::SmallButton("+ Condition") && !paramNames.empty()) {
      const std::string type = typeOf(params()[paramNames.front()]);
      t["when"].push_back(json{{"param", paramNames.front()}, {"op", firstOp(type)}, {"value", 0.0f}});
      doc.touch();
    }
  }

  void drawLayer() {
    ImGui::TextUnformatted("Layer");
    nameField(view, "Name##layer", "layer:" + layer, layer, [&](const std::string &to) {
      std::string error;
      const bool ok = report(doc.renameLayer(layer, to, error), error);
      if (ok)
        view.layer = to;
      return ok;
    });
    json *found = doc.layer(view.layer);
    if (!found)
      return;
    json &set = *found;
    bool additive = set.value("additive", false);
    if (ImGui::Checkbox("Additive##layer", &additive)) {
      set["additive"] = additive;
      doc.touch();
    }
    // Weight: a number, or the name of a float parameter
    bool byParam = set.contains("weight") && set["weight"].is_string();
    if (ImGui::RadioButton("Weight number##layer", !byParam) && byParam) {
      set["weight"] = 1.0f;
      doc.touch();
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Weight param##layer", byParam) && !byParam && !floatParams().empty()) {
      set["weight"] = floatParams().front();
      doc.touch();
    }
    byParam = set.contains("weight") && set["weight"].is_string();
    if (!byParam) {
      float weight = set.value("weight", 1.0f);
      if (ImGui::DragFloat("Weight##layer", &weight, 0.01f, 0.0f, 1.0f) && weight != set.value("weight", 1.0f)) {
        set["weight"] = weight;
        doc.touch();
      }
    } else {
      std::string param = set["weight"].get<std::string>();
      if (pickName("Weight param##layer", param, floatParams())) {
        set["weight"] = param;
        doc.touch();
      }
    }
    drawMask(set);
    std::string defaultState = doc.defaultOf(view.layer);
    std::string error;
    if (pickName("Default state##layer", defaultState, stateNamesOf(doc.statesOf(view.layer))))
      report(doc.setDefault(view.layer, defaultState, error), error);
    ImGui::Separator();
    if (ImGui::SmallButton("Delete layer##layer") && report(doc.deleteLayer(view.layer, error), error)) {
      view.layer = AnimationGraph::kBaseLayer;
      view.framed = false;
    }
  }

  // The mask: none is the whole skeleton; otherwise the nodes, each with a weight
  void drawMask(json &set) {
    bool masked = set.contains("mask");
    if (ImGui::Checkbox("Mask (only some bones)##layer", &masked)) {
      if (masked)
        set["mask"] = json::object();
      else
        set.erase("mask");
      doc.touch();
    }
    if (masked) {
      std::vector<std::pair<std::string, float>> entries;
      const json &mask = set["mask"];
      if (mask.is_object())
        for (auto it = mask.begin(); it != mask.end(); ++it)
          entries.emplace_back(it.key(), it.value().is_number() ? it.value().get<float>() : 1.0f);
      else if (mask.is_array())
        for (const json &node : mask)
          if (node.is_string())
            entries.emplace_back(node.get<std::string>(), 1.0f);
      bool changed = false;
      int remove = -1;
      for (size_t i = 0; i < entries.size(); ++i) {
        ImGui::PushID(static_cast<int>(i) + 3000);
        ImGui::SetNextItemWidth(-60.0f * scale);
        if (bones.empty() ? ImGui::InputText("##bone", &entries[i].first) : pickName("##bone", entries[i].first, bones))
          changed = true;
        ImGui::SetNextItemWidth(-30.0f * scale);
        if (ImGui::DragFloat("w##bone", &entries[i].second, 0.01f, 0.0f, 1.0f))
          changed = true;
        ImGui::SameLine();
        if (ImGui::SmallButton("x##bone"))
          remove = static_cast<int>(i);
        ImGui::PopID();
      }
      if (remove >= 0) {
        entries.erase(entries.begin() + remove);
        changed = true;
      }
      if (ImGui::SmallButton("+ Bone")) {
        entries.emplace_back(bones.empty() ? std::string("root") : bones.front(), 1.0f);
        changed = true;
      }
      if (changed) {
        json next = json::object();
        for (const auto &[node, weight] : entries)
          if (!node.empty())
            next[node] = weight;
        set["mask"] = next;
        doc.touch();
      }
    }
  }

  // The names of a layer's states, in file order
  static std::vector<std::string> stateNamesOf(const json &states) {
    std::vector<std::string> names;
    for (const json &state : states)
      names.push_back(state.value("name", std::string()));
    return names;
  }
};
} // namespace

void drawAnimatorParams(AnimatorFrame &frame, ImVec2 size) { AnimatorParams(frame).draw(size); }

void drawAnimatorInspector(AnimatorFrame &frame, ImVec2 size) { AnimatorInspector(frame).draw(size); }
