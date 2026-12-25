// The editor's Behavior Tree window: see behaviorWindow.h.
//
// Canvas: click selects, drag moves a node with what is under it (onto the middle of another to go under it, onto its
// upper or lower edge to go before or after it), the + of a node adds a child, right click has the menu, wheel zooms,
// middle or right drag pans. Delete removes, the arrows walk through the tree, Ctrl+Up and Ctrl+Down reorder, F fits.

#include "editor/behaviorWindow.h"

#include "components/animationStateMachine.h"
#include "components/behavior.h"
#include "components/tags.h"
#include "editor/assetBrowser.h"
#include "editor/assetHistory.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/jsonFile.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationSystem.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <imgui/imgui_stdlib.h>
#include <set>
#include <utility>

namespace fs = std::filesystem;

namespace {
constexpr const char *kTitle = "Behavior Tree";
constexpr const char *kSuffix = ".behavior.json";
// At zoom 1
constexpr float kWidth = 210.0f;
constexpr float kTitleHeight = 22.0f;
constexpr float kLine = 19.0f;
constexpr float kBetween = 70.0f; // a node and its children
constexpr float kApart = 14.0f;   // two nodes one under the other
constexpr float kPlus = 8.0f;     // half the size of the +
constexpr float kClick = 4.0f;    // pixels the mouse moves in a click

constexpr ImU32 kGreen = IM_COL32(90, 200, 110, 255);
constexpr ImU32 kRed = IM_COL32(215, 90, 80, 255);
constexpr ImU32 kGray = IM_COL32(110, 110, 118, 255);
constexpr ImU32 kChosen = IM_COL32(240, 240, 240, 255);

// Something that runs from the start: goes after the player when it sees them, else waits
constexpr const char *kNewTree = R"({
  "format": "keep-behavior",
  "root": {
    "type": "selector",
    "children": [
      {
        "type": "sequence",
        "note": "Goes after the player",
        "children": [
          {
            "type": "see",
            "target": "player",
            "remember": 2
          },
          {
            "type": "move",
            "target": "player"
          }
        ]
      },
      {
        "type": "wait"
      }
    ]
  }
}
)";

const char *categoryName(BehaviorCategory category) {
  switch (category) {
  case BehaviorCategory::Flow:
    return "Flow";
  case BehaviorCategory::Modifier:
    return "Modifiers";
  case BehaviorCategory::Check:
    return "Checks";
  case BehaviorCategory::Action:
    break;
  }
  return "Actions";
}

ImU32 categoryColor(BehaviorCategory category) {
  switch (category) {
  case BehaviorCategory::Flow:
    return IM_COL32(70, 105, 160, 255);
  case BehaviorCategory::Modifier:
    return IM_COL32(120, 90, 150, 255);
  case BehaviorCategory::Check:
    return IM_COL32(160, 120, 50, 255);
  case BehaviorCategory::Action:
    break;
  }
  return IM_COL32(55, 125, 100, 255);
}

ImVec2 im(glm::vec2 point) { return {point.x, point.y}; }

// The types there are, by category, those that `fits` leaves; the one chosen
const BehaviorType *typeMenu(const std::function<bool(const BehaviorType &)> &fits) {
  const BehaviorType *chosen = nullptr;
  for (const BehaviorCategory category :
       {BehaviorCategory::Flow, BehaviorCategory::Modifier, BehaviorCategory::Check, BehaviorCategory::Action}) {
    const std::vector<BehaviorType> &types = behaviorTypes();
    if (std::none_of(types.begin(), types.end(),
                     [&](const BehaviorType &type) { return type.category == category && fits(type); }) ||
        !ImGui::BeginMenu(categoryName(category)))
      continue;
    for (const BehaviorType &type : types) {
      if (type.category != category || !fits(type))
        continue;
      if (ImGui::MenuItem(type.label))
        chosen = &type;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", type.description);
    }
    ImGui::EndMenu();
  }
  return chosen;
}

std::string nameOf(Engine &engine, Entity entity) {
  const GameEntity handle = engine.entity(entity);
  return (handle.name().empty() ? std::string("Entity") : handle.name()) + " (" + std::to_string(entity) + ")";
}

// A value of a memory and what kind it is, which `nothing` may be too; true when it changed
bool editValue(nlohmann::json &value, bool nothing) {
  static const char *const kinds[] = {"nothing", "yes / no", "number", "text", "place"};
  static const nlohmann::json starts[] = {nullptr, true, 0, "", nlohmann::json::array({0, 0, 0})};
  const int kind = value.is_boolean() ? 1 : value.is_number() ? 2 : value.is_string() ? 3 : value.is_array() ? 4 : 0;
  const auto rounded = [](float number) { return std::round(static_cast<double>(number) * 1.0e4) / 1.0e4; };
  const float whole = ImGui::CalcItemWidth();
  bool changed = false;
  ImGui::SetNextItemWidth(whole * 0.42f);
  if (ImGui::BeginCombo("##kind", kinds[kind])) {
    for (int i = nothing ? 0 : 1; i < 5; ++i)
      if (ImGui::Selectable(kinds[i], i == kind) && i != kind) {
        value = starts[i];
        changed = true;
      }
    ImGui::EndCombo();
  }
  if (changed || kind == 0)
    return changed;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(whole * 0.58f - ImGui::GetStyle().ItemSpacing.x);
  if (kind == 1) {
    bool flag = value.get<bool>();
    changed = ImGui::Checkbox("##flag", &flag);
    if (changed)
      value = flag;
  } else if (kind == 2) {
    float number = value.get<float>();
    changed = ImGui::DragFloat("##number", &number, 0.05f, 0.0f, 0.0f, "%.6g");
    if (changed)
      value = rounded(number);
  } else if (kind == 3) {
    auto text = value.get<std::string>();
    changed = ImGui::InputText("##text", &text);
    if (changed)
      value = text;
  } else {
    glm::vec3 place(0.0f);
    for (int i = 0; i < 3 && i < static_cast<int>(value.size()); ++i)
      place[i] = value[static_cast<size_t>(i)].is_number() ? value[static_cast<size_t>(i)].get<float>() : 0.0f;
    changed = ImGui::DragFloat3("##place", &place.x, 0.05f, 0.0f, 0.0f, "%.4g");
    if (changed)
      value = {rounded(place.x), rounded(place.y), rounded(place.z)};
  }
  return changed;
}

void drawText(float size, glm::vec2 at, ImU32 color, const std::string &text, float width) {
  if (size < 5.0f) // too small to read
    return;
  ImDrawList *draw = ImGui::GetWindowDrawList();
  ImFont *font = ImGui::GetFont();
  std::string shown = text;
  if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, shown.c_str()).x > width) {
    while (!shown.empty() && font->CalcTextSizeA(size, FLT_MAX, 0.0f, (shown + "...").c_str()).x > width) {
      do // a whole character, which may be several bytes
        shown.pop_back();
      while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80);
      if (!shown.empty() && static_cast<unsigned char>(shown.back()) >= 0xC0)
        shown.pop_back();
    }
    shown += "...";
  }
  draw->AddText(font, size, im(at), color, shown.c_str());
}
} // namespace

// --- The file --------------------------------------------------------------------------------------------------------

std::string BehaviorWindow::createFile(const std::string &folder) {
  const fs::path dir = fs::u8path(EngineConfig::resolveAsset(folder.empty() ? "." : folder));
  for (int n = 1; n < 1000; ++n) {
    const std::string name = (n == 1 ? "New Behavior" : "New Behavior " + std::to_string(n)) + kSuffix;
    std::error_code ec;
    if (fs::exists(dir / fs::u8path(name), ec))
      continue;
    if (!JsonFile::writeText((dir / fs::u8path(name)).u8string(), kNewTree))
      return {};
    return folder.empty() ? name : (fs::u8path(folder) / fs::u8path(name)).generic_u8string();
  }
  return {};
}

bool BehaviorWindow::load(Engine &engine, const std::string &asset) {
  BehaviorDocument document;
  std::string error;
  if (!document.open(asset, error)) {
    m_editor.setStatus(error, true);
    return false;
  }
  const bool same = m_document.isOpen() && m_document.asset() == asset;
  if (m_document.isOpen())
    close(engine);
  m_document = std::move(document);
  m_before = m_document.state();
  m_beforeRevision = m_document.revision();
  m_sent = m_laidOut = 0;
  m_shown = m_focus = true;
  m_changedOnDisk = false;
  m_pressed = -1;
  m_dragging = false;
  if (!same) {
    m_fit = Fit::Readable;
    m_watched = -1;
  }
  return true;
}

void BehaviorWindow::open(Engine &engine, const std::string &asset) {
  if (m_document.isOpen() && m_document.asset() == asset) {
    m_shown = m_focus = true;
  } else if (m_document.dirty()) {
    m_ask = Ask::Open;
    m_next = asset;
    m_shown = true;
  } else {
    load(engine, asset);
  }
}

void BehaviorWindow::close(Engine &engine) {
  if (m_document.dirty()) // what runs goes back to the file
    engine.getSystemManager().getSystem<BehaviorSystem>().reload(m_document.asset());
  m_history.removeKind("behavior");
  m_document.close();
  m_shown = m_keys = false;
  m_views.clear();
}

void BehaviorWindow::toggle(Engine &engine) {
  if (!m_shown)
    m_shown = m_focus = true;
  else if (m_document.dirty())
    m_ask = Ask::Close;
  else
    close(engine);
}

bool BehaviorWindow::save(Engine &engine) {
  if (!m_document.isOpen())
    return false;
  std::string error;
  if (!m_document.save(error)) {
    m_editor.setStatus(error, true);
    return false;
  }
  m_changedOnDisk = false;
  engine.getSystemManager().getSystem<BehaviorSystem>().setSource(m_document.asset(), m_document.data());
  const size_t problems = m_document.problems().size();
  m_editor.setStatus("Saved " + m_document.asset() +
                         (problems ? " (it does not run: " + std::to_string(problems) + " problem(s))" : ""),
                     problems > 0);
  return true;
}

// Another program's version of the file is shown at once, or offered when there are edits
void BehaviorWindow::watchFile(Engine &) {
  const double now = ImGui::GetTime();
  if (now - m_lookedAt < 0.5 || m_dragging)
    return;
  m_lookedAt = now;
  m_changedOnDisk = m_document.changedOnDisk();
  if (!m_changedOnDisk || m_document.dirty())
    return;
  const int selected = m_document.selected();
  if (std::string error; !m_document.open(m_document.asset(), error))
    return; // half written: again in a moment
  m_document.select(selected);
  m_history.removeKind("behavior"); // its steps are of the tree from before
  m_before = m_document.state();
  m_beforeRevision = m_document.revision();
  m_laidOut = 0;
  m_changedOnDisk = false;
}

void BehaviorWindow::send(Engine &engine) {
  // A name being typed is not one yet
  if (m_sent == m_document.revision() || !m_document.problems().empty() || ImGui::GetIO().WantTextInput)
    return;
  m_sent = m_document.revision();
  engine.getSystemManager().getSystem<BehaviorSystem>().setSource(m_document.asset(), m_document.data());
}

void BehaviorWindow::watchCharacter(Engine &engine) {
  auto &system = engine.getSystemManager().getSystem<BehaviorSystem>();
  const std::vector<Entity> running = system.running(m_document.asset());
  const auto runs = [&](Entity entity) { return std::find(running.begin(), running.end(), entity) != running.end(); };
  const Entity selected = m_editor.selectedEntity;
  if ((selected != m_lastSelected && runs(selected)) || (m_watched == -1 && runs(selected)))
    m_watched = selected;
  m_lastSelected = selected;
  if (!runs(m_watched))
    m_watched = running.empty() ? -1 : running.front();
  m_views.clear();
  if (m_watched != -1)
    m_views = system.view(m_watched, m_document.asset());
  if (m_views.size() != m_document.nodes().size()) // it runs the last version that had no problems
    m_views.clear();
}

void BehaviorWindow::drawDialogs(Engine &engine) {
  constexpr const char *kUnsaved = "Unsaved behavior tree";
  if (m_ask != Ask::None && !ImGui::IsPopupOpen(kUnsaved))
    ImGui::OpenPopup(kUnsaved);
  if (!ImGui::BeginPopupModal(kUnsaved, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  ImGui::Text("%s has changes that are not saved.", m_document.asset().c_str());
  const auto go = [&]() {
    const Ask ask = std::exchange(m_ask, Ask::None);
    ImGui::CloseCurrentPopup();
    if (ask == Ask::Close)
      close(engine);
    else
      load(engine, std::string(m_next));
  };
  if (ImGui::Button("Save") && save(engine))
    go();
  ImGui::SameLine();
  if (ImGui::Button("Don't save"))
    go();
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_ask = Ask::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// --- The window ------------------------------------------------------------------------------------------------------

void BehaviorWindow::draw(Engine &engine, float uiScale) {
  m_uiScale = uiScale;
  m_keys = false;
  if (!m_shown && m_ask == Ask::None)
    return;
  if (std::exchange(m_focus, false))
    ImGui::SetNextWindowFocus();
  ImGui::SetNextWindowSize(ImVec2(ui(1000.0f), ui(560.0f)), ImGuiCond_FirstUseEver);
  bool open = true;
  const bool visible = ImGui::Begin(kTitle, &open);
  if (!open) {
    if (m_document.dirty())
      m_ask = Ask::Close;
    else
      close(engine);
  }
  if (!visible || !m_document.isOpen()) {
    if (visible)
      ImGui::TextDisabled("Double-click a .behavior.json in Assets, or Create > Behavior Tree there.");
    else if (m_document.isOpen())
      send(engine); // an undo changes it behind another tab too
    drawDialogs(engine);
    ImGui::End();
    return;
  }
  watchFile(engine);
  if (!m_history.editing() && m_beforeRevision != m_document.revision()) {
    m_before = m_document.state();
    m_beforeRevision = m_document.revision();
  }

  drawToolbar(engine);
  if (m_document.isOpen()) {
    watchCharacter(engine);
    const float side = std::clamp(ImGui::GetContentRegionAvail().x * 0.3f, ui(260.0f), ui(380.0f));
    ImGui::BeginChild(
        "##behaviorCanvas",
        ImVec2(std::max(ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x, ui(80.0f)), 0.0f),
        ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawCanvas(engine);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##behaviorSide", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    if (m_document.isOpen()) // a double click may have opened another
      drawInspector(engine);
    ImGui::EndChild();
    pressKeys();
    send(engine);
  }

  // One undo step for what this frame changed (closed by commitAssetEdit once nothing is held)
  if (!m_history.editing() && m_document.revision() != m_beforeRevision && !(m_document.state() == m_before)) {
    AssetHistory::Step step;
    step.kind = "behavior";
    step.asset = m_document.asset();
    step.before = m_before;
    m_history.beginEdit(step);
  }
  drawDialogs(engine);
  ImGui::End();
}

void BehaviorWindow::drawToolbar(Engine &engine) {
  const bool dirty = m_document.dirty();
  ImGui::AlignTextToFramePadding();
  ImGui::Text("%s%s", m_document.asset().c_str(), dirty ? " *" : "");
  ImGui::SameLine();
  if (ImGui::Button("Save") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                                ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)))
    save(engine);
  ImGui::SameLine();
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button("Revert"))
    load(engine, std::string(m_document.asset()));
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Open as text"))
    openInEditor(EngineConfig::resolveAsset(m_document.asset()));
  ImGui::SameLine();
  if (ImGui::Button("Fit"))
    m_fit = Fit::Whole;
  const std::vector<Entity> running = engine.getSystemManager().getSystem<BehaviorSystem>().running(m_document.asset());
  if (!running.empty()) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ui(170.0f));
    if (ImGui::BeginCombo("##watched", m_watched == -1 ? "" : nameOf(engine, m_watched).c_str())) {
      for (Entity entity : running)
        if (ImGui::Selectable(nameOf(engine, entity).c_str(), entity == m_watched))
          m_watched = entity;
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Whose place in the tree is shown. Selecting a character that runs it shows that one.");
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &m_follow);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Keeps the active node in sight, until you click, drag or zoom the canvas");
  }
  if (m_changedOnDisk) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "Changed by another program");
    ImGui::SameLine();
    if (ImGui::Button("Reload"))
      load(engine, std::string(m_document.asset()));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Reads the file again, without the edits not saved here. Save keeps these instead.");
  }
  if (!m_document.problems().empty()) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%d problem(s)%s",
                       static_cast<int>(m_document.problems().size()),
                       running.empty() ? "" : ": the last version without any runs");
    if (ImGui::IsItemClicked() && m_document.has(m_document.problems().front().node)) {
      m_document.select(m_document.problems().front().node);
      m_reveal = true;
    }
    if (ImGui::IsItemHovered()) {
      std::string all = "Click to go to the first:";
      for (const BehaviorProblem &problem : m_document.problems()) {
        const BehaviorType *type =
            m_document.has(problem.node) ? m_document.nodes()[static_cast<size_t>(problem.node)].type : nullptr;
        all += std::string("\n") + (type ? type->label : "The tree") + ": " + problem.text;
      }
      ImGui::SetTooltip("%s", all.c_str());
    }
  }
}

// --- The canvas ------------------------------------------------------------------------------------------------------

float BehaviorWindow::heightOf(int node) const {
  const bool note = !m_document.field(node, "note").is_null();
  const BehaviorType *type = m_document.nodes()[static_cast<size_t>(node)].type;
  const bool summary = type && !describeBehaviorNode(m_document.json(node)).empty();
  return kTitleHeight + kLine * static_cast<float>(note + summary) + 5.0f;
}

// Beside its first child, with the others below: the root is in the corner where reading begins
float BehaviorWindow::place(int node, float x, float top) {
  m_places[static_cast<size_t>(node)] = {x, top};
  float bottom = top;
  for (int child : m_document.nodes()[static_cast<size_t>(node)].children)
    bottom = place(child, x + kWidth + kBetween, bottom) + kApart;
  return std::max(bottom - kApart, top + heightOf(node));
}

void BehaviorWindow::layOut() {
  if (m_laidOut == m_document.revision() && m_places.size() == m_document.nodes().size())
    return;
  m_laidOut = m_document.revision();
  m_places.assign(m_document.nodes().size(), glm::vec2(0.0f));
  place(0, 0.0f, 0.0f);
}

glm::vec2 BehaviorWindow::onScreen(int node) const {
  return toScreen(m_places[static_cast<size_t>(node)] + glm::vec2(kWidth, heightOf(node)) * 0.5f);
}

glm::vec2 BehaviorWindow::plusOnScreen(int node) const {
  return toScreen(m_places[static_cast<size_t>(node)] + glm::vec2(kWidth + kPlus * 0.5f, heightOf(node) * 0.5f));
}

int BehaviorWindow::nodeAt(glm::vec2 point) const {
  for (size_t i = 0; i < m_places.size(); ++i) {
    const glm::vec2 low = toScreen(m_places[i]);
    const glm::vec2 high = toScreen(m_places[i] + glm::vec2(kWidth, heightOf(static_cast<int>(i))));
    if (point.x >= low.x && point.x <= high.x && point.y >= low.y && point.y <= high.y)
      return static_cast<int>(i);
  }
  return -1;
}

void BehaviorWindow::drawLinks() {
  ImDrawList *draw = ImGui::GetWindowDrawList();
  for (size_t i = 0; i < m_places.size(); ++i) {
    const glm::vec2 from = toScreen(m_places[i] + glm::vec2(kWidth, heightOf(static_cast<int>(i)) * 0.5f));
    for (int child : m_document.nodes()[i].children) {
      const glm::vec2 to = toScreen(m_places[static_cast<size_t>(child)] + glm::vec2(0.0f, heightOf(child) * 0.5f));
      const bool running = !m_views.empty() && m_views[static_cast<size_t>(child)].running;
      const float bend = kBetween * 0.5f * m_scale;
      draw->AddBezierCubic(im(from), ImVec2(from.x + bend, from.y), ImVec2(to.x - bend, to.y), im(to),
                           running ? kGreen : kGray, std::max(1.0f, (running ? 3.0f : 1.6f) * m_scale));
    }
  }
}

void BehaviorWindow::drawNode(int node, bool hovered) {
  ImDrawList *draw = ImGui::GetWindowDrawList();
  const BehaviorDocument::Json &json = m_document.json(node);
  const BehaviorType *type = m_document.nodes()[static_cast<size_t>(node)].type;
  const glm::vec2 corner = m_places[static_cast<size_t>(node)];
  const glm::vec2 low = toScreen(corner), high = toScreen(corner + glm::vec2(kWidth, heightOf(node)));
  const float rounding = 5.0f * m_scale, text = ImGui::GetFontSize() * m_zoom;
  const float left = low.x + 9.0f * m_scale, width = high.x - low.x - 18.0f * m_scale;
  const bool faded = m_dragging && m_document.isUnder(node, m_pressed);
  const auto shade = [&](ImU32 color) {
    return faded ? (color & ~IM_COL32_A_MASK) | (110u << IM_COL32_A_SHIFT) : color;
  };

  draw->AddRectFilled(im(low), im(high), shade(IM_COL32(48, 48, 54, 255)), rounding);
  draw->AddRectFilled(im(low), ImVec2(high.x, low.y + kTitleHeight * m_scale),
                      shade(type ? categoryColor(type->category) : kRed), rounding, ImDrawFlags_RoundCornersTop);
  float line = low.y + (kTitleHeight * m_scale - text) * 0.5f;
  drawText(text, {left, line}, shade(IM_COL32_WHITE),
           type ? type->label : "? " + json.value("type", nlohmann::ordered_json("no type")).dump(),
           width - 14.0f * m_scale);
  line = low.y + (kTitleHeight + 3.0f) * m_scale;
  if (const std::string summary = describeBehaviorNode(json); !summary.empty()) {
    drawText(text * 0.93f, {left, line}, shade(IM_COL32(225, 225, 230, 255)), summary, width);
    line += kLine * m_scale;
  }
  if (const nlohmann::json note = m_document.field(node, "note"); !note.is_null())
    drawText(text * 0.93f, {left, line}, shade(IM_COL32(150, 165, 150, 255)),
             note.is_string() ? note.get<std::string>() : note.dump(), width);

  // Where the character is: what runs has a green border, and a dot tells how each node ended last, dim after a while
  const BehaviorSystem::NodeView *view = m_views.empty() ? nullptr : &m_views[static_cast<size_t>(node)];
  if (view && view->ago >= 0.0) {
    const ImU32 color = view->running || view->status == BehaviorStatus::Success ? kGreen : kRed;
    const auto alpha = static_cast<ImU32>(view->ago < 0.5 ? 255 : 90);
    draw->AddCircleFilled(ImVec2(high.x - 11.0f * m_scale, low.y + kTitleHeight * 0.5f * m_scale), 4.5f * m_scale,
                          (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT));
  }
  const bool wrong = std::any_of(m_document.problems().begin(), m_document.problems().end(),
                                 [&](const BehaviorProblem &problem) { return problem.node == node; });
  const bool running = view && view->running, selected = m_document.selected() == node;
  if (running)
    draw->AddRect(ImVec2(low.x - 3.0f * m_scale, low.y - 3.0f * m_scale),
                  ImVec2(high.x + 3.0f * m_scale, high.y + 3.0f * m_scale), kGreen, rounding * 1.4f, 0,
                  std::max(2.0f, 2.5f * m_scale));
  draw->AddRect(im(low), im(high),
                wrong      ? kRed
                : selected ? kChosen
                : hovered  ? kGray
                           : IM_COL32(70, 70, 78, 255),
                rounding, 0, selected || wrong ? 2.0f : 1.0f);

  if ((hovered || selected) && !m_dragging && m_document.canHold(node)) {
    const glm::vec2 plus = plusOnScreen(node);
    const float half = kPlus * m_scale, arm = half * 0.55f;
    draw->AddCircleFilled(im(plus), half, IM_COL32(75, 75, 84, 255));
    draw->AddCircle(im(plus), half, kChosen);
    draw->AddLine(ImVec2(plus.x - arm, plus.y), ImVec2(plus.x + arm, plus.y), kChosen, 1.5f);
    draw->AddLine(ImVec2(plus.x, plus.y - arm), ImVec2(plus.x, plus.y + arm), kChosen, 1.5f);
  }
}

BehaviorWindow::Drop BehaviorWindow::dropAt(glm::vec2 point) const {
  const int over = nodeAt(point);
  if (over < 0 || m_document.isUnder(over, m_pressed))
    return {};
  const BehaviorDocument::Node &node = m_document.nodes()[static_cast<size_t>(over)];
  const glm::vec2 low = toScreen(m_places[static_cast<size_t>(over)]);
  const float part = (point.y - low.y) / (heightOf(over) * m_scale);
  const int from = m_document.nodes()[static_cast<size_t>(m_pressed)].parent;
  const bool beside = node.parent >= 0 && (node.parent == from || m_document.canHold(node.parent));
  const bool into = from == over || m_document.canHold(over);
  if (beside && (part < 0.3f || (!into && part < 0.5f)))
    return {node.parent, node.index, over, -1};
  if (beside && (part > 0.7f || !into))
    return {node.parent, node.index + 1, over, 1};
  return into ? Drop{over, static_cast<int>(node.children.size()), over, 0} : Drop{};
}

void BehaviorWindow::drawDrop(const Drop &drop) {
  if (drop.parent < 0)
    return;
  ImDrawList *draw = ImGui::GetWindowDrawList();
  const glm::vec2 low = toScreen(m_places[static_cast<size_t>(drop.over)]);
  const glm::vec2 high = low + glm::vec2(kWidth, heightOf(drop.over)) * m_scale;
  if (drop.side == 0) {
    draw->AddRect(im(low - 3.0f), im(high + 3.0f), kChosen, 6.0f * m_scale, 0, 3.0f);
    return;
  }
  const float y = drop.side < 0 ? low.y - kApart * 0.5f * m_scale : high.y + kApart * 0.5f * m_scale;
  draw->AddLine(ImVec2(low.x, y), ImVec2(high.x, y), kChosen, 3.0f);
}

void BehaviorWindow::drawCanvas(Engine &engine) {
  const ImVec2 corner = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
  if (room.x < 10.0f || room.y < 10.0f)
    return;
  m_origin = {corner.x, corner.y};
  m_size = {room.x, room.y};
  layOut();
  ImGui::InvisibleButton("##canvas", room,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  const bool inside = ImGui::IsItemHovered();
  m_keys = inside || ImGui::IsItemActive();
  const ImGuiIO &io = ImGui::GetIO();
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);

  if (const Fit fit = std::exchange(m_fit, Fit::None); fit != Fit::None) {
    glm::vec2 high(0.0f);
    for (size_t i = 0; i < m_places.size(); ++i)
      high = glm::max(high, m_places[i] + glm::vec2(kWidth, heightOf(static_cast<int>(i))));
    const glm::vec2 whole = high + glm::vec2(60.0f), view = m_size / ui(1.0f); // at zoom 1
    m_zoom = std::clamp(std::min(view.x / whole.x, view.y / whole.y), fit == Fit::Whole ? 0.25f : 0.75f, 1.1f);
    m_pan = view * 0.5f / m_zoom - high * 0.5f;
    if (whole.x * m_zoom > view.x + 1.0f)
      m_pan.x = 30.0f;
    if (whole.y * m_zoom > view.y + 1.0f)
      m_pan.y = 20.0f;
  }
  if (inside && io.MouseWheel != 0.0f) {
    const glm::vec2 under = (mouse - m_origin) / (m_zoom * ui(1.0f)) - m_pan;
    m_zoom = std::clamp(m_zoom * std::pow(1.15f, io.MouseWheel), 0.25f, 2.0f);
    m_pan = (mouse - m_origin) / (m_zoom * ui(1.0f)) - under;
  }
  m_scale = m_zoom * ui(1.0f);
  if (ImGui::IsItemActive() &&
      (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)))
    m_pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y) / m_scale;
  const auto reveal = [&](int node) {
    const glm::vec2 margin(20.0f), low = m_places[static_cast<size_t>(node)] + m_pan - margin;
    const glm::vec2 high = low + glm::vec2(kWidth, heightOf(node)) + margin * 2.0f;
    m_pan -= glm::min(low, glm::vec2(0.0f)) + glm::max(high - m_size / m_scale, glm::vec2(0.0f));
  };
  if (std::exchange(m_reveal, false) && m_document.has(m_document.selected()))
    reveal(m_document.selected());
  // The last of the nodes that run, the deepest of its branch. Whoever takes hold of the canvas looks elsewhere.
  if ((inside && io.MouseWheel != 0.0f) || ImGui::IsItemActive())
    m_follow = false;
  const auto active = std::find_if(m_views.rbegin(), m_views.rend(), [](const auto &view) { return view.running; });
  if (m_follow && active != m_views.rend() && m_views.size() == m_places.size())
    reveal(static_cast<int>(m_views.rend() - active) - 1);

  int hovered = inside ? nodeAt(mouse) : -1;
  int plus = -1;
  for (int each = 0; inside && each < static_cast<int>(m_places.size()); ++each) // half of it is outside its node
    if (m_document.canHold(each) && glm::distance(mouse, plusOnScreen(each)) <= (kPlus + 3.0f) * m_scale)
      plus = each;
  if (plus >= 0)
    hovered = plus;

  if (inside && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (plus >= 0) {
      m_document.select(plus);
      m_menuNode = plus;
      m_openAdd = true;
    } else {
      m_document.select(hovered);
      m_pressed = hovered;
      m_pressedAt = mouse;
      m_pressedRevision = m_document.revision();
    }
  }
  if (inside && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && m_document.has(hovered)) {
    const nlohmann::json file = m_document.field(hovered, "file");
    if (file.is_string() && !file.get<std::string>().empty()) {
      m_pressed = -1;
      open(engine, file.get<std::string>());
      return;
    }
  }
  if (inside && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
      io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < kClick * kClick) {
    m_document.select(hovered);
    m_menuNode = hovered;
    m_openMenu = hovered >= 0;
  }
  if (m_pressedRevision != m_document.revision()) { // an undo, or Delete: the number is of another node by now
    m_pressed = -1;
    m_dragging = false;
  }
  if (m_pressed > 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && glm::distance(mouse, m_pressedAt) > kClick)
    m_dragging = true;
  const Drop drop = m_dragging ? dropAt(mouse) : Drop{};
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (m_dragging && drop.parent >= 0 && m_document.move(m_pressed, drop.parent, drop.index)) {
      layOut();
      m_reveal = true;
    }
    m_dragging = false;
    m_pressed = -1;
  } else if (m_dragging && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    m_dragging = false;
    m_pressed = -1;
  }

  ImDrawList *draw = ImGui::GetWindowDrawList();
  const ImVec2 end(corner.x + room.x, corner.y + room.y);
  draw->PushClipRect(corner, end, true);
  draw->AddRectFilled(corner, end, IM_COL32(28, 28, 32, 255));
  // The move above numbered the nodes again: the views of before are of others
  if (m_views.size() != m_document.nodes().size())
    m_views.clear();
  drawLinks();
  for (int node = 0; node < static_cast<int>(m_places.size()); ++node)
    drawNode(node, node == hovered);
  if (m_dragging)
    drawDrop(drop);
  draw->PopClipRect();
  if (hovered >= 0 && plus < 0 && !m_dragging && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
    if (const BehaviorType *type = m_document.nodes()[static_cast<size_t>(hovered)].type)
      ImGui::SetTooltip("%s", type->description);
  }
  drawMenus(engine);
  layOut();
}

void BehaviorWindow::drawMenus(Engine &) {
  if (std::exchange(m_openAdd, false))
    ImGui::OpenPopup("##behaviorAdd");
  if (std::exchange(m_openMenu, false))
    ImGui::OpenPopup("##behaviorNode");
  const auto any = [](const BehaviorType &) { return true; };
  if (ImGui::BeginPopup("##behaviorAdd")) {
    ImGui::TextDisabled("Add");
    if (const BehaviorType *type = typeMenu(any); type && m_document.add(m_menuNode, -1, type->id))
      m_reveal = true;
    ImGui::EndPopup();
  }
  if (!ImGui::BeginPopup("##behaviorNode"))
    return;
  const int node = m_menuNode;
  if (!m_document.has(node)) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const BehaviorDocument::Node own = m_document.nodes()[static_cast<size_t>(node)];
  const bool root = own.parent < 0;
  bool edited = false;
  if (ImGui::BeginMenu("Add under it", m_document.canHold(node))) {
    if (const BehaviorType *type = typeMenu(any))
      edited = m_document.add(node, -1, type->id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Add after it", !root && m_document.canHold(own.parent))) {
    if (const BehaviorType *type = typeMenu(any))
      edited = m_document.add(own.parent, own.index + 1, type->id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Put it under a new")) {
    if (const BehaviorType *type = typeMenu([](const BehaviorType &each) { return each.maxChildren != 0; }))
      edited = m_document.wrap(node, type->id);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Change it to")) {
    if (const BehaviorType *type =
            typeMenu([&](const BehaviorType &each) { return m_document.canChangeType(node, each); }))
      edited = m_document.changeType(node, type->id);
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem("Copy", "Ctrl+C"))
    copy();
  if (ImGui::MenuItem("Cut", "Ctrl+X", false, !root)) {
    copy();
    edited = m_document.remove(node);
  }
  if (ImGui::MenuItem("Paste", "Ctrl+V", false, !m_copied.is_null()))
    paste(node);
  if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !root && m_document.canHold(own.parent)))
    edited = m_document.duplicate(node);
  ImGui::Separator();
  if (ImGui::MenuItem("Remove it, keeping its children", nullptr, false, m_document.canUnwrap(node)))
    edited = m_document.unwrap(node);
  if (ImGui::MenuItem("Delete", "Del", false, !root))
    edited = m_document.remove(node);
  m_reveal = m_reveal || edited;
  ImGui::EndPopup();
}

void BehaviorWindow::copy() {
  if (m_document.has(m_document.selected()))
    m_copied = m_document.json(m_document.selected());
}

// Under the node when it can hold one more, else after it
void BehaviorWindow::paste(int node) {
  if (m_copied.is_null() || !m_document.has(node))
    return;
  const BehaviorDocument::Node own = m_document.nodes()[static_cast<size_t>(node)];
  if (m_document.insert(node, -1, m_copied) || m_document.insert(own.parent, own.index + 1, m_copied))
    m_reveal = true;
}

void BehaviorWindow::pressKeys() {
  const ImGuiIO &io = ImGui::GetIO();
  const int selected = m_document.selected();
  if (!m_keys || io.WantTextInput || m_dragging || m_ask != Ask::None || !m_document.isOpen() ||
      ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    return;
  if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
    m_fit = Fit::Whole;
  if (!m_document.has(selected))
    return;
  const BehaviorDocument::Node own = m_document.nodes()[static_cast<size_t>(selected)];
  if (io.KeyCtrl) {
    bool edited = false;
    if (ImGui::IsKeyPressed(ImGuiKey_D, false)) {
      edited = m_document.duplicate(selected);
    } else if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
      copy();
    } else if (ImGui::IsKeyPressed(ImGuiKey_X, false) && own.parent >= 0) {
      copy();
      edited = m_document.remove(selected);
    } else if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
      paste(selected);
    } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && own.index > 0) {
      edited = m_document.move(selected, own.parent, own.index - 1);
    } else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && own.parent >= 0) {
      edited = m_document.move(selected, own.parent, own.index + 2);
    }
    m_reveal = m_reveal || edited;
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
    m_document.remove(selected);
    return;
  }
  int next = selected;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    next = -1;
  else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && own.parent >= 0)
    next = own.parent;
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && !own.children.empty())
    next = own.children.front();
  else if (own.parent >= 0) {
    const std::vector<int> &siblings = m_document.nodes()[static_cast<size_t>(own.parent)].children;
    const int by = ImGui::IsKeyPressed(ImGuiKey_DownArrow) - ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    next = siblings[static_cast<size_t>(std::clamp(own.index + by, 0, static_cast<int>(siblings.size()) - 1))];
  }
  if (next != selected) {
    m_document.select(next);
    m_reveal = true;
  }
}

// --- The selected node -----------------------------------------------------------------------------------------------

Entity BehaviorWindow::example(Engine &engine) const {
  if (m_watched != -1)
    return m_watched;
  Entity found = -1;
  engine.getComponentManager().forEachComponent<Behavior>([&](Entity entity, Behavior &behavior) {
    if (behavior.path == m_document.asset() && (found == -1 || entity == m_editor.selectedEntity))
      found = entity;
  });
  return found;
}

std::vector<std::string> BehaviorWindow::suggestions(Engine &engine, int node, const BehaviorField &field) const {
  const BehaviorType *type = m_document.nodes()[static_cast<size_t>(node)].type;
  std::set<std::string> found;
  if (field.kind == BehaviorField::Kind::File) {
    for (const std::string &file : AssetBrowser::listFiles(AssetBrowser::Kind::Behavior))
      if (file != m_document.asset())
        found.insert(file);
  } else if (field.kind == BehaviorField::Kind::Target) {
    engine.getComponentManager().forEachComponent<Tags>(
        [&](Entity, Tags &tags) { found.insert(tags.tags.begin(), tags.tags.end()); });
  } else if (std::string_view(field.name) == "name") {
    const Entity entity = example(engine);
    if (type->type == BehaviorNodeType::Trigger) {
      auto &animations = engine.getSystemManager().getSystem<AnimationSystem>();
      std::vector<GameEntity> waiting = {engine.entity(entity)};
      for (size_t i = 0; i < waiting.size() && waiting[i].valid(); ++i) {
        if (const auto *machine = engine.tryGet<AnimationStateMachine>(waiting[i].id()))
          if (const auto graph = animations.graph(machine->path))
            for (const auto &[name, param] : graph->params)
              found.insert(name);
        for (const GameEntity &child : waiting[i].children())
          waiting.push_back(child);
      }
    } else {
      for (const std::string &name : engine.scripts().behaviorFunctions(entity))
        found.insert(name);
    }
  }
  return {found.begin(), found.end()};
}

// A list of what there is to choose from, beside the text
void BehaviorWindow::drawSuggestions(Engine &engine, int node, const BehaviorField &field) {
  ImGui::SameLine(0.0f, 0.0f);
  if (!ImGui::BeginCombo("##choose", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
    return;
  const std::vector<std::string> names = suggestions(engine, node, field);
  if (names.empty())
    ImGui::TextDisabled(field.kind == BehaviorField::Kind::Target ? "No tags in the scene"
                        : field.kind == BehaviorField::Kind::File
                            ? "No other behavior trees"
                            : "Nothing in an entity of the scene that uses this file");
  for (const std::string &name : names)
    if (ImGui::Selectable(name.c_str()))
      m_document.setField(node, field.name, name);
  ImGui::EndCombo();
}

// A number, or the memory it is read from; the $ goes from one to the other
bool BehaviorWindow::drawNumber(const char *id, nlohmann::json &value, const std::string &reference) {
  bool changed = false;
  const bool fromMemory = value.is_string();
  ImGui::PushID(id);
  ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight());
  if (fromMemory) {
    auto text = value.get<std::string>();
    if (ImGui::InputText("##text", &text)) {
      value = text;
      changed = true;
    }
  } else {
    float number = value.is_number() ? value.get<float>() : 0.0f;
    if (ImGui::DragFloat("##number", &number, 0.05f, 0.0f, 1.0e6f, "%.6g")) {
      value = std::round(static_cast<double>(std::max(number, 0.0f)) * 1.0e4) / 1.0e4; // short in the file
      changed = true;
    }
  }
  ImGui::SameLine(0.0f, 0.0f);
  if (ImGui::Button("$", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
    value = fromMemory ? nlohmann::json(0) : nlohmann::json("$" + reference);
    changed = true;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(fromMemory ? "A number written here, the same for every character"
                                 : "Each character's own: read from its memory, by name");
  ImGui::PopID();
  return changed;
}

void BehaviorWindow::drawField(Engine &engine, int node, const BehaviorField &field) {
  using Kind = BehaviorField::Kind;
  nlohmann::json value = m_document.field(node, field.name);
  bool changed = false;
  ImGui::PushID(field.name);
  ImGui::BeginGroup();
  const float arrow = ImGui::GetFrameHeight();
  switch (field.kind) {
  case Kind::Number:
    changed = drawNumber("number", value, field.name);
    break;
  case Kind::Flag: {
    bool flag = value.is_boolean() && value.get<bool>();
    changed = ImGui::Checkbox("##flag", &flag);
    if (changed)
      value = flag;
    break;
  }
  case Kind::Choice: {
    const std::string now = value.is_string() ? value.get<std::string>() : "";
    if (ImGui::BeginCombo("##choice", now.c_str())) {
      for (const char *choice : field.choices)
        if (ImGui::Selectable(choice, now == choice)) {
          value = choice;
          changed = true;
        }
      ImGui::EndCombo();
    }
    break;
  }
  case Kind::Text:
  case Kind::Target:
  case Kind::File: {
    const bool lists = field.kind != Kind::Text || std::string_view(field.name) == "name";
    std::string text = value.is_string() ? value.get<std::string>() : value.is_null() ? "" : value.dump();
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - (lists ? arrow : 0.0f));
    if (ImGui::InputText("##text", &text)) {
      value = text;
      changed = true;
    }
    if (field.kind == Kind::File && ImGui::BeginDragDropTarget()) {
      const ImGuiPayload *asset = ImGui::GetDragDropPayload();
      if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
          AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Behavior &&
          ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
        value = static_cast<const char *>(asset->Data);
        changed = true;
      }
      ImGui::EndDragDropTarget();
    }
    if (lists)
      drawSuggestions(engine, node, field);
    break;
  }
  case Kind::Value:
    changed = editValue(value, true);
    break;
  }
  ImGui::SameLine();
  ImGui::TextUnformatted(field.label);
  ImGui::EndGroup();
  if (field.tip[0] && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("%s", field.tip);
  ImGui::PopID();
  if (changed)
    m_document.setField(node, field.name, value);
}

void BehaviorWindow::drawInspector(Engine &engine) {
  const int node = m_document.selected();
  if (!m_document.has(node)) {
    ImGui::TextDisabled("Nothing selected");
    ImGui::TextWrapped(
        "The root is at the top left. Each node asks its children in order, from the top. Click one to edit "
        "it, and its + to add another under it.");
    drawValues();
    drawMemory(engine);
    return;
  }
  const BehaviorDocument::Node own = m_document.nodes()[static_cast<size_t>(node)];
  ImGui::PushID(node);
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
  if (own.type) {
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
    ImGui::PushStyleColor(ImGuiCol_Button, categoryColor(own.type->category));
    if (ImGui::Button(own.type->label))
      ImGui::OpenPopup("##changeType");
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Changes it to another type, keeping what both have");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", own.type->description);
    ImGui::PopTextWrapPos();
  } else {
    if (ImGui::Button("Choose a type"))
      ImGui::OpenPopup("##changeType");
  }
  if (ImGui::BeginPopup("##changeType")) {
    const BehaviorType *type = typeMenu([&](const BehaviorType &each) { return m_document.canChangeType(node, each); });
    ImGui::EndPopup();
    if (type && m_document.changeType(node, type->id)) {
      ImGui::PopItemWidth();
      ImGui::PopID();
      return;
    }
  }
  for (const BehaviorProblem &problem : m_document.problems())
    if (problem.node == node)
      ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", problem.text.c_str());
  ImGui::Separator();
  if (own.type)
    for (const BehaviorField &field : own.type->fields)
      drawField(engine, node, field);
  if (own.parent >= 0) {
    const BehaviorType *parent = m_document.nodes()[static_cast<size_t>(own.parent)].type;
    if (parent && parent->type == BehaviorNodeType::Random) {
      const nlohmann::json weight = m_document.field(node, "weight");
      float value = weight.is_number() ? weight.get<float>() : 1.0f;
      if (ImGui::DragFloat("Weight", &value, 0.05f, 0.0f, 1000.0f, "%.4g"))
        m_document.setField(node, "weight", std::round(static_cast<double>(value) * 1.0e4) / 1.0e4);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("How often it is the one, against the others: 2 is twice as often as 1");
    }
  }
  const nlohmann::json written = m_document.field(node, "note");
  std::string note = written.is_string() ? written.get<std::string>() : "";
  if (ImGui::InputText("Note", &note))
    m_document.setField(node, "note", note);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Shown on the node: what it is for");
  if (const nlohmann::json file = m_document.field(node, "file");
      file.is_string() && !file.get<std::string>().empty() && ImGui::Button("Open that tree"))
    open(engine, file.get<std::string>());
  ImGui::PopItemWidth();
  ImGui::PopID();
  if (m_document.isOpen())
    drawMemory(engine);
}

// The tree's own values: what a character without its own reads as "$name"
void BehaviorWindow::drawValues() {
  ImGui::Spacing();
  ImGui::SeparatorText("Values");
  ImGui::TextWrapped("What $name in a field reads. A character may have its own: Behavior Tree in Properties.");
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
  std::string changed;
  nlohmann::json next;
  const BehaviorDocument::Json values = m_document.values(); // items() refers to it
  for (const auto &[name, written] : values.items()) {
    ImGui::PushID(name.c_str());
    nlohmann::json value = written;
    if (editValue(value, false)) {
      changed = name;
      next = value;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("x")) {
      changed = name;
      next = nullptr;
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(name.c_str());
    ImGui::PopID();
  }
  ImGui::InputTextWithHint("##newValue", "name", &m_newValue);
  ImGui::SameLine();
  ImGui::BeginDisabled(m_newValue.empty() || m_newValue[0] == '$' || values.contains(m_newValue));
  if (ImGui::Button("Add")) {
    changed = std::exchange(m_newValue, std::string());
    next = 0;
  }
  ImGui::EndDisabled();
  ImGui::PopItemWidth();
  if (!changed.empty())
    m_document.setValue(changed, next);
}

// What the character shown remembers
void BehaviorWindow::drawMemory(Engine &engine) {
  const BehaviorMemory *memory =
      m_watched == -1 ? nullptr : engine.getSystemManager().getSystem<BehaviorSystem>().memories(m_watched);
  if (!memory)
    return;
  ImGui::Spacing();
  ImGui::SeparatorText(("Memory of " + nameOf(engine, m_watched)).c_str());
  if (memory->empty())
    ImGui::TextDisabled("Nothing");
  if (memory->empty() || !ImGui::BeginTable("##memory", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
    return;
  for (const auto &[name, value] : *memory) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(name.c_str());
    ImGui::TableNextColumn();
    const BehaviorEntity *entity = std::get_if<BehaviorEntity>(&value);
    ImGui::TextUnformatted(
        (entity && engine.entity(entity->id).valid() ? nameOf(engine, entity->id) : describeBehaviorValue(value))
            .c_str());
  }
  ImGui::EndTable();
}
