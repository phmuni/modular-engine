// The editor's Shader Graph window: a .shadergraph.json drawn as nodes, with the selected node's fields, the graph's
// settings and a preview sphere on the right. Each change compiles at once (rendering/resources/shaderGraph.h) and, a
// few times a second at most, runs in the scene for every material using the file (ResourceSystem::previewCustomShader)
// without touching the file; Save writes it, closing without saving puts the file's version back. A frame that changed
// the graph is one undo step of kind "shadergraph" (a drag is one step).
//
// Canvas: drag from a port to another to link them (an input takes one link; dragging a linked input picks its link
// up), drop a link on empty canvas to add a node already linked, right-click for the Add menu, wheel to zoom, middle or
// right drag to pan, Delete to remove the selected node.

#include "systems/editorUISystem.h"

#include "components/model.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "rendering/materialPreview.h"
#include "rendering/resources/material.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <imgui/imgui_stdlib.h>
#include <sstream>

namespace fs = std::filesystem;

namespace {
constexpr const char *kTitle = "Shader Graph";
constexpr float kNodeWidth = 180.0f;   // at zoom 1
constexpr float kHeader = 24.0f;       // the title bar, at zoom 1
constexpr float kRow = 20.0f;          // one port, at zoom 1
constexpr float kPinRadius = 5.0f;     // at zoom 1
constexpr double kPreviewEvery = 0.15; // seconds between two live previews while values are dragged

ImU32 categoryColor(const std::string &category) {
  if (category == "Input")
    return IM_COL32(70, 110, 160, 255);
  if (category == "Math")
    return IM_COL32(90, 90, 100, 255);
  if (category == "Vector")
    return IM_COL32(110, 85, 140, 255);
  if (category == "UV")
    return IM_COL32(60, 130, 110, 255);
  if (category == "Effect")
    return IM_COL32(150, 100, 60, 255);
  return IM_COL32(140, 60, 60, 255); // the output
}

ImU32 sizeColor(int size) {
  switch (size) {
  case 1:
    return IM_COL32(150, 150, 150, 255);
  case 2:
    return IM_COL32(120, 200, 120, 255);
  case 3:
    return IM_COL32(230, 210, 90, 255);
  default:
    return IM_COL32(220, 120, 200, 255);
  }
}

std::string shortNumber(float value) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.3g", value);
  return text;
}

std::string valueText(const glm::vec4 &value, int size) {
  if (size <= 1)
    return shortNumber(value.x);
  std::string out = "(";
  for (int i = 0; i < size; ++i)
    out += (i ? ", " : "") + shortNumber(value[i]);
  return out + ")";
}

// The title a node shows: its kind's, with the name or value it holds
std::string nodeTitle(const ShaderGraphNode &node, const ShaderGraphSpec &spec) {
  if (node.kind == "parameter" || node.kind == "texture")
    return std::string(spec.title) + ": " + node.name;
  if (node.kind == "float")
    return "Float " + shortNumber(node.value.x);
  return spec.title;
}

int rowsOf(const ShaderGraphSpec &spec) {
  return static_cast<int>(std::max<size_t>(1, std::max(spec.inputs.size(), spec.outputs.size())));
}

bool isColorPort(const ShaderGraphNode &node, int port) {
  return node.kind == "output" && (port == 0 || port == 2); // Base Color, Emission
}

// Edits a value of `size` components; true when it changed
bool editValue(const char *label, glm::vec4 &value, int size, bool color) {
  if (color && size == 3)
    return ImGui::ColorEdit3(label, &value.x, ImGuiColorEditFlags_Float);
  if (color && size == 4)
    return ImGui::ColorEdit4(label, &value.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaBar);
  switch (size) {
  case 1:
    return ImGui::DragFloat(label, &value.x, 0.01f);
  case 2:
    return ImGui::DragFloat2(label, &value.x, 0.01f);
  case 3:
    return ImGui::DragFloat3(label, &value.x, 0.01f);
  default:
    return ImGui::DragFloat4(label, &value.x, 0.01f);
  }
}

bool writeText(const std::string &path, const std::string &text) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(fs::u8path(tmp), std::ios::binary);
    if (!out)
      return false;
    out << text;
    if (!out)
      return false;
  }
  std::error_code ec;
  fs::rename(fs::u8path(tmp), fs::u8path(path), ec);
  if (ec)
    fs::remove(fs::u8path(tmp), ec);
  return !ec;
}

// "shaders/water.shadergraph.json" -> "shaders/water.glsl"
std::string exportPathOf(const std::string &asset) {
  static const std::string suffix = ".shadergraph.json";
  return asset.substr(0, asset.size() - suffix.size()) + ".glsl";
}
} // namespace

std::string EditorUISystem::createShaderGraphFile(const std::string &folder) {
  const fs::path dir = fs::u8path(EngineConfig::resolveAsset(folder.empty() ? "." : folder));
  std::error_code ec;
  fs::create_directories(dir, ec);
  for (int n = 1; n < 1000; ++n) {
    const std::string name =
        n == 1 ? "New Shader Graph.shadergraph.json" : "New Shader Graph " + std::to_string(n) + ".shadergraph.json";
    if (fs::exists(dir / fs::u8path(name), ec))
      continue;
    if (!writeText((dir / fs::u8path(name)).u8string(), shaderGraphToJson(defaultShaderGraph())))
      return {};
    return folder.empty() ? name : (fs::u8path(folder) / fs::u8path(name)).generic_u8string();
  }
  return {};
}

bool EditorUISystem::loadShaderGraph(Engine &engine, const std::string &asset) {
  std::ifstream in(fs::u8path(EngineConfig::resolveAsset(asset)), std::ios::binary);
  if (!in) {
    setStatus("Cannot open " + asset, true);
    return false;
  }
  std::stringstream text;
  text << in.rdbuf();
  ShaderGraph graph;
  std::string error;
  if (!shaderGraphFromJson(text.str(), graph, error)) {
    setStatus(asset + " is not a shader graph (" + error + ")", true);
    return false;
  }
  if (m_shaderGraph.isOpen())
    closeShaderGraph(engine);
  m_shaderGraph = ShaderGraphView();
  m_shaderGraph.asset = asset;
  m_shaderGraph.graph = std::move(graph);
  m_shaderGraph.savedJson = m_shaderGraph.json();
  m_shaderGraph.before = m_shaderGraph.savedJson;
  m_shaderGraph.sentCode = compileShaderGraph(m_shaderGraph.graph, asset).code; // the file's version is what runs
  m_showShaderGraph = true;
  m_shaderGraphFocus = true;
  return true;
}

void EditorUISystem::openShaderGraph(Engine &engine, const std::string &asset) {
  if (m_shaderGraph.isOpen() && m_shaderGraph.asset == asset) {
    m_showShaderGraph = true;
    m_shaderGraphFocus = true;
    return;
  }
  if (m_shaderGraph.dirty() && !engine.isTesting()) {
    m_shaderGraph.ask = ShaderGraphView::Ask::Open;
    m_shaderGraph.next = asset;
    m_showShaderGraph = true;
    return;
  }
  loadShaderGraph(engine, asset);
}

void EditorUISystem::closeShaderGraph(Engine &engine) {
  if (m_shaderGraph.isOpen())
    engine.getSystemManager().getSystem<ResourceSystem>().endShaderPreview(m_shaderGraph.asset);
  engine.getSystemManager().getSystem<RenderSystem>().markBatchesDirty();
  m_assetHistory.removeKind("shadergraph");
  m_shaderGraph = ShaderGraphView();
  m_showShaderGraph = false;
  m_shaderGraphKeys = false;
}

bool EditorUISystem::saveShaderGraph(Engine &engine) {
  if (!m_shaderGraph.isOpen())
    return false;
  const std::string json = m_shaderGraph.json();
  if (!writeText(EngineConfig::resolveAsset(m_shaderGraph.asset), json)) {
    setStatus("Could not save " + m_shaderGraph.asset, true);
    return false;
  }
  m_shaderGraph.savedJson = json;
  sendShaderGraphPreview(engine, true); // what was saved runs now, even while a value was being dragged
  setStatus("Saved " + m_shaderGraph.asset +
                (m_shaderGraph.error.empty() ? std::string() : " (it does not compile: " + m_shaderGraph.error + ")"),
            !m_shaderGraph.error.empty());
  return true;
}

// The compiled text to the renderer when it changed: at once with `now`, else at most every kPreviewEvery seconds
void EditorUISystem::sendShaderGraphPreview(Engine &engine, bool now) {
  ShaderGraphView &view = m_shaderGraph;
  if (!view.error.empty() || view.code.empty() || view.code == view.sentCode)
    return;
  const double seconds = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
  if (!now && view.sentAt >= 0.0 && seconds - view.sentAt < kPreviewEvery)
    return;
  auto &resources = engine.getSystemManager().getSystem<ResourceSystem>();
  view.previewError.clear();
  if (!resources.previewCustomShader(view.asset, view.code)) {
    const CustomShader *custom = resources.findCustomShader(view.asset);
    view.previewError = custom && !custom->lastError.empty() ? custom->lastError : "does not compile (see the log)";
  }
  engine.getSystemManager().getSystem<RenderSystem>().markBatchesDirty();
  view.sentCode = view.code;
  view.sentAt = seconds;
}

void EditorUISystem::renderShaderGraphDialogs(Engine &engine) {
  ShaderGraphView &view = m_shaderGraph;
  constexpr const char *kUnsaved = "Unsaved shader graph";
  constexpr const char *kReplace = "Replace GLSL file?";
  if (view.ask == ShaderGraphView::Ask::Close || view.ask == ShaderGraphView::Ask::Open) {
    if (!ImGui::IsPopupOpen(kUnsaved))
      ImGui::OpenPopup(kUnsaved);
  } else if (view.ask == ShaderGraphView::Ask::ReplaceExport && !ImGui::IsPopupOpen(kReplace)) {
    ImGui::OpenPopup(kReplace);
  }
  if (ImGui::BeginPopupModal(kUnsaved, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("%s has changes that are not saved.", view.asset.c_str());
    const auto go = [&]() {
      const ShaderGraphView::Ask ask = view.ask;
      const std::string next = view.next;
      view.ask = ShaderGraphView::Ask::None;
      ImGui::CloseCurrentPopup();
      if (ask == ShaderGraphView::Ask::Open)
        loadShaderGraph(engine, next);
      else
        closeShaderGraph(engine);
    };
    if (ImGui::Button("Save")) {
      if (saveShaderGraph(engine))
        go();
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't save"))
      go();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      view.ask = ShaderGraphView::Ask::None;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopupModal(kReplace, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("%s already exists.", view.next.c_str());
    if (ImGui::Button("Replace")) {
      if (writeText(EngineConfig::resolveAsset(view.next), view.code)) {
        m_assets.refresh();
        setStatus("Exported " + view.next);
      } else {
        setStatus("Could not write " + view.next, true);
      }
      view.ask = ShaderGraphView::Ask::None;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      view.ask = ShaderGraphView::Ask::None;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void EditorUISystem::renderShaderGraphWindow(Engine &engine, SystemManager &systemManager,
                                             ComponentManager &componentManager) {
  ShaderGraphView &view = m_shaderGraph;
  if (m_shaderGraphFocus) {
    ImGui::SetNextWindowFocus();
    m_shaderGraphFocus = false;
  }
  ImGui::SetNextWindowSize(ImVec2(ui(900.0f), ui(500.0f)), ImGuiCond_FirstUseEver);
  bool open = true;
  const bool visible = ImGui::Begin(kTitle, &open);
  if (!open) {
    if (view.dirty() && !engine.isTesting())
      view.ask = ShaderGraphView::Ask::Close;
    else
      closeShaderGraph(engine);
  }
  // What the graph says: compiled every frame (it is quick), run in the scene when it changed; also while the tab is
  // hidden behind another (an undo changes it there)
  const auto compileAndSend = [this, &engine, &view]() {
    if (!view.isOpen())
      return;
    const ShaderGraphCompile compiled = compileShaderGraph(view.graph, view.asset);
    view.code = compiled.code;
    view.error = compiled.error;
    view.errorNode = compiled.errorNode;
    view.usesTime = compiled.usesTime;
    sendShaderGraphPreview(engine, false);
  };
  if (!visible || !view.isOpen()) {
    if (!view.isOpen() && visible)
      ImGui::TextDisabled("Double-click a .shadergraph.json in Assets, or Create > Shader Graph there.");
    m_shaderGraphKeys = false;
    compileAndSend();
    renderShaderGraphDialogs(engine);
    ImGui::End();
    return;
  }

  // The undo step starts from the graph as it was before this frame's change
  const std::string startJson = view.json();
  if (!m_assetHistory.editing()) {
    view.before = startJson;
    view.beforeDirty = startJson != view.savedJson;
  }

  // Toolbar
  const bool dirty = startJson != view.savedJson;
  ImGui::Text("%s%s", view.asset.c_str(), dirty ? " *" : "");
  ImGui::SameLine();
  if (ImGui::Button("Save") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                                ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)))
    saveShaderGraph(engine);
  ImGui::SameLine();
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button("Revert"))
    loadShaderGraph(engine, std::string(view.asset));
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!view.error.empty() || !view.previewError.empty());
  if (ImGui::Button("Export GLSL")) {
    const std::string target = exportPathOf(view.asset);
    std::error_code ec;
    if (fs::exists(fs::u8path(EngineConfig::resolveAsset(target)), ec)) {
      view.ask = ShaderGraphView::Ask::ReplaceExport;
      view.next = target;
    } else if (writeText(EngineConfig::resolveAsset(target), view.code)) {
      m_assets.refresh();
      setStatus("Exported " + target);
    } else {
      setStatus("Could not write " + target, true);
    }
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(
        "Writes the graph's GLSL beside it (.glsl), to read or to go on by hand; the graph stays the source");
  ImGui::SameLine();
  if (ImGui::Button("Frame all"))
    view.frameAll = true;
  if (!view.error.empty() || !view.previewError.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s",
                       (view.error.empty()
                            ? "The GPU refused it (the last version that worked runs): " + view.previewError
                            : view.error)
                           .c_str());
  }

  // Canvas and sidebar
  const float sidebar = std::clamp(ImGui::GetContentRegionAvail().x * 0.28f, ui(240.0f), ui(360.0f));
  ImGui::BeginChild("##graphCanvas", ImVec2(ImGui::GetContentRegionAvail().x - sidebar, 0.0f), ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  renderShaderGraphCanvas(engine);
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("##graphSide", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
  renderShaderGraphSidebar(engine, systemManager, componentManager);
  ImGui::EndChild();

  compileAndSend();

  // One undo step for what this frame changed (closed by commitAssetEdit once nothing is held)
  if (!m_assetHistory.editing() && view.json() != view.before) {
    AssetHistory::Step step;
    step.kind = "shadergraph";
    step.asset = view.asset;
    step.before = view.before;
    step.dirtyBefore = view.beforeDirty;
    m_assetHistory.beginEdit(step);
  }
  renderShaderGraphDialogs(engine);
  ImGui::End();
}

void EditorUISystem::renderShaderGraphCanvas(Engine &engine) {
  (void)engine;
  ShaderGraphView &view = m_shaderGraph;
  ShaderGraph &graph = view.graph;
  ImDrawList *draw = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size = ImGui::GetContentRegionAvail();
  if (size.x < 10.0f || size.y < 10.0f)
    return;
  ImGui::InvisibleButton("##canvas", size,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  const bool hovered = ImGui::IsItemHovered();
  m_shaderGraphKeys = hovered || ImGui::IsItemActive();
  const ImGuiIO &io = ImGui::GetIO();
  const float s = ui(1.0f);

  // Frame all: the nodes fit in the canvas
  if (view.frameAll && !graph.nodes.empty()) {
    view.frameAll = false;
    glm::vec2 lo(1e9f), hi(-1e9f);
    for (const ShaderGraphNode &node : graph.nodes) {
      const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
      const float h = kHeader + kRow * (spec ? rowsOf(*spec) : 1) + 6.0f;
      lo = glm::min(lo, node.position);
      hi = glm::max(hi, node.position + glm::vec2(kNodeWidth, h));
    }
    const glm::vec2 extent = glm::max(hi - lo, glm::vec2(1.0f)) + glm::vec2(80.0f);
    view.zoom = std::clamp(std::min(size.x / (extent.x * s), size.y / (extent.y * s)), 0.3f, 1.5f);
    const glm::vec2 middle = (lo + hi) * 0.5f;
    view.pan = glm::vec2(size.x, size.y) * 0.5f / (view.zoom * s) - middle;
  }
  const float z = view.zoom * s;
  const auto toScreen = [&](glm::vec2 p) {
    return ImVec2(origin.x + (p.x + view.pan.x) * z, origin.y + (p.y + view.pan.y) * z);
  };
  const auto toGraph = [&](ImVec2 p) {
    return glm::vec2((p.x - origin.x) / z - view.pan.x, (p.y - origin.y) / z - view.pan.y);
  };

  // Zoom toward the mouse; pan with the middle or right button
  if (hovered && io.MouseWheel != 0.0f) {
    const glm::vec2 under = toGraph(io.MousePos);
    view.zoom = std::clamp(view.zoom * std::pow(1.15f, io.MouseWheel), 0.3f, 2.5f);
    const float nz = view.zoom * s;
    view.pan = glm::vec2((io.MousePos.x - origin.x) / nz, (io.MousePos.y - origin.y) / nz) - under;
  }
  if (ImGui::IsItemActive() &&
      (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)))
    view.pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y) / z;

  draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
  draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 28, 32, 255));
  const float grid = 32.0f * z;
  if (grid > 6.0f) {
    for (float x = std::fmod(view.pan.x * z, grid); x < size.x; x += grid)
      draw->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, origin.y + size.y), IM_COL32(40, 40, 46, 255));
    for (float y = std::fmod(view.pan.y * z, grid); y < size.y; y += grid)
      draw->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(origin.x + size.x, origin.y + y), IM_COL32(40, 40, 46, 255));
  }

  // Where the ports are
  const auto inputPin = [&](const ShaderGraphNode &node, int port) {
    return toScreen(node.position + glm::vec2(0.0f, kHeader + kRow * (port + 0.5f)));
  };
  const auto outputPin = [&](const ShaderGraphNode &node, int port) {
    return toScreen(node.position + glm::vec2(kNodeWidth, kHeader + kRow * (port + 0.5f)));
  };
  const float pickRadius = std::max(kPinRadius * z * 1.6f, 6.0f);
  struct Pin {
    int node = 0, port = -1;
    bool output = false;
  };
  Pin hoveredPin;
  int hoveredNode = 0;
  for (const ShaderGraphNode &node : graph.nodes) {
    const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
    if (!spec)
      continue;
    const ImVec2 a = toScreen(node.position);
    const ImVec2 b = toScreen(node.position + glm::vec2(kNodeWidth, kHeader + kRow * rowsOf(*spec) + 6.0f));
    if (io.MousePos.x >= a.x && io.MousePos.x <= b.x && io.MousePos.y >= a.y && io.MousePos.y <= b.y)
      hoveredNode = node.id;
    const auto near = [&](ImVec2 p) {
      const float dx = io.MousePos.x - p.x, dy = io.MousePos.y - p.y;
      return dx * dx + dy * dy <= pickRadius * pickRadius;
    };
    for (size_t i = 0; i < spec->inputs.size(); ++i)
      if (near(inputPin(node, static_cast<int>(i))))
        hoveredPin = {node.id, static_cast<int>(i), false};
    for (size_t i = 0; i < spec->outputs.size(); ++i)
      if (near(outputPin(node, static_cast<int>(i))))
        hoveredPin = {node.id, static_cast<int>(i), true};
  }
  if (!hovered) {
    hoveredPin = Pin();
    hoveredNode = 0;
  }

  // Links: a curve from the output to the input, in the color of the value's width
  const auto curve = [&](ImVec2 from, ImVec2 to, ImU32 color) {
    const float bend = std::max(40.0f * z, std::abs(to.x - from.x) * 0.5f);
    draw->AddBezierCubic(from, ImVec2(from.x + bend, from.y), ImVec2(to.x - bend, to.y), to, color,
                         std::max(1.5f, 2.5f * z));
  };
  for (const ShaderGraphLink &link : graph.links) {
    const ShaderGraphNode *from = graph.find(link.fromNode);
    const ShaderGraphNode *to = graph.find(link.toNode);
    if (from && to)
      curve(outputPin(*from, link.fromPort), inputPin(*to, link.toPort),
            sizeColor(shaderGraphOutputSize(graph, *from, link.fromPort)));
  }

  // Nodes
  const float fontSize = ImGui::GetFontSize() * std::clamp(view.zoom, 0.5f, 1.6f);
  ImFont *font = ImGui::GetFont();
  for (const ShaderGraphNode &node : graph.nodes) {
    const ShaderGraphSpec *spec = shaderGraphSpec(node.kind);
    if (!spec)
      continue;
    const ImVec2 a = toScreen(node.position);
    const ImVec2 b = toScreen(node.position + glm::vec2(kNodeWidth, kHeader + kRow * rowsOf(*spec) + 6.0f));
    const float rounding = 6.0f * z;
    draw->AddRectFilled(a, b, IM_COL32(48, 48, 54, 245), rounding);
    draw->AddRectFilled(a, ImVec2(b.x, a.y + kHeader * z), categoryColor(spec->category), rounding,
                        ImDrawFlags_RoundCornersTop);
    const bool error = node.id == view.errorNode && !view.error.empty();
    const ImU32 border = error                      ? IM_COL32(255, 90, 80, 255)
                         : node.id == view.selected ? IM_COL32(240, 240, 240, 255)
                                                    : IM_COL32(20, 20, 24, 255);
    draw->AddRect(a, b, border, rounding, 0, error || node.id == view.selected ? 2.0f : 1.0f);
    if (view.zoom >= 0.45f) {
      draw->AddText(font, fontSize, ImVec2(a.x + 6.0f * z, a.y + (kHeader * z - fontSize) * 0.5f),
                    IM_COL32(240, 240, 240, 255), nodeTitle(node, *spec).c_str());
      for (size_t i = 0; i < spec->inputs.size(); ++i) {
        const ImVec2 pin = inputPin(node, static_cast<int>(i));
        std::string label = spec->inputs[i].name;
        if (!graph.linkInto(node.id, static_cast<int>(i)) && label != "UV") {
          const int portSize = spec->inputs[i].size == 0 ? 1 : spec->inputs[i].size;
          label += "  " + valueText(i < node.inputs.size() ? node.inputs[i] : spec->inputs[i].value, portSize);
        }
        draw->AddText(font, fontSize * 0.9f, ImVec2(pin.x + 9.0f * z, pin.y - fontSize * 0.45f),
                      IM_COL32(210, 210, 210, 255), label.c_str());
      }
      for (size_t i = 0; i < spec->outputs.size(); ++i) {
        const ImVec2 pin = outputPin(node, static_cast<int>(i));
        const char *label = spec->outputs[i].name;
        const float width = font->CalcTextSizeA(fontSize * 0.9f, FLT_MAX, 0.0f, label).x;
        draw->AddText(font, fontSize * 0.9f, ImVec2(pin.x - 9.0f * z - width, pin.y - fontSize * 0.45f),
                      IM_COL32(210, 210, 210, 255), label);
      }
    }
    for (size_t i = 0; i < spec->inputs.size(); ++i) {
      const bool linked = graph.linkInto(node.id, static_cast<int>(i)) != nullptr;
      const int portSize = spec->inputs[i].size == 0 ? 1 : spec->inputs[i].size;
      const ImVec2 pin = inputPin(node, static_cast<int>(i));
      if (linked)
        draw->AddCircleFilled(pin, kPinRadius * z, sizeColor(portSize));
      else
        draw->AddCircle(pin, kPinRadius * z, sizeColor(portSize), 0, 1.5f);
    }
    for (size_t i = 0; i < spec->outputs.size(); ++i)
      draw->AddCircleFilled(outputPin(node, static_cast<int>(i)), kPinRadius * z,
                            sizeColor(shaderGraphOutputSize(graph, node, static_cast<int>(i))));
  }
  if (hoveredPin.node) {
    const ShaderGraphNode *node = graph.find(hoveredPin.node);
    if (node)
      draw->AddCircle(hoveredPin.output ? outputPin(*node, hoveredPin.port) : inputPin(*node, hoveredPin.port),
                      kPinRadius * z + 3.0f, IM_COL32(255, 255, 255, 200), 0, 1.5f);
  }

  // Clicks: a port starts a link (a linked input picks its link up), a node selects and starts a move
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (hoveredPin.node) {
      view.selected = hoveredPin.node;
      if (hoveredPin.output) {
        view.dragNode = hoveredPin.node;
        view.dragPort = hoveredPin.port;
        view.dragFromOutput = true;
      } else if (const ShaderGraphLink *link = graph.linkInto(hoveredPin.node, hoveredPin.port)) {
        view.dragNode = link->fromNode;
        view.dragPort = link->fromPort;
        view.dragFromOutput = true;
        graph.disconnect(hoveredPin.node, hoveredPin.port);
      } else {
        view.dragNode = hoveredPin.node;
        view.dragPort = hoveredPin.port;
        view.dragFromOutput = false;
      }
    } else if (hoveredNode) {
      view.selected = hoveredNode;
      view.movingNode = true;
      // The node goes to the top of the drawing order
      auto it = std::find_if(graph.nodes.begin(), graph.nodes.end(),
                             [&](const ShaderGraphNode &n) { return n.id == hoveredNode; });
      if (it != graph.nodes.end())
        std::rotate(it, it + 1, graph.nodes.end());
    } else {
      view.selected = 0;
    }
  }
  if (view.movingNode) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ShaderGraphNode *node = graph.find(view.selected))
        node->position += glm::vec2(io.MouseDelta.x, io.MouseDelta.y) / z;
    } else {
      view.movingNode = false;
    }
  }
  if (view.dragPort >= 0) {
    const ShaderGraphNode *node = graph.find(view.dragNode);
    if (!node) {
      view.dragPort = -1;
    } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const ImVec2 pin = view.dragFromOutput ? outputPin(*node, view.dragPort) : inputPin(*node, view.dragPort);
      if (view.dragFromOutput)
        curve(pin, io.MousePos, IM_COL32(255, 255, 255, 200));
      else
        curve(io.MousePos, pin, IM_COL32(255, 255, 255, 200));
    } else {
      // Let go: on a port of the other side links them; on empty canvas offers the Add menu, linked
      if (hoveredPin.node && hoveredPin.output != view.dragFromOutput) {
        if (view.dragFromOutput)
          graph.connect(view.dragNode, view.dragPort, hoveredPin.node, hoveredPin.port);
        else
          graph.connect(hoveredPin.node, hoveredPin.port, view.dragNode, view.dragPort);
      } else if (!hoveredPin.node && !hoveredNode && hovered) {
        view.addAt = toGraph(io.MousePos);
        view.addNode = view.dragNode;
        view.addPort = view.dragPort;
        view.addFromOutput = view.dragFromOutput;
        view.search[0] = '\0';
        ImGui::OpenPopup("##addNode");
      }
      view.dragPort = -1;
    }
  }

  // Right click without a drag: on a node its menu, elsewhere the Add menu
  if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
      ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x +
              ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y * ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).y <
          16.0f) {
    if (hoveredNode) {
      view.selected = hoveredNode;
      ImGui::OpenPopup("##nodeMenu");
    } else {
      view.addAt = toGraph(io.MousePos);
      view.addPort = -1;
      view.search[0] = '\0';
      ImGui::OpenPopup("##addNode");
    }
  }
  if (m_shaderGraphKeys && !io.WantTextInput && view.selected &&
      (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
    graph.remove(view.selected);
    if (!graph.find(view.selected))
      view.selected = 0;
  }
  draw->PopClipRect();

  if (ImGui::BeginPopup("##nodeMenu")) {
    const ShaderGraphNode *node = graph.find(view.selected);
    if (node && node->kind != "output") {
      if (ImGui::MenuItem("Duplicate")) {
        const ShaderGraphNode copy = *node;
        const int id = graph.add(copy.kind, copy.position + glm::vec2(24.0f));
        if (ShaderGraphNode *made = graph.find(id)) {
          const std::string name = made->name; // a free name for parameters and textures
          made->inputs = copy.inputs;
          made->value = copy.value;
          made->option = copy.option;
          made->name = name;
          view.selected = id;
        }
      }
      if (ImGui::MenuItem("Delete", "Del")) {
        graph.remove(view.selected);
        view.selected = 0;
      }
    } else {
      ImGui::TextDisabled("The output node stays");
    }
    ImGui::EndPopup();
  }

  if (ImGui::BeginPopup("##addNode")) {
    if (ImGui::IsWindowAppearing())
      ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(ui(180.0f));
    ImGui::InputTextWithHint("##search", "Search", view.search, sizeof(view.search));
    std::string query = view.search;
    std::transform(query.begin(), query.end(), query.begin(), [](unsigned char c) { return std::tolower(c); });
    std::string chosen;
    const auto offer = [&](const ShaderGraphSpec &spec) {
      if (ImGui::MenuItem(spec.title))
        chosen = spec.kind;
      if (ImGui::IsItemHovered() && spec.help[0])
        ImGui::SetTooltip("%s", spec.help);
    };
    if (query.empty()) {
      for (const char *category : {"Input", "Math", "Vector", "UV", "Effect"})
        if (ImGui::BeginMenu(category)) {
          for (const ShaderGraphSpec &spec : shaderGraphSpecs())
            if (std::string(spec.category) == category)
              offer(spec);
          ImGui::EndMenu();
        }
    } else {
      for (const ShaderGraphSpec &spec : shaderGraphSpecs()) {
        std::string title = spec.title;
        std::transform(title.begin(), title.end(), title.begin(), [](unsigned char c) { return std::tolower(c); });
        if (std::string(spec.kind) != "output" && title.find(query) != std::string::npos)
          offer(spec);
      }
    }
    if (!chosen.empty()) {
      const int id = graph.add(chosen, view.addAt);
      view.selected = id;
      // Linked to the port the link was dropped from: its first input (or output) of the other side
      const ShaderGraphSpec *spec = shaderGraphSpec(chosen);
      if (id && spec && view.addPort >= 0) {
        if (view.addFromOutput && !spec->inputs.empty())
          graph.connect(view.addNode, view.addPort, id, 0);
        else if (!view.addFromOutput && !spec->outputs.empty())
          graph.connect(id, 0, view.addNode, view.addPort);
      }
      view.addPort = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void EditorUISystem::renderShaderGraphSidebar(Engine &engine, SystemManager &systemManager,
                                              ComponentManager &componentManager) {
  ShaderGraphView &view = m_shaderGraph;
  ShaderGraph &graph = view.graph;

  // The selected node's fields
  if (ShaderGraphNode *node = graph.find(view.selected)) {
    const ShaderGraphSpec *spec = shaderGraphSpec(node->kind);
    ImGui::SeparatorText(spec ? spec->title : node->kind.c_str());
    if (spec && spec->help[0])
      ImGui::TextWrapped("%s", spec->help);
    ImGui::PushItemWidth(-ui(70.0f));
    if (node->kind == "parameter" || node->kind == "texture") {
      std::string name = node->name;
      if (ImGui::InputText("Name", &name))
        node->name = name;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The uniform's name: the material sets it in the inspector");
    }
    if (node->kind == "parameter") {
      const char *types[] = {"Float", "Vector 2", "Vector 3", "Color"};
      ImGui::Combo("Type", &node->option, types, 4);
      const int size = node->option == 0 ? 1 : node->option + 1;
      editValue("Default", node->value, size, node->option == static_cast<int>(ShaderGraphParamType::Color));
    } else if (node->kind == "float" || node->kind == "vector2" || node->kind == "vector3") {
      editValue("Value", node->value, node->kind == "float" ? 1 : node->kind == "vector2" ? 2 : 3, false);
    } else if (node->kind == "color") {
      editValue("Color", node->value, 4, true);
    }
    if (spec)
      for (size_t i = 0; i < spec->inputs.size(); ++i) {
        if (graph.linkInto(node->id, static_cast<int>(i)) || std::string(spec->inputs[i].name) == "UV")
          continue;
        if (node->inputs.size() <= i)
          node->inputs.resize(spec->inputs.size(), glm::vec4(0.0f));
        const int size = spec->inputs[i].size == 0 ? 1 : spec->inputs[i].size;
        ImGui::PushID(static_cast<int>(i));
        editValue(spec->inputs[i].name, node->inputs[i], size, isColorPort(*node, static_cast<int>(i)));
        ImGui::PopID();
      }
    if (node->kind == "output")
      ImGui::TextDisabled(
          "Inputs not linked keep the material's values\n(the numbers here are what a link would replace).");
    ImGui::PopItemWidth();
  } else {
    ImGui::SeparatorText("Graph");
    ImGui::TextWrapped("Right-click the canvas to add a node; drag between ports to link them.");
  }

  ImGui::SeparatorText("Settings");
  ImGui::Checkbox("Transparent (blend)", &graph.blend);
  ImGui::Checkbox("Cast shadows", &graph.castShadows);

  // The preview: the selected entity's material when it uses this graph (its textures and values), else a plain one
  ImGui::SeparatorText("Preview");
  auto &resources = systemManager.getSystem<ResourceSystem>();
  uint32_t material = 0;
  if (selectedEntity != -1)
    if (const Model *model = componentManager.tryGet<Model>(selectedEntity))
      for (uint32_t handle : model->materialHandles)
        if (resources.hasMaterial(handle) &&
            ResourceSystem::canonicalShaderPath(resources.getMaterial(handle).getShaderPath()) == view.asset) {
          material = handle;
          break;
        }
  if (!material) {
    if (!view.previewMaterial || !resources.hasMaterial(view.previewMaterial) ||
        resources.getMaterial(view.previewMaterial).getShaderPath() != view.asset) {
      view.previewMaterial = resources.createMaterial(resources.getMaterial(0).getShaderHandle());
      resources.getMaterial(view.previewMaterial).setShaderPath(view.asset);
      resources.refreshMaterialShader(view.previewMaterial);
    }
    material = view.previewMaterial;
  }
  if (!m_materialPreview)
    m_materialPreview = std::make_unique<MaterialPreview>();
  const bool moves = view.usesTime;
  const GLuint texture = m_materialPreview->request(material, moves);
  const float side = std::min(ImGui::GetContentRegionAvail().x, ui(220.0f));
  if (texture)
    ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(side, side), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
  else
    ImGui::Dummy(ImVec2(side, side));
  ImGui::TextDisabled(material == view.previewMaterial ? "Default values" : "The selected entity's material");

  if (ImGui::CollapsingHeader("Generated GLSL")) {
    std::string code = view.code.empty() ? view.error : view.code;
    ImGui::InputTextMultiline("##code", &code, ImVec2(-1.0f, ui(220.0f)), ImGuiInputTextFlags_ReadOnly);
  }
  (void)engine;
}
