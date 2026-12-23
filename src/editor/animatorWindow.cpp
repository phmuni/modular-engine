// The editor's Animator window (View > Animator): a state machine file drawn as a node graph, one canvas per layer,
// with the parameters on the left and the selection's fields on the right. Every change goes to the document in place
// (editor/animatorDocument.h). A frame that changed the document is one undo step of kind "animator" (a drag or a text
// field is one step, closed when it is released). A change to what the machine runs reaches the running machines at
// once (AnimationSystem::replaceGraph) when the file is valid; node moves never do.

#include "editor/editorUISystem.h"

#include "components/animationStateMachine.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <imgui/imgui_stdlib.h>
#include <map>
#include <utility>

using json = nlohmann::ordered_json;

namespace {
constexpr const char *kTitle = "Animator";
constexpr float kNodeMinWidth = 170.0f, kNodeMinHeight = 56.0f; // at zoom 1
constexpr float kNodePad = 8.0f;                                // inside a node, at zoom 1
constexpr float kClickSlop = 4.0f;                              // pixels a button may move before it is a drag
constexpr const char *kAnyState = "any";
constexpr float kTimelineHeight = 120.0f; // the strip under the canvas, at zoom 1 (its scale too)
const json kNoObject = json::object();
const json kNoArray = json::array();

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

std::string typeOf(const json &spec) {
  return spec.is_string() ? spec.get<std::string>() : spec.value("type", std::string("float"));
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

// Where a point of the world is on the screen (the canvas origin, the pan and the zoom)
ImVec2 toScreen(ImVec2 origin, const AnimatorView &view, float x, float y) {
  return ImVec2(origin.x + view.panX + x * view.zoom, origin.y + view.panY + y * view.zoom);
}

// Where a segment leaves a box centred on `center` (half-size `half`), going towards `towards`
ImVec2 boxEdge(ImVec2 center, ImVec2 half, ImVec2 towards) {
  const float dx = towards.x - center.x, dy = towards.y - center.y;
  float t = 1.0f;
  if (std::fabs(dx) > 0.001f)
    t = std::min(t, half.x / std::fabs(dx));
  if (std::fabs(dy) > 0.001f)
    t = std::min(t, half.y / std::fabs(dy));
  return ImVec2(center.x + dx * t, center.y + dy * t);
}

// Distance from a point to a segment, in pixels
float segmentDistance(ImVec2 p, ImVec2 a, ImVec2 b) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len = dx * dx + dy * dy;
  float t = len > 0.0f ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len : 0.0f;
  t = std::clamp(t, 0.0f, 1.0f);
  const float x = a.x + dx * t - p.x, y = a.y + dy * t - p.y;
  return std::sqrt(x * x + y * y);
}

// The size of a node at zoom 1: as wide as its longest line (at least the minimum), as tall as its lines
ImVec2 nodeSize(const std::string &title, const std::string &sub, const std::string &badges) {
  ImFont *font = ImGui::GetFont();
  const float size = ImGui::GetFontSize();
  float width = 0.0f;
  for (const std::string *line : {&title, &sub, &badges})
    if (!line->empty())
      width = std::max(width, font->CalcTextSizeA(size, FLT_MAX, 0.0f, line->c_str()).x);
  const float lines = badges.empty() ? 2.0f : 3.0f;
  return ImVec2(std::max(kNodeMinWidth, width + 2.0f * kNodePad),
                std::max(kNodeMinHeight, 2.0f * kNodePad + lines * size * 1.25f));
}

// The first name "<stem> N" not used by a state of the layer
std::string freeName(AnimatorDocument &doc, const std::string &layer, const char *stem) {
  for (int n = 1;; ++n) {
    std::string name = std::string(stem) + " " + std::to_string(n);
    if (!doc.state(layer, name))
      return name;
  }
}

// The first name "param N" that the file's parameters do not use
std::string freeParamName(const json &params) {
  for (int n = 1;; ++n) {
    std::string name = "param " + std::to_string(n);
    if (!params.contains(name))
      return name;
  }
}

// The parameter names of the file that are floats (blends and layer weights read these)
std::vector<std::string> floatParams(const json &params) {
  std::vector<std::string> names;
  for (auto it = params.begin(); it != params.end(); ++it)
    if (typeOf(it.value()) == "float")
      names.push_back(it.key());
  return names;
}

// The names of a layer's states, in file order
std::vector<std::string> stateNamesOf(const json &states) {
  std::vector<std::string> names;
  for (const json &state : states)
    names.push_back(state.value("name", std::string()));
  return names;
}

// The clip a state plays (its clip, or the first clip of its blend), for the duration of its progress
std::string clipOf(const json &state) {
  if (state.contains("blend") && state["blend"].value("clips", kNoArray).is_array() && !state["blend"]["clips"].empty())
    return state["blend"]["clips"][0].value("clip", std::string());
  return state.value("clip", std::string());
}
} // namespace

// Opens a file in the window (asking first about unsaved edits of the one shown)
void EditorUISystem::openAnimator(const std::string &asset, Entity preview) {
  if (m_animator.isOpen() && m_animator.dirty() && m_animator.asset() != asset) {
    m_animatorAsk = AnimatorAsk::Open;
    m_animatorNext = asset;
    m_animatorNextPreview = preview;
    m_showAnimator = true;
    m_animatorFocus = 4; // the question is asked in front of the window
    return;
  }
  if (m_animator.isOpen() && m_animator.asset() != asset)
    m_assetHistory.removeKind("animator"); // the steps are of the file that was open
  std::string error;
  if (!m_animator.open(EngineConfig::resolveAsset(asset), asset, error)) {
    m_animatorError = error;
    return;
  }
  m_animatorError.clear();
  m_animatorView = AnimatorView();
  if (preview >= 0)
    m_animatorView.preview = preview;
  m_showAnimator = true;
  m_animatorFocus = 4;
  m_animatorLiveRevision = static_cast<int>(m_animator.graphRevision());
  m_animatorInvalidRevision = -1;
  m_animatorSnapRevision = -1;
}

void EditorUISystem::toggleAnimator() {
  if (m_showAnimator)
    requestAnimatorClose();
  else
    m_showAnimator = true;
}

void EditorUISystem::requestAnimatorClose() {
  if (m_animator.isOpen() && m_animator.dirty()) {
    m_animatorAsk = AnimatorAsk::Close;
    return;
  }
  m_showAnimator = false;
  m_animator.close();
  m_assetHistory.removeKind("animator");
}

// The running machines take each edit that changes what they run (a node move never does), once the file is valid
void EditorUISystem::syncAnimatorGraph(Engine &engine) {
  if (!m_animator.isOpen() || static_cast<int>(m_animator.graphRevision()) == m_animatorLiveRevision)
    return;
  m_animatorLiveRevision = static_cast<int>(m_animator.graphRevision());
  if (m_animator.validate().empty())
    engine.getSystemManager().getSystem<AnimationSystem>().replaceGraph(
        m_animator.asset(), nlohmann::json::parse(m_animator.document().dump()));
}

// The question the window asks: unsaved edits when another file opens or the window closes, and an invalid save. Drawn
// also when the window is collapsed or its tab hidden: the question is about the file, not the window.
void EditorUISystem::renderAnimatorDialogs(Engine &engine) {
  if (m_animatorAsk == AnimatorAsk::None)
    return;
  AnimatorDocument &doc = m_animator;
  const AnimatorAsk ask = m_animatorAsk;
  const bool invalidAsk = ask == AnimatorAsk::Invalid;
  const char *title = invalidAsk ? "Animator: invalid file" : "Animator: unsaved changes";
  const std::string next = m_animatorNext;
  const Entity nextPreview = m_animatorNextPreview;
  if (!ImGui::IsPopupOpen(title))
    ImGui::OpenPopup(title);
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  bool close = false, leave = false, discard = false;
  if (invalidAsk) {
    ImGui::TextWrapped("The file does not load: %s", m_animatorInvalid.c_str());
    ImGui::TextWrapped(
        "Saved as it is, the running game keeps the last version that loaded (the error goes to the log).");
    if (ImGui::Button("Save anyway")) {
      std::string error;
      if (doc.save(error))
        close = true;
      else
        m_animatorError = error;
    }
  } else {
    ImGui::Text("%s has changes that are not saved.", doc.asset().c_str());
    if (ImGui::Button("Save")) {
      std::string error;
      if (doc.save(error))
        leave = true;
      else
        m_animatorError = error;
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
      leave = true;
      discard = true;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    close = true;
  if (leave) {
    if (discard) {
      std::string error;
      doc.revert(error);
      engine.getSystemManager().getSystem<AnimationSystem>().forgetGraph(doc.asset());
      m_assetHistory.removeKind("animator");
    }
    m_animatorAsk = AnimatorAsk::None;
    ImGui::CloseCurrentPopup();
    if (ask == AnimatorAsk::Open) {
      openAnimator(next, nextPreview);
    } else {
      m_showAnimator = false;
      doc.close();
      m_assetHistory.removeKind("animator");
    }
  } else if (close) {
    m_animatorAsk = AnimatorAsk::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void EditorUISystem::renderAnimatorWindow(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  AnimatorView &view = m_animatorView;
  // Opened from a menu, a button or a double click: it comes to the front of the tab it sits in
  if (!m_animatorWasOpen)
    m_animatorFocus = 4;
  const bool justOpened = m_animatorFocus > 0;
  if (justOpened)
    --m_animatorFocus;
  m_animatorWasOpen = true;
  bool open = true;
  if (!ImGui::Begin(kTitle, &open)) {
    ImGui::End();
    if (justOpened)
      ImGui::SetWindowFocus(kTitle);
    if (!open)
      requestAnimatorClose();
    m_animatorKeys = false;
    renderAnimatorDialogs(engine); // drawn even when the tab is hidden, so an Open in Animator is never dead
    return;
  }
  if (!open)
    requestAnimatorClose();
  if (!m_animator.isOpen()) {
    ImGui::TextWrapped(
        "No file open. Open one from Properties (Animation State Machine > Open in Animator) or double-click "
        "it in Assets.");
    renderAnimatorDialogs(engine);
    ImGui::End();
    return;
  }

  AnimatorDocument &doc = m_animator;
  AnimationSystem &animation = systemManager.getSystem<AnimationSystem>();
  // The undo step of this frame starts from the document as it was when the last change was seen. The copy is taken
  // only when the document changed since the last copy (not every frame), and never while an edit is still held.
  if (!m_assetHistory.editing() && m_animatorSnapRevision != static_cast<int>(doc.revision())) {
    m_animatorBefore = doc.document();
    m_animatorBeforeDirty = doc.dirty();
    m_animatorSnapRevision = static_cast<int>(doc.revision());
  }
  // What is wrong with the file is looked for again only when the graph changed (positions never change it)
  if (m_animatorInvalidRevision != static_cast<int>(doc.graphRevision())) {
    m_animatorInvalid = doc.validate();
    m_animatorInvalidRevision = static_cast<int>(doc.graphRevision());
  }

  // The machine the canvas follows: the preview entity while it has one (Open in Animator keeps it)
  AnimationStateMachine *machine =
      view.preview >= 0 ? componentManager.tryGet<AnimationStateMachine>(view.preview) : nullptr;
  if (!machine)
    view.preview = -1;
  const std::vector<std::string> clips =
      view.preview >= 0 ? engine.getAnimationClips(view.preview) : std::vector<std::string>();
  const std::vector<std::string> bones =
      view.preview >= 0 ? engine.getAnimationBones(view.preview) : std::vector<std::string>();
  const json &params = doc.document().contains("params") ? doc.document()["params"] : kNoObject;
  auto report = [this](bool ok, const std::string &error) {
    m_animatorError = ok ? std::string() : error;
    return ok;
  };
  const float scale = ImGui::GetFontSize() / 13.0f; // the UI scale: sizes in the design's pixels times this

  // Toolbar: the file, Save and Revert, the layers, and what is wrong with the file
  ImGui::Text("%s%s", doc.asset().c_str(), doc.dirty() ? " *" : "");
  ImGui::SameLine();
  if (ImGui::SmallButton("Save")) {
    if (m_animatorInvalid.empty()) {
      std::string error;
      if (!doc.save(error))
        m_animatorError = error;
      else
        m_animatorError.clear();
    } else {
      m_animatorAsk = AnimatorAsk::Invalid;
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Revert") && doc.dirty()) {
    std::string error;
    if (doc.revert(error)) {
      animation.forgetGraph(doc.asset());
      m_assetHistory.removeKind("animator");
      m_animatorError.clear();
    } else {
      m_animatorError = error;
    }
  }
  ImGui::SameLine();
  ImGui::TextDisabled("|");
  for (const std::string &name : doc.layerNames()) {
    ImGui::SameLine();
    if (ImGui::RadioButton(name.c_str(), view.layer == name) && view.layer != name) {
      view.layer = name;
      view.framed = false;
      view.selection = AnimatorView::Selection::None;
      view.linkFrom.clear();
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("+ Layer")) {
    const std::string name = "layer " + std::to_string(doc.layerNames().size());
    std::string error;
    if (report(doc.addLayer(name, error), error)) {
      view.layer = name;
      view.framed = false;
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Frame all"))
    view.framed = false;
  ImGui::SameLine();
  if (ImGui::SmallButton(view.timelineOpen ? "Hide timeline" : "Timeline"))
    view.timelineOpen = !view.timelineOpen;
  if (!m_animatorError.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_animatorError.c_str());
  else if (!m_animatorInvalid.empty())
    ImGui::TextWrapped("The file does not load: %s", m_animatorInvalid.c_str());
  if (!doc.layer(view.layer))
    view.layer = AnimationGraph::kBaseLayer;
  const std::string layer = view.layer;

  // The three columns: the sidebars take a fifth of the width each (between their minimum and maximum), the canvas the
  // rest
  const float available = ImGui::GetContentRegionAvail().x;
  // Each sidebar can be dragged wider or narrower by the splitter beside it (kept while the editor runs)
  const float splitter = 6.0f * scale;
  const float automatic = std::clamp(available * 0.2f, 170.0f * scale, 280.0f * scale);
  const float most = std::max(120.0f * scale, available * 0.4f);
  const float leftWidth = std::clamp(view.leftWidth > 0.0f ? view.leftWidth : automatic, 120.0f * scale, most);
  const float rightWidth = std::clamp(view.rightWidth > 0.0f ? view.rightWidth : automatic, 120.0f * scale, most);
  const float canvasWidth = std::max(200.0f * scale, available - leftWidth - rightWidth - 2.0f * splitter);
  // The timeline takes the bottom strip of the full width when it is shown (its spacing included); in a short panel it
  // gives up height so the canvas keeps at least about half of it
  const float timelineHeight =
      std::min(kTimelineHeight * scale, std::max(60.0f * scale, ImGui::GetContentRegionAvail().y * 0.45f));
  const float timelineSpace = view.timelineOpen ? timelineHeight + ImGui::GetStyle().ItemSpacing.y : 0.0f;
  // A splitter: a thin handle the height of the columns; dragging it moves `width` (sign: which way widens it)
  auto splitterHandle = [&](const char *id, float &width, float current, float sign) {
    ImGui::SameLine(0.0f, 0.0f);
    const float height = std::max(1.0f, ImGui::GetContentRegionAvail().y - timelineSpace);
    ImGui::InvisibleButton(id, ImVec2(splitter, height));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive())
      width = std::clamp(current + sign * ImGui::GetIO().MouseDelta.x, 120.0f * scale, most);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      width = 0.0f; // back to the default
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2((min.x + max.x) * 0.5f, min.y + 4.0f * scale), ImVec2((min.x + max.x) * 0.5f, max.y - 4.0f * scale),
        ImGui::IsItemActive() || ImGui::IsItemHovered() ? IM_COL32(120, 160, 220, 255) : IM_COL32(70, 72, 80, 255));
    ImGui::SameLine(0.0f, 0.0f);
  };

  // Left: the parameters, with the selected one's fields and its live value
  ImGui::BeginChild("animator-params", ImVec2(leftWidth, -timelineSpace), true);
  ImGui::TextUnformatted("Parameters");
  if (ImGui::SmallButton("+ Parameter"))
    ImGui::OpenPopup("animator-add-param");
  if (ImGui::BeginPopup("animator-add-param")) {
    for (const char *type : {"float", "bool", "trigger"})
      if (ImGui::MenuItem(type)) {
        std::string error;
        const std::string name = freeParamName(params);
        if (report(doc.addParam(name, type, error), error)) {
          view.selection = AnimatorView::Selection::Param;
          view.name = name;
        }
      }
    ImGui::EndPopup();
  }
  for (auto it = params.begin(); it != params.end(); ++it) {
    const std::string name = it.key();
    const std::string label = name + "  (" + typeOf(it.value()) + ")";
    if (ImGui::Selectable(label.c_str(), view.selection == AnimatorView::Selection::Param && view.name == name)) {
      view.selection = AnimatorView::Selection::Param;
      view.name = name;
    }
  }
  if (view.selection == AnimatorView::Selection::Param) {
    json *spec = doc.param(view.name);
    if (!spec) {
      view.selection = AnimatorView::Selection::None;
    } else {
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
        if (pickName("Source##param", source, {"none", "speed", "verticalSpeed", "grounded"})) {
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
  }
  ImGui::EndChild();
  splitterHandle("##animator-split-left", view.leftWidth, leftWidth, 1.0f);

  // Middle: the canvas of the layer
  ImGui::BeginChild("animator-canvas", ImVec2(canvasWidth, -timelineSpace), true,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size = ImGui::GetContentRegionAvail();
  ImGui::InvisibleButton("canvas-area", size,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  const bool hovered = ImGui::IsItemHovered();
  const bool windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  m_animatorKeys = hovered || windowFocused; // the editor's own shortcuts (Delete, Ctrl+C...) leave these keys alone
  const ImGuiIO &io = ImGui::GetIO();
  ImDrawList *draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
  draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 30, 34, 255));

  // The nodes of the layer at zoom 1 (their size follows their text): the states from the file and the fixed Any State
  struct Node {
    std::string name;
    ImVec2 at, size;
    std::string title, sub, badges;
    const json *state = nullptr;
  };
  std::vector<Node> nodes;
  std::map<std::string, ImVec2> positionOf;
  const json *set = doc.layer(layer);
  const json &states = set && set->contains("states") && (*set)["states"].is_array() ? (*set)["states"] : kNoArray;
  const json &transitions =
      set && set->contains("transitions") && (*set)["transitions"].is_array() ? (*set)["transitions"] : kNoArray;
  for (const json &state : states) {
    Node node;
    node.name = state.value("name", std::string());
    node.state = &state;
    const bool blend = state.contains("blend");
    const bool empty = !state.contains("clip") && !blend;
    node.title = node.name;
    node.sub = empty   ? std::string("(empty)")
               : blend ? "blend: " + state["blend"].value("param", std::string()) + " (" +
                             std::to_string(state["blend"].value("clips", kNoArray).size()) + " clips)"
                       : state.value("clip", std::string());
    if (node.name == doc.defaultOf(layer))
      node.sub = "default: " + node.sub;
    if (state.value("loop", true) == false)
      node.badges += " [no loop]";
    if (state.contains("rootMotion"))
      node.badges += " [root]";
    if (state.contains("footIK") && state.value("footIK", true) == false)
      node.badges += " [no IK]";
    if (state.contains("events") && state["events"].is_array() && !state["events"].empty())
      node.badges += " [" + std::to_string(state["events"].size()) + " ev]";
    node.size = nodeSize(node.title, node.sub, node.badges);
    float x = 0.0f, y = 0.0f;
    doc.position(layer, node.name, x, y);
    node.at = ImVec2(x, y);
    positionOf[node.name] = node.at;
    nodes.push_back(node);
  }
  const ImVec2 anyAt(-kNodeMinWidth - 90.0f, 0.0f), anySize(kNodeMinWidth, kNodeMinHeight);
  positionOf[kAnyState] = anyAt;

  // Frame all: the nodes fit in the canvas (on the first draw of a layer, and when asked)
  const bool framePressed = hovered && ImGui::IsKeyPressed(ImGuiKey_F, false) && !io.WantTextInput;
  if (!view.framed || framePressed) {
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    bool first = true;
    for (const Node &node : nodes) {
      minX = first ? node.at.x : std::min(minX, node.at.x);
      minY = first ? node.at.y : std::min(minY, node.at.y);
      maxX = first ? node.at.x + node.size.x : std::max(maxX, node.at.x + node.size.x);
      maxY = first ? node.at.y + node.size.y : std::max(maxY, node.at.y + node.size.y);
      first = false;
    }
    if (!first) {
      const float width = std::max(1.0f, maxX - minX + 80.0f), height = std::max(1.0f, maxY - minY + 80.0f);
      view.zoom = std::clamp(std::min(size.x / width, size.y / height), 0.3f, 2.0f);
      view.panX = size.x * 0.5f - (minX + maxX) * 0.5f * view.zoom;
      view.panY = size.y * 0.5f - (minY + maxY) * 0.5f * view.zoom;
    }
    view.framed = true;
  }

  // Zoom toward the mouse, pan with the middle button, Alt + left, or a right-drag that starts on empty canvas
  if (hovered && io.MouseWheel != 0.0f) {
    const ImVec2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y);
    const float wx = (mouse.x - view.panX) / view.zoom, wy = (mouse.y - view.panY) / view.zoom;
    view.zoom = std::clamp(view.zoom * std::pow(1.1f, io.MouseWheel), 0.3f, 2.0f);
    view.panX = mouse.x - wx * view.zoom;
    view.panY = mouse.y - wy * view.zoom;
  }
  // The node under a screen point (the last drawn is on top)
  auto nodeAt = [&](ImVec2 mouse) -> std::string {
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
      const ImVec2 min = toScreen(origin, view, it->at.x, it->at.y);
      const ImVec2 max(min.x + it->size.x * view.zoom, min.y + it->size.y * view.zoom);
      if (mouse.x >= min.x && mouse.x <= max.x && mouse.y >= min.y && mouse.y <= max.y)
        return it->name;
    }
    return std::string();
  };
  auto sizeOf = [&](const std::string &name) {
    for (const Node &node : nodes)
      if (node.name == name)
        return node.size;
    return anySize;
  };
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    view.panning = nodeAt(io.MousePos).empty();
  view.moved = ImGui::IsMouseDragging(ImGuiMouseButton_Right, kClickSlop) ||
               ImGui::IsMouseDragging(ImGuiMouseButton_Left, kClickSlop);
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Right))
    view.panning = false;
  const bool panDrag = ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
                       (view.panning && ImGui::IsMouseDown(ImGuiMouseButton_Right)) ||
                       (io.KeyAlt && hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left));
  if (panDrag && (hovered || view.panning)) {
    view.panX += io.MouseDelta.x;
    view.panY += io.MouseDelta.y;
  }

  // Edges: the transitions of a pair are one arrow (a count when there are several); a two-way pair is drawn apart
  struct Edge {
    std::string from, to;
    std::vector<int> indices;
  };
  std::vector<Edge> edges;
  for (int i = 0; i < static_cast<int>(transitions.size()); ++i) {
    const std::string from = transitions[i].value("from", std::string(kAnyState));
    const std::string to = transitions[i].value("to", std::string());
    auto found = std::find_if(edges.begin(), edges.end(), [&](const Edge &e) { return e.from == from && e.to == to; });
    if (found == edges.end())
      edges.push_back({from, to, {i}});
    else
      found->indices.push_back(i);
  }
  auto twoWay = [&](const Edge &e) {
    return std::any_of(edges.begin(), edges.end(), [&](const Edge &o) { return o.from == e.to && o.to == e.from; });
  };
  // The centre of a node on the screen, and its half-size there
  auto centerOf = [&](const std::string &name) {
    const ImVec2 at = positionOf.count(name) ? positionOf[name] : ImVec2(0.0f, 0.0f);
    const ImVec2 half = sizeOf(name);
    return ImVec2(origin.x + view.panX + (at.x + half.x * 0.5f) * view.zoom,
                  origin.y + view.panY + (at.y + half.y * 0.5f) * view.zoom);
  };
  auto halfOf = [&](const std::string &name) {
    const ImVec2 half = sizeOf(name);
    return ImVec2(half.x * 0.5f * view.zoom, half.y * 0.5f * view.zoom);
  };
  struct Drawn {
    const Edge *edge;
    ImVec2 a, b;
  };
  std::vector<Drawn> drawn;
  for (const Edge &edge : edges) {
    ImVec2 a = centerOf(edge.from), b = centerOf(edge.to);
    if (edge.from == edge.to) {
      // A transition back to its own state: a small loop above it
      const ImVec2 top(a.x, a.y - halfOf(edge.from).y);
      draw->AddCircle(ImVec2(top.x, top.y - 10.0f * view.zoom), 10.0f * view.zoom, IM_COL32(170, 180, 190, 255), 16,
                      1.5f);
      drawn.push_back({&edge, top, top});
      continue;
    }
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    if (twoWay(edge)) {
      const float offset = (edge.from < edge.to ? 9.0f : -9.0f) * view.zoom;
      a.x += -dy / length * offset;
      a.y += dx / length * offset;
      b.x += -dy / length * offset;
      b.y += dx / length * offset;
    }
    drawn.push_back({&edge, boxEdge(a, halfOf(edge.from), b), boxEdge(b, halfOf(edge.to), a)});
  }
  auto edgeSelected = [&](const Edge &edge) {
    return view.selection == AnimatorView::Selection::Transition &&
           std::find(edge.indices.begin(), edge.indices.end(), view.transition) != edge.indices.end();
  };
  for (const Drawn &d : drawn) {
    const bool selected = edgeSelected(*d.edge);
    const ImU32 color = selected ? IM_COL32(255, 200, 80, 255) : IM_COL32(150, 160, 175, 255);
    if (d.edge->from == d.edge->to) {
      if (d.edge->indices.size() > 1)
        draw->AddText(ImVec2(d.a.x + 12.0f, d.a.y - 34.0f * view.zoom), color,
                      ("x" + std::to_string(d.edge->indices.size())).c_str());
      continue;
    }
    draw->AddLine(d.a, d.b, color, selected ? 2.5f : 1.5f);
    const float dx = d.b.x - d.a.x, dy = d.b.y - d.a.y;
    const float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const ImVec2 dir(dx / length, dy / length), side(-dir.y, dir.x);
    const float head = 10.0f * view.zoom;
    draw->AddTriangleFilled(
        d.b, ImVec2(d.b.x - dir.x * head + side.x * head * 0.5f, d.b.y - dir.y * head + side.y * head * 0.5f),
        ImVec2(d.b.x - dir.x * head - side.x * head * 0.5f, d.b.y - dir.y * head - side.y * head * 0.5f), color);
    if (d.edge->indices.size() > 1)
      draw->AddText(ImVec2((d.a.x + d.b.x) * 0.5f, (d.a.y + d.b.y) * 0.5f), color,
                    ("x" + std::to_string(d.edge->indices.size())).c_str());
  }

  // The live state of the preview's machine, per layer: the state it is in, how far through its clip, and its clip's
  // length
  struct Live {
    std::string state;
    float time = 0.0f;
  } live;
  if (machine) {
    if (layer == AnimationGraph::kBaseLayer) {
      live.state = machine->state;
      live.time = machine->stateTime;
    } else {
      for (const AnimationStateMachine::LayerState &runtime : machine->layers)
        if (runtime.name == layer) {
          live.state = runtime.state;
          live.time = runtime.stateTime;
        }
    }
  }
  const std::string defaultName = doc.defaultOf(layer);

  // The nodes, the text in them at the canvas zoom, and the live state's progress bar
  ImFont *font = ImGui::GetFont();
  for (const Node &node : nodes) {
    const ImVec2 min = toScreen(origin, view, node.at.x, node.at.y);
    const ImVec2 max(min.x + node.size.x * view.zoom, min.y + node.size.y * view.zoom);
    const bool blend = node.state->contains("blend");
    const bool empty = !node.state->contains("clip") && !blend;
    const ImU32 fill = blend   ? IM_COL32(52, 72, 104, 255)
                       : empty ? IM_COL32(60, 60, 64, 255)
                               : IM_COL32(48, 64, 80, 255);
    draw->AddRectFilled(min, max, fill, 6.0f * view.zoom);
    if (node.name == live.state)
      draw->AddRect(ImVec2(min.x - 3.0f * view.zoom, min.y - 3.0f * view.zoom),
                    ImVec2(max.x + 3.0f * view.zoom, max.y + 3.0f * view.zoom), IM_COL32(90, 230, 120, 255),
                    8.0f * view.zoom, 0, 3.0f);
    const bool selected = view.selection == AnimatorView::Selection::State && view.name == node.name;
    draw->AddRect(min, max,
                  selected                   ? IM_COL32(255, 255, 255, 255)
                  : node.name == defaultName ? IM_COL32(230, 190, 70, 255)
                                             : IM_COL32(110, 120, 135, 255),
                  6.0f * view.zoom, 0, selected || node.name == defaultName ? 2.0f : 1.0f);
    const float fontSize = ImGui::GetFontSize() * view.zoom;
    const float lineHeight = fontSize * 1.25f;
    const ImVec2 textAt(min.x + kNodePad * view.zoom, min.y + kNodePad * view.zoom);
    draw->PushClipRect(min, max, true); // a long name is cut at the box, never drawn over the next node
    draw->AddText(font, fontSize, textAt, IM_COL32(240, 240, 240, 255), node.title.c_str());
    draw->AddText(font, fontSize, ImVec2(textAt.x, textAt.y + lineHeight), IM_COL32(190, 200, 210, 255),
                  node.sub.c_str());
    if (!node.badges.empty())
      draw->AddText(font, fontSize, ImVec2(textAt.x, textAt.y + 2.0f * lineHeight), IM_COL32(230, 180, 110, 255),
                    node.badges.c_str());
    draw->PopClipRect();
    // The live state: how far through its clip (looping clips wrap, others stop at the end)
    if (node.name == live.state && machine) {
      float duration = 0.0f;
      if (!empty)
        duration = animation.clipDuration(view.preview, clipOf(*node.state));
      if (duration > 0.0f) {
        const bool loop = node.state->value("loop", true);
        const float share = loop ? std::fmod(live.time, duration) / duration : std::min(1.0f, live.time / duration);
        const float barTop = max.y - 6.0f * view.zoom, barLeft = min.x + kNodePad * view.zoom;
        const float barRight = max.x - kNodePad * view.zoom;
        draw->AddRectFilled(ImVec2(barLeft, barTop), ImVec2(barRight, barTop + 3.0f * view.zoom),
                            IM_COL32(70, 80, 90, 255));
        draw->AddRectFilled(ImVec2(barLeft, barTop),
                            ImVec2(barLeft + (barRight - barLeft) * share, barTop + 3.0f * view.zoom),
                            IM_COL32(90, 230, 120, 255));
      }
    }
  }
  {
    const ImVec2 min = toScreen(origin, view, anyAt.x, anyAt.y);
    const ImVec2 max(min.x + anySize.x * view.zoom, min.y + anySize.y * view.zoom);
    draw->AddRect(min, max, IM_COL32(120, 120, 130, 255), 6.0f * view.zoom, 0, 1.0f);
    draw->AddText(font, ImGui::GetFontSize() * view.zoom,
                  ImVec2(min.x + kNodePad * view.zoom, min.y + kNodePad * view.zoom), IM_COL32(160, 160, 170, 255),
                  "Any State");
  }
  // A transition being drawn: from its state to the mouse (Shift+drag), or waiting for a target (Make transition)
  if (!view.linkFrom.empty()) {
    if (view.linkDragging)
      draw->AddLine(centerOf(view.linkFrom), io.MousePos, IM_COL32(255, 220, 120, 255), 1.5f);
    else
      draw->AddText(font, ImGui::GetFontSize(), ImVec2(origin.x + 8.0f, origin.y + size.y - 22.0f * scale),
                    IM_COL32(255, 220, 120, 255), "Click the target state to make the transition (Esc cancels)");
  }

  // Clicks: a node selects and starts a drag; Shift+drag from a node starts a transition; an edge selects its
  // transitions
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
    const std::string hit = nodeAt(io.MousePos);
    if (!view.linkFrom.empty() && !view.linkDragging) {
      if (!hit.empty() && hit != kAnyState) {
        std::string error;
        report(doc.addTransition(layer, view.linkFrom, hit, error), error);
      }
      view.linkFrom.clear();
    } else if (!hit.empty()) {
      if (hit != kAnyState) {
        if (io.KeyShift) {
          view.linkFrom = hit;
          view.linkDragging = true;
        } else {
          view.selection = AnimatorView::Selection::State;
          view.name = hit;
          view.dragging = hit;
        }
      }
    } else {
      Drawn best{nullptr, {}, {}};
      float bestDistance = 7.0f;
      for (const Drawn &d : drawn) {
        if (d.edge->from == d.edge->to)
          continue;
        const float distance = segmentDistance(io.MousePos, d.a, d.b);
        if (distance < bestDistance) {
          bestDistance = distance;
          best = d;
        }
      }
      if (best.edge) {
        view.selection = AnimatorView::Selection::Transition;
        view.transition = best.edge->indices.front();
      } else {
        view.selection = AnimatorView::Selection::None;
      }
    }
  }
  // A Shift+drag ends over a node: that node is the target (over empty canvas, nothing is made)
  if (view.linkDragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    const std::string target = nodeAt(io.MousePos);
    if (!target.empty() && target != kAnyState && target != view.linkFrom) {
      std::string error;
      report(doc.addTransition(layer, view.linkFrom, target, error), error);
    }
    view.linkFrom.clear();
    view.linkDragging = false;
  }
  if (!view.dragging.empty()) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
      float x = 0.0f, y = 0.0f;
      doc.position(layer, view.dragging, x, y);
      doc.setPosition(layer, view.dragging, x + io.MouseDelta.x / view.zoom, y + io.MouseDelta.y / view.zoom);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
      view.dragging.clear();
  }
  if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !view.moved) {
    view.menuState = nodeAt(io.MousePos);
    view.menuX = (io.MousePos.x - origin.x - view.panX) / view.zoom;
    view.menuY = (io.MousePos.y - origin.y - view.panY) / view.zoom;
    ImGui::OpenPopup(view.menuState.empty() ? "animator-canvas-menu" : "animator-node-menu");
  }
  if (ImGui::BeginPopup("animator-node-menu")) {
    const std::string name = view.menuState;
    std::string error;
    if (ImGui::MenuItem("Set default"))
      report(doc.setDefault(layer, name, error), error);
    if (ImGui::MenuItem("Make transition"))
      view.linkFrom = name;
    if (ImGui::MenuItem("Rename")) {
      view.selection = AnimatorView::Selection::State;
      view.name = name;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Delete") && report(doc.deleteState(layer, name, error), error) &&
        view.selection == AnimatorView::Selection::State && view.name == name)
      view.selection = AnimatorView::Selection::None;
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("animator-canvas-menu")) {
    const float x = view.menuX, y = view.menuY;
    std::string error;
    if (ImGui::MenuItem("New state")) {
      const std::string name = freeName(doc, layer, "state");
      const std::string clip = clips.empty() ? std::string() : clips.front();
      if (report(doc.addState(layer, name, clip, x, y, error), error)) {
        view.selection = AnimatorView::Selection::State;
        view.name = name;
      }
    }
    if (ImGui::MenuItem("New blend state")) {
      const std::vector<std::string> floats = floatParams(params);
      const std::string name = freeName(doc, layer, "blend");
      if (report(doc.addBlendState(layer, name, floats.empty() ? std::string() : floats.front(), x, y, error), error)) {
        view.selection = AnimatorView::Selection::State;
        view.name = name;
      }
    }
    if (ImGui::MenuItem("Frame all"))
      view.framed = false;
    ImGui::EndPopup();
  }
  // With an event selected, Delete belongs to the timeline (below), not to the state
  if (view.selection != AnimatorView::Selection::None && view.event < 0 && (hovered || windowFocused) &&
      ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !io.WantTextInput) {
    std::string error;
    if (view.selection == AnimatorView::Selection::State) {
      if (report(doc.deleteState(layer, view.name, error), error))
        view.selection = AnimatorView::Selection::None;
    } else if (view.selection == AnimatorView::Selection::Transition) {
      if (report(doc.deleteTransition(layer, view.transition), "no such transition"))
        view.selection = AnimatorView::Selection::None;
    }
  }
  if ((hovered || windowFocused) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    view.linkFrom.clear();
    view.linkDragging = false;
  }
  draw->PopClipRect();
  ImGui::EndChild();
  splitterHandle("##animator-split-right", view.rightWidth, rightWidth, -1.0f);

  // Right: the selection's fields
  ImGui::BeginChild("animator-inspector", ImVec2(rightWidth, -timelineSpace), true);
  if (view.selection == AnimatorView::Selection::State) {
    json *state = doc.state(layer, view.name);
    if (!state) {
      view.selection = AnimatorView::Selection::None;
    } else {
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
      if (ImGui::Checkbox("Default state##state", &isDefault) && isDefault)
        report(doc.setDefault(layer, view.name, error), error);
      bool blend = state->contains("blend");
      if (ImGui::Checkbox("Blend by a parameter##state", &blend)) {
        if (blend) {
          const std::vector<std::string> floats = floatParams(params);
          const std::string clip = state->value("clip", std::string());
          state->erase("clip");
          (*state)["blend"] =
              json{{"param", floats.empty() ? std::string() : floats.front()}, {"clips", json::array()}};
          if (!clip.empty())
            (*state)["blend"]["clips"].push_back(json{{"clip", clip}, {"at", 0.0f}});
        } else {
          const json clipsNow = (*state)["blend"].value("clips", kNoArray);
          state->erase("blend");
          if (!clipsNow.empty() && clipsNow[0].is_object())
            (*state)["clip"] = clipsNow[0].value("clip", std::string());
        }
        doc.touch();
      }
      if (state->contains("blend")) {
        json &blendSpec = (*state)["blend"];
        std::string param = blendSpec.value("param", std::string());
        if (pickName("Parameter##blend", param, floatParams(params))) {
          blendSpec["param"] = param;
          doc.touch();
        }
        if (!blendSpec.contains("clips") || !blendSpec["clips"].is_array())
          blendSpec["clips"] = json::array();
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
          float at = point.value("at", 0.0f);
          ImGui::SetNextItemWidth(-30.0f * scale);
          if (ImGui::DragFloat("at##at", &at, 0.01f)) {
            point["at"] = at;
            doc.touch();
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("x"))
            remove = static_cast<int>(i);
          ImGui::PopID();
        }
        if (remove >= 0) {
          blendSpec["clips"].erase(blendSpec["clips"].begin() + remove);
          doc.touch();
        }
        if (ImGui::SmallButton("+ Clip")) {
          const float at = blendSpec["clips"].empty() ? 0.0f : blendSpec["clips"].back().value("at", 0.0f) + 1.0f;
          blendSpec["clips"].push_back(json{{"clip", clips.empty() ? std::string() : clips.front()}, {"at", at}});
          doc.touch();
        }
      } else {
        std::string clip = state->value("clip", std::string());
        if (clips.empty() ? ImGui::InputText("Clip##state", &clip) : pickName("Clip##state", clip, clips)) {
          (*state)["clip"] = clip;
          doc.touch();
        }
      }
      float speed = state->value("speed", 1.0f);
      if (ImGui::DragFloat("Speed##state", &speed, 0.01f) && speed != state->value("speed", 1.0f)) {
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
      // Root motion: off, or on with a scale and the rotation the clip's root bone turns (base layer only)
      bool rootMotion = state->contains("rootMotion") && (*state)["rootMotion"] != false;
      if (layer == AnimationGraph::kBaseLayer && ImGui::Checkbox("Root motion##state", &rootMotion)) {
        if (rootMotion)
          (*state)["rootMotion"] = true;
        else
          state->erase("rootMotion");
        doc.touch();
      }
      if (rootMotion && layer == AnimationGraph::kBaseLayer) {
        const json motion = (*state)["rootMotion"];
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
          (*state)["rootMotion"] = next.empty() ? json(true) : next;
          doc.touch();
        }
      }
      // Foot IK: the graph's setting, or on or off for this state (base layer only)
      if (layer == AnimationGraph::kBaseLayer) {
        std::string ikText = !state->contains("footIK") ? "inherit" : (*state)["footIK"].get<bool>() ? "on" : "off";
        if (pickName("Foot IK##state", ikText, {"inherit", "on", "off"})) {
          if (ikText == "inherit")
            state->erase("footIK");
          else
            (*state)["footIK"] = ikText == "on";
          doc.touch();
        }
      }
      // Events: a row each, a click selects it (as on the timeline); the selected one's fields below, every change
      // through the document's event edits (times in 0..1, a window's from before its to, the list kept in order)
      ImGui::TextDisabled("Events");
      const std::string eventOwner = layer + '\n' + view.name;
      const json &events = state->contains("events") && (*state)["events"].is_array() ? (*state)["events"] : kNoArray;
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
              report(doc.setEventWindow(layer, view.name, view.event, from, to, 0.0001f, eventError, &moved),
                     eventError))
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
      ImGui::Separator();
      if (ImGui::SmallButton("Delete state##state") && report(doc.deleteState(layer, view.name, error), error))
        view.selection = AnimatorView::Selection::None;
    }
  } else if (view.selection == AnimatorView::Selection::Transition) {
    json &transitionList = doc.transitionsOf(layer);
    if (view.transition < 0 || view.transition >= static_cast<int>(transitionList.size())) {
      view.selection = AnimatorView::Selection::None;
    } else {
      json &t = transitionList[view.transition];
      ImGui::Text("Transition %d", view.transition);
      const std::vector<std::string> stateNames = stateNamesOf(states);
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
      ImGui::TextDisabled("Conditions (all must hold)");
      if (!t.contains("when") || !t["when"].is_array())
        t["when"] = json::array();
      std::vector<std::string> paramNames;
      for (auto it = params.begin(); it != params.end(); ++it)
        paramNames.push_back(it.key());
      int removeCondition = -1;
      for (size_t i = 0; i < t["when"].size(); ++i) {
        json &condition = t["when"][i];
        ImGui::PushID(static_cast<int>(i) + 2000);
        std::string param = condition.value("param", std::string());
        ImGui::SetNextItemWidth(-30.0f * scale);
        if (pickName("##param", param, paramNames)) {
          condition["param"] = param;
          condition["op"] = firstOp(params.contains(param) ? typeOf(params[param]) : std::string("float"));
          doc.touch();
        }
        const std::string type = params.contains(param) ? typeOf(params[param]) : std::string("float");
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
        const std::string type = typeOf(params[paramNames.front()]);
        t["when"].push_back(json{{"param", paramNames.front()}, {"op", firstOp(type)}, {"value", 0.0f}});
        doc.touch();
      }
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
  } else if (layer != AnimationGraph::kBaseLayer) {
    json *set2 = doc.layer(layer);
    ImGui::TextUnformatted("Layer");
    nameField(view, "Name##layer", "layer:" + layer, layer, [&](const std::string &to) {
      std::string error;
      const bool ok = report(doc.renameLayer(layer, to, error), error);
      if (ok)
        view.layer = to;
      return ok;
    });
    set2 = doc.layer(view.layer);
    if (set2) {
      bool additive = set2->value("additive", false);
      if (ImGui::Checkbox("Additive##layer", &additive)) {
        (*set2)["additive"] = additive;
        doc.touch();
      }
      // Weight: a number, or the name of a float parameter
      const bool byParam = set2->contains("weight") && (*set2)["weight"].is_string();
      if (ImGui::RadioButton("Weight number##layer", !byParam) && byParam) {
        (*set2)["weight"] = 1.0f;
        doc.touch();
      }
      ImGui::SameLine();
      if (ImGui::RadioButton("Weight param##layer", byParam) && !byParam && !floatParams(params).empty()) {
        (*set2)["weight"] = floatParams(params).front();
        doc.touch();
      }
      if (!byParam) {
        float weight = set2->value("weight", 1.0f);
        if (ImGui::DragFloat("Weight##layer", &weight, 0.01f, 0.0f, 1.0f) && weight != set2->value("weight", 1.0f)) {
          (*set2)["weight"] = weight;
          doc.touch();
        }
      } else {
        std::string param = (*set2)["weight"].get<std::string>();
        if (pickName("Weight param##layer", param, floatParams(params))) {
          (*set2)["weight"] = param;
          doc.touch();
        }
      }
      // The mask: none is the whole skeleton; otherwise the nodes, each with a weight
      bool masked = set2->contains("mask");
      if (ImGui::Checkbox("Mask (only some bones)##layer", &masked)) {
        if (masked)
          (*set2)["mask"] = json::object();
        else
          set2->erase("mask");
        doc.touch();
      }
      if (masked) {
        std::vector<std::pair<std::string, float>> entries;
        const json &mask = (*set2)["mask"];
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
          if (bones.empty() ? ImGui::InputText("##bone", &entries[i].first)
                            : pickName("##bone", entries[i].first, bones))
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
          (*set2)["mask"] = next;
          doc.touch();
        }
      }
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
  } else {
    ImGui::TextWrapped("Select a state or a transition. Right-click the canvas for New state. Middle-drag or Alt+drag "
                       "pans, the wheel zooms, Shift+drag from a state makes a transition.");
  }
  ImGui::EndChild();

  // The timeline under the columns: the selected state's events on its clip, one row a name. A click selects an event
  // (the inspector shows its fields); a drag moves it, snapped to frames (Alt moves freely); a click on the ruler moves
  // the playhead when the state is not running; a double-click adds an event of that row's name at that time, and below
  // the rows opens the add popup (at the playhead); right-click opens the event's menu; Delete removes the selected
  // event.
  const std::string owner = layer + '\n' + view.name;
  if (view.selection != AnimatorView::Selection::State || view.eventOwner != owner || !view.timelineOpen)
    view.event = -1;
  json *timelineState = view.selection == AnimatorView::Selection::State ? doc.state(layer, view.name) : nullptr;
  if (view.timelineOpen) {
    ImGui::BeginChild("animator-timeline", ImVec2(0, timelineHeight), true);
    if (!timelineState) {
      ImGui::TextDisabled("Select a state on the canvas to see the events of its clip here.");
    } else {
      const bool blend = timelineState->contains("blend");
      const bool empty = !timelineState->contains("clip") && !blend;
      const float duration =
          !blend && !empty && view.preview >= 0 ? animation.clipDuration(view.preview, clipOf(*timelineState)) : 0.0f;
      const json &list = timelineState->contains("events") && (*timelineState)["events"].is_array()
                             ? (*timelineState)["events"]
                             : kNoArray;
      if (view.event >= static_cast<int>(list.size()))
        view.event = -1;

      // The header: the clip and its length (a blend has a cycle, so its time is only normalized), and the add button
      if (duration > 0.0f)
        ImGui::Text("%s %.2f s, %d frames at %g fps", clipOf(*timelineState).c_str(), duration,
                    static_cast<int>(std::round(duration * animatorTimeline::kFrameRate)),
                    animatorTimeline::kFrameRate);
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

      // The rows: one per distinct name, in order of first appearance
      std::vector<std::string> rowNames;
      for (const json &event : list) {
        const std::string name = event.value("name", std::string());
        if (std::find(rowNames.begin(), rowNames.end(), name) == rowNames.end())
          rowNames.push_back(name);
      }
      const float rulerHeight = 18.0f * scale, rowHeight = 22.0f * scale, labelWidth = 110.0f * scale;
      const size_t rows = std::max<size_t>(1, rowNames.size());
      const ImVec2 area(std::max(1.0f, ImGui::GetContentRegionAvail().x),
                        rulerHeight + rowHeight * static_cast<float>(rows) + 4.0f * scale);
      ImGui::InvisibleButton("timeline-area", area);
      const bool areaHovered = ImGui::IsItemHovered();
      const ImVec2 top = ImGui::GetItemRectMin();
      const float left = top.x + labelWidth, right = top.x + area.x;
      const float width = std::max(40.0f * scale, area.x - labelWidth - 8.0f * scale);
      const float rowsTop = top.y + rulerHeight, rowsBottom = rowsTop + rowHeight * static_cast<float>(rows);
      const float edge = 5.0f * scale;
      const ImVec2 mouse = io.MousePos;
      const bool inRuler = mouse.y >= top.y && mouse.y < rowsTop;
      const bool inRows = mouse.y >= rowsTop && mouse.y < rowsBottom;
      const float fontSize = ImGui::GetFontSize();
      ImFont *labelFont = ImGui::GetFont();

      auto xOf = [&](float time) { return animatorTimeline::xAt(time, left, width); };
      auto tOf = [&](float x) { return animatorTimeline::timeAt(x, left, width); };
      auto rowOf = [&rowNames](const std::string &name) {
        return static_cast<size_t>(std::find(rowNames.begin(), rowNames.end(), name) - rowNames.begin());
      };
      auto rowMid = [&](size_t row) { return rowsTop + rowHeight * (static_cast<float>(row) + 0.5f); };

      // The event under the mouse, and what a drag from there moves: its point, its whole window, or one of its edges
      struct Hit {
        int index = -1;
        AnimatorView::EventDrag kind = AnimatorView::EventDrag::None;
      };
      auto hitTest = [&]() {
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
      };

      // The playhead: the running state's time (when the clip's length is known and the game runs), else the ruler's
      const bool running = machine && live.state == view.name && duration > 0.0f && !engine.isFrozen();
      float playAt = view.scrub;
      if (running)
        playAt = timelineState->value("loop", true) ? std::fmod(live.time, duration) / duration
                                                    : std::min(1.0f, live.time / duration);

      // Drawing: the background, the ruler (quarters, and frames when they have room), the row names, the events, the
      // playhead
      ImDrawList *track = ImGui::GetWindowDrawList();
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
      for (size_t i = 0; i < list.size(); ++i) {
        const json &event = list[i];
        const float y = rowMid(rowOf(event.value("name", std::string())));
        const bool chosen = static_cast<int>(i) == view.event;
        if (event.contains("from")) {
          const float x0 = xOf(event.value("from", 0.0f)),
                      x1 = std::max(xOf(event.value("to", 1.0f)), x0 + 2.0f * scale);
          track->AddRectFilled(ImVec2(x0, y - 5.0f * scale), ImVec2(x1, y + 5.0f * scale),
                               chosen ? IM_COL32(255, 210, 110, 255) : IM_COL32(80, 130, 190, 255), 3.0f * scale);
        } else {
          const float x = xOf(event.value("at", 0.0f)), h = 6.0f * scale;
          track->AddQuadFilled(ImVec2(x, y - h), ImVec2(x + h, y), ImVec2(x, y + h), ImVec2(x - h, y),
                               chosen ? IM_COL32(255, 210, 110, 255) : IM_COL32(120, 200, 240, 255));
        }
      }
      const float playX = xOf(playAt);
      track->AddLine(ImVec2(playX, top.y), ImVec2(playX, rowsBottom),
                     running ? IM_COL32(90, 230, 120, 255) : IM_COL32(245, 245, 245, 255), 1.5f * scale);
      if (duration > 0.0f)
        std::snprintf(label, sizeof(label), "%.2f s", playAt * duration);
      else
        std::snprintf(label, sizeof(label), "%.2f", playAt);
      track->AddText(labelFont, fontSize * 0.85f, ImVec2(playX + 3.0f * scale, rowsBottom - fontSize),
                     IM_COL32(245, 245, 245, 255), label);

      // Double-click: a point of that row's name at the time; on the empty space below the rows, the add popup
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

      // Click: the ruler scrubs (when not running), an event is selected and may be dragged, empty space clears the
      // selection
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
      // A drag: every frame it writes the document (one undo step, closed when the button is released)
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

      // The preview character at the playhead, while the game is frozen (editing or paused) and the ruler was used for
      // this state; a blend shows its first clip at that point of the cycle
      if (view.posing && (view.posingOwner != owner || !engine.isFrozen() || empty || view.preview < 0))
        view.posing = false;
      if (view.posing) {
        const std::string clip = clipOf(*timelineState);
        const float length = duration > 0.0f ? duration : animation.clipDuration(view.preview, clip);
        animation.setPreviewPose(view.preview, clip, playAt * length);
      }

      // Right-click on an event: its menu
      if (areaHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !inRuler) {
        const Hit hit = hitTest();
        if (hit.index >= 0) {
          view.event = hit.index;
          view.eventOwner = owner;
          ImGui::OpenPopup("animator-event-menu");
        }
      }
      bool openRename = false; // opened after the menu closes: a popup opened from inside another has another ID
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
      if (openRename)
        ImGui::OpenPopup("animator-rename-event");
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
          if (report(doc.addEvent(layer, view.name, view.eventText, view.eventAsWindow, playAt, error, &added),
                     error)) {
            view.event = added;
            view.eventOwner = owner;
            ImGui::CloseCurrentPopup();
          }
        }
        ImGui::EndPopup();
      }

      // Delete removes the selected event (the canvas's Delete leaves the state alone while one is selected)
      if (view.event >= 0 && (areaHovered || windowFocused) && ImGui::IsKeyPressed(ImGuiKey_Delete, false) &&
          !io.WantTextInput) {
        std::string error;
        if (report(doc.deleteEvent(layer, view.name, view.event, error), error))
          view.event = -1;
      }
    }
    ImGui::EndChild();
  }

  // One undo step for what this frame changed: opened when the first change is seen (no step while an edit is held),
  // closed by commitAssetEdit once no widget is held, so a drag or a typed name is one step. A pan changes nothing.
  if (!m_assetHistory.editing() && m_animatorSnapRevision >= 0 &&
      static_cast<int>(doc.revision()) != m_animatorSnapRevision && doc.document() != m_animatorBefore) {
    AssetHistory::Step step;
    step.kind = "animator";
    step.asset = doc.asset();
    step.before = m_animatorBefore;
    step.dirtyBefore = m_animatorBeforeDirty;
    m_assetHistory.beginEdit(step);
  }
  renderAnimatorDialogs(engine);
  ImGui::End();
}
