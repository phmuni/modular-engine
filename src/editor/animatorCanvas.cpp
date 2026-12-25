// The Animator window's canvas: a layer's states as nodes and its transitions as arrows, with the machine's live state.

#include "editor/animatorPanels.h"
#include "systems/animation/animationGraph.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>

namespace {
constexpr float kNodeMinWidth = 170.0f, kNodeMinHeight = 56.0f; // at zoom 1
constexpr float kNodePad = 8.0f;                                // inside a node, at zoom 1
constexpr float kClickSlop = 4.0f;                              // pixels a button may move before it is a drag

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

class AnimatorCanvas : AnimatorPanel {
public:
  explicit AnimatorCanvas(AnimatorFrame &frame) : AnimatorPanel(frame) {}

  void draw(ImVec2 childSize) {
    ImGui::BeginChild("animator-canvas", childSize, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    origin = ImGui::GetCursorScreenPos();
    size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("canvas-area", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    hovered = ImGui::IsItemHovered();
    windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    frame.ownsKeys = hovered || windowFocused; // the editor's own shortcuts (Delete, Ctrl+C...) leave these keys alone
    paint = ImGui::GetWindowDrawList();
    paint->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    paint->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 30, 34, 255));

    readNodes();
    frameNodes();
    zoomAndPan();
    readEdges();
    placeEdges();
    drawEdges();
    readLive();
    drawNodes();
    drawAnyState();
    drawPendingLink();

    click();
    dragLink();
    dragNode();
    menus();
    keys();
    paint->PopClipRect();
    ImGui::EndChild();
  }

private:
  // A node at zoom 1 (its size follows its text): a state from the file
  struct Node {
    std::string name;
    ImVec2 at, size;
    std::string title, sub, badges;
    const json *state = nullptr;
  };
  // Edges: the transitions of a pair are one arrow (a count when there are several); a two-way pair is drawn apart
  struct Edge {
    std::string from, to;
    std::vector<int> indices;
  };
  struct Drawn {
    const Edge *edge;
    ImVec2 a, b;
  };

  const ImVec2 anyAt{-kNodeMinWidth - 90.0f, 0.0f}, anySize{kNodeMinWidth, kNodeMinHeight}; // the fixed Any State
  ImVec2 origin, size;
  bool hovered = false;
  ImDrawList *paint = nullptr;
  std::vector<Node> nodes;
  std::map<std::string, ImVec2> positionOf;
  std::vector<Edge> edges;
  std::vector<Drawn> drawn;

  static std::string blendTitle(const json &blend) {
    std::string title;
    for (const std::string &name : AnimatorDocument::blendParams(blend))
      title += (title.empty() ? "" : ", ") + name;
    return title;
  }

  void readNodes() {
    for (const json &state : states()) {
      Node node;
      node.name = state.value("name", std::string());
      node.state = &state;
      const bool blend = state.contains("blend");
      const bool empty = !state.contains("clip") && !blend;
      node.title = node.name;
      node.sub = empty   ? std::string("(empty)")
                 : blend ? "blend: " + blendTitle(state["blend"]) + " (" +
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
    positionOf[kAnyState] = anyAt;
  }

  // The nodes fit in the canvas (on the first draw of a layer, and when asked)
  void frameNodes() {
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
  }

  void zoomAndPan() {
    // Zoom toward the mouse, pan with the middle button, Alt + left, or a right-drag that starts on empty canvas
    if (hovered && io.MouseWheel != 0.0f) {
      const ImVec2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y);
      const float wx = (mouse.x - view.panX) / view.zoom, wy = (mouse.y - view.panY) / view.zoom;
      view.zoom = std::clamp(view.zoom * std::pow(1.1f, io.MouseWheel), 0.3f, 2.0f);
      view.panX = mouse.x - wx * view.zoom;
      view.panY = mouse.y - wy * view.zoom;
    }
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
  }

  // The node under a screen point (the last drawn is on top)
  std::string nodeAt(ImVec2 mouse) const {
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
      const ImVec2 min = toScreen(it->at.x, it->at.y);
      const ImVec2 max(min.x + it->size.x * view.zoom, min.y + it->size.y * view.zoom);
      if (mouse.x >= min.x && mouse.x <= max.x && mouse.y >= min.y && mouse.y <= max.y)
        return it->name;
    }
    return std::string();
  }

  ImVec2 sizeOf(const std::string &name) const {
    for (const Node &node : nodes)
      if (node.name == name)
        return node.size;
    return anySize;
  }

  // Where a point of the world is on the screen (the canvas origin, the pan and the zoom)
  ImVec2 toScreen(float x, float y) const {
    return ImVec2(origin.x + view.panX + x * view.zoom, origin.y + view.panY + y * view.zoom);
  }

  // The centre of a node on the screen, and its half-size there
  ImVec2 centerOf(const std::string &name) const {
    const ImVec2 at = positionOf.count(name) ? positionOf.at(name) : ImVec2(0.0f, 0.0f);
    const ImVec2 half = sizeOf(name);
    return ImVec2(origin.x + view.panX + (at.x + half.x * 0.5f) * view.zoom,
                  origin.y + view.panY + (at.y + half.y * 0.5f) * view.zoom);
  }

  ImVec2 halfOf(const std::string &name) const {
    const ImVec2 half = sizeOf(name);
    return ImVec2(half.x * 0.5f * view.zoom, half.y * 0.5f * view.zoom);
  }

  void readEdges() {
    const json &transitions = this->transitions();
    for (int i = 0; i < static_cast<int>(transitions.size()); ++i) {
      const std::string from = transitions[i].value("from", std::string(kAnyState));
      const std::string to = transitions[i].value("to", std::string());
      auto found =
          std::find_if(edges.begin(), edges.end(), [&](const Edge &e) { return e.from == from && e.to == to; });
      if (found == edges.end())
        edges.push_back({from, to, {i}});
      else
        found->indices.push_back(i);
    }
  }

  bool twoWay(const Edge &e) const {
    return std::any_of(edges.begin(), edges.end(), [&](const Edge &o) { return o.from == e.to && o.to == e.from; });
  }

  bool edgeSelected(const Edge &edge) const {
    return view.selection == AnimatorView::Selection::Transition &&
           std::find(edge.indices.begin(), edge.indices.end(), view.transition) != edge.indices.end();
  }

  // Where the arrows go; a loop is drawn here
  void placeEdges() {
    for (const Edge &edge : edges) {
      ImVec2 a = centerOf(edge.from), b = centerOf(edge.to);
      if (edge.from == edge.to) {
        // A transition back to its own state: a small loop above it
        const ImVec2 top(a.x, a.y - halfOf(edge.from).y);
        paint->AddCircle(ImVec2(top.x, top.y - 10.0f * view.zoom), 10.0f * view.zoom, IM_COL32(170, 180, 190, 255), 16,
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
  }

  void drawEdges() {
    for (const Drawn &d : drawn) {
      const bool selected = edgeSelected(*d.edge);
      const ImU32 color = selected ? IM_COL32(255, 200, 80, 255) : IM_COL32(150, 160, 175, 255);
      if (d.edge->from == d.edge->to) {
        if (d.edge->indices.size() > 1)
          paint->AddText(ImVec2(d.a.x + 12.0f, d.a.y - 34.0f * view.zoom), color,
                         ("x" + std::to_string(d.edge->indices.size())).c_str());
        continue;
      }
      paint->AddLine(d.a, d.b, color, selected ? 2.5f : 1.5f);
      const float dx = d.b.x - d.a.x, dy = d.b.y - d.a.y;
      const float length = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
      const ImVec2 dir(dx / length, dy / length), side(-dir.y, dir.x);
      const float head = 10.0f * view.zoom;
      paint->AddTriangleFilled(
          d.b, ImVec2(d.b.x - dir.x * head + side.x * head * 0.5f, d.b.y - dir.y * head + side.y * head * 0.5f),
          ImVec2(d.b.x - dir.x * head - side.x * head * 0.5f, d.b.y - dir.y * head - side.y * head * 0.5f), color);
      if (d.edge->indices.size() > 1)
        paint->AddText(ImVec2((d.a.x + d.b.x) * 0.5f, (d.a.y + d.b.y) * 0.5f), color,
                       ("x" + std::to_string(d.edge->indices.size())).c_str());
    }
  }

  void readLive() {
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
  }

  // The nodes, the text in them at the canvas zoom, and the live state's progress bar
  void drawNodes() {
    const std::string defaultName = doc.defaultOf(layer);
    ImFont *font = ImGui::GetFont();
    for (const Node &node : nodes) {
      const ImVec2 min = toScreen(node.at.x, node.at.y);
      const ImVec2 max(min.x + node.size.x * view.zoom, min.y + node.size.y * view.zoom);
      const bool blend = node.state->contains("blend");
      const bool empty = !node.state->contains("clip") && !blend;
      const ImU32 fill = blend   ? IM_COL32(52, 72, 104, 255)
                         : empty ? IM_COL32(60, 60, 64, 255)
                                 : IM_COL32(48, 64, 80, 255);
      paint->AddRectFilled(min, max, fill, 6.0f * view.zoom);
      if (node.name == live.state)
        paint->AddRect(ImVec2(min.x - 3.0f * view.zoom, min.y - 3.0f * view.zoom),
                       ImVec2(max.x + 3.0f * view.zoom, max.y + 3.0f * view.zoom), IM_COL32(90, 230, 120, 255),
                       8.0f * view.zoom, 0, 3.0f);
      const bool selected = view.selection == AnimatorView::Selection::State && view.name == node.name;
      paint->AddRect(min, max,
                     selected                   ? IM_COL32(255, 255, 255, 255)
                     : node.name == defaultName ? IM_COL32(230, 190, 70, 255)
                                                : IM_COL32(110, 120, 135, 255),
                     6.0f * view.zoom, 0, selected || node.name == defaultName ? 2.0f : 1.0f);
      const float fontSize = ImGui::GetFontSize() * view.zoom;
      const float lineHeight = fontSize * 1.25f;
      const ImVec2 textAt(min.x + kNodePad * view.zoom, min.y + kNodePad * view.zoom);
      paint->PushClipRect(min, max, true); // a long name is cut at the box, never drawn over the next node
      paint->AddText(font, fontSize, textAt, IM_COL32(240, 240, 240, 255), node.title.c_str());
      paint->AddText(font, fontSize, ImVec2(textAt.x, textAt.y + lineHeight), IM_COL32(190, 200, 210, 255),
                     node.sub.c_str());
      if (!node.badges.empty())
        paint->AddText(font, fontSize, ImVec2(textAt.x, textAt.y + 2.0f * lineHeight), IM_COL32(230, 180, 110, 255),
                       node.badges.c_str());
      paint->PopClipRect();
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
          paint->AddRectFilled(ImVec2(barLeft, barTop), ImVec2(barRight, barTop + 3.0f * view.zoom),
                               IM_COL32(70, 80, 90, 255));
          paint->AddRectFilled(ImVec2(barLeft, barTop),
                               ImVec2(barLeft + (barRight - barLeft) * share, barTop + 3.0f * view.zoom),
                               IM_COL32(90, 230, 120, 255));
        }
      }
    }
  }

  void drawAnyState() {
    const ImVec2 min = toScreen(anyAt.x, anyAt.y);
    const ImVec2 max(min.x + anySize.x * view.zoom, min.y + anySize.y * view.zoom);
    paint->AddRect(min, max, IM_COL32(120, 120, 130, 255), 6.0f * view.zoom, 0, 1.0f);
    paint->AddText(ImGui::GetFont(), ImGui::GetFontSize() * view.zoom,
                   ImVec2(min.x + kNodePad * view.zoom, min.y + kNodePad * view.zoom), IM_COL32(160, 160, 170, 255),
                   "Any State");
  }

  // A transition being drawn: from its state to the mouse (Shift+drag), or waiting for a target (Make transition)
  void drawPendingLink() {
    if (!view.linkFrom.empty()) {
      if (view.linkDragging)
        paint->AddLine(centerOf(view.linkFrom), io.MousePos, IM_COL32(255, 220, 120, 255), 1.5f);
      else
        paint->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                       ImVec2(origin.x + 8.0f, origin.y + size.y - 22.0f * scale), IM_COL32(255, 220, 120, 255),
                       "Click the target state to make the transition (Esc cancels)");
    }
  }

  // Clicks: a node selects and starts a drag; Shift+drag from a node starts a transition; an edge selects its
  // transitions
  void click() {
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
  }

  // A Shift+drag ends over a node: that node is the target (over empty canvas, nothing is made)
  void dragLink() {
    if (view.linkDragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      const std::string target = nodeAt(io.MousePos);
      if (!target.empty() && target != kAnyState && target != view.linkFrom) {
        std::string error;
        report(doc.addTransition(layer, view.linkFrom, target, error), error);
      }
      view.linkFrom.clear();
      view.linkDragging = false;
    }
  }

  void dragNode() {
    if (!view.dragging.empty()) {
      if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
        float x = 0.0f, y = 0.0f;
        doc.position(layer, view.dragging, x, y);
        doc.setPosition(layer, view.dragging, x + io.MouseDelta.x / view.zoom, y + io.MouseDelta.y / view.zoom);
      }
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        view.dragging.clear();
    }
  }

  void menus() {
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !view.moved) {
      view.menuState = nodeAt(io.MousePos);
      view.menuX = (io.MousePos.x - origin.x - view.panX) / view.zoom;
      view.menuY = (io.MousePos.y - origin.y - view.panY) / view.zoom;
      ImGui::OpenPopup(view.menuState.empty() ? "animator-canvas-menu" : "animator-node-menu");
    }
    nodeMenu();
    canvasMenu();
  }

  void nodeMenu() {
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
  }

  void canvasMenu() {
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
        const std::vector<std::string> floats = floatParams();
        const std::string name = freeName(doc, layer, "blend");
        if (report(doc.addBlendState(layer, name, floats.empty() ? std::string() : floats.front(), x, y, error),
                   error)) {
          view.selection = AnimatorView::Selection::State;
          view.name = name;
        }
      }
      if (ImGui::MenuItem("Frame all"))
        view.framed = false;
      ImGui::EndPopup();
    }
  }

  void keys() {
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
  }
};
} // namespace

void drawAnimatorCanvas(AnimatorFrame &frame, ImVec2 size) { AnimatorCanvas(frame).draw(size); }
