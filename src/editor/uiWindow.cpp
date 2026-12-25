// The editor's UI window: see uiWindow.h.
//
// Canvas: click selects, drag moves what is placed (position: absolute, fixed or relative) and the squares resize; the
// arrows move by 1 dp (Shift: 10), Delete removes, Escape selects the parent, wheel zooms, middle or right drag pans,
// right click adds. Tree: drag to reorder. A length keeps the unit it has.

#include "editor/uiWindow.h"

#include "editor/assetBrowser.h"
#include "editor/assetHistory.h"
#include "editor/editorUISystem.h"
#include "engine/engine.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "systems/ui/gameUISystem.h"
#include "systems/ui/uiPreview.h"
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <imgui/imgui_stdlib.h>

namespace fs = std::filesystem;

namespace {
constexpr const char *kTitle = "UI Editor";
constexpr const char *kPayload = "UI_ELEMENT";
constexpr float kHandle = 4.0f; // half a handle's side
constexpr float kClick = 3.0f;  // pixels the mouse moves in a click

struct Size {
  const char *name;
  glm::ivec2 pixels;
};
constexpr std::array<Size, 6> kSizes = {{{"1280 x 720", {1280, 720}},
                                         {"1920 x 1080", {1920, 1080}},
                                         {"2560 x 1440", {2560, 1440}},
                                         {"1280 x 800 (handheld)", {1280, 800}},
                                         {"3440 x 1440 (ultrawide)", {3440, 1440}},
                                         {"1024 x 768 (4:3)", {1024, 768}}}};
constexpr std::array<float, 4> kDensities = {1.0f, 1.25f, 1.5f, 2.0f};
constexpr std::array<const char *, 6> kStates = {"hover", "active", "focus", "focus-visible", "checked", "disabled"};

// What the Add menu makes. RmlUi has no style of its own: a box says that it is one.
struct Piece {
  const char *name, *tag, *style, *attributes, *content;
};
constexpr std::array<Piece, 12> kPieces = {{
    {"Text", "div", "display: block;", "", "Text"},
    {"Button", "button", "", "", "Button"},
    {"Picture", "img", "width: 64dp; height: 64dp;", " src=\"\"", nullptr},
    {"Box", "div", "display: block; width: 200dp; height: 100dp; background-color: #00000099;", "", ""},
    {"Row", "div", "display: flex; flex-direction: row; gap: 8dp;", "", ""},
    {"Column", "div", "display: flex; flex-direction: column; gap: 8dp;", "", ""},
    {"Slider", "input", "width: 200dp;", " type=\"range\" min=\"0\" max=\"1\" step=\"0.01\" value=\"0.5\"", nullptr},
    {"Checkbox", "input", "", " type=\"checkbox\"", nullptr},
    {"Text field", "input", "width: 200dp;", " type=\"text\" value=\"\"", nullptr},
    {"Choices", "select", "width: 200dp;", "", "<option>One</option><option>Two</option>"},
    {"Progress bar", "progress", "display: block; width: 200dp; height: 16dp;", " value=\"0.5\"", nullptr},
    {"Line of text in a text", "span", "", "", "text"},
}};

std::string written(const Piece &piece, const std::string &placed) {
  const std::string style = placed.empty() ? piece.style : placed + (piece.style[0] ? " " : "") + piece.style;
  std::string rml = std::string("<") + piece.tag + piece.attributes;
  if (!style.empty())
    rml += " style=\"" + style + "\"";
  return piece.content ? rml + ">" + piece.content + "</" + piece.tag + ">" : rml + "/>";
}

enum class Kind { Text, Length, Color, Choice };
struct Property {
  const char *label, *name;
  Kind kind;
  const char *choices; // of a Choice, with | between them
};
struct Group {
  const char *title;
  std::vector<Property> properties;
};

const std::vector<Group> &groups() {
  static const std::vector<Group> all = {
      {"Place",
       {{"Display", "display", Kind::Choice, "block|inline|inline-block|flex|inline-flex|none"},
        {"Position", "position", Kind::Choice, "static|relative|absolute|fixed"},
        {"Left", "left", Kind::Length, ""},
        {"Top", "top", Kind::Length, ""},
        {"Right", "right", Kind::Length, ""},
        {"Bottom", "bottom", Kind::Length, ""},
        {"Z order", "z-index", Kind::Text, ""}}},
      {"Size",
       {{"Width", "width", Kind::Length, ""},
        {"Height", "height", Kind::Length, ""},
        {"Min width", "min-width", Kind::Length, ""},
        {"Max width", "max-width", Kind::Length, ""},
        {"Min height", "min-height", Kind::Length, ""},
        {"Max height", "max-height", Kind::Length, ""},
        {"Margin", "margin", Kind::Text, ""},
        {"Padding", "padding", Kind::Text, ""},
        {"Sized by", "box-sizing", Kind::Choice, "content-box|border-box"},
        {"Overflow", "overflow", Kind::Choice, "visible|hidden|auto|scroll"}}},
      {"Flex",
       {{"Direction", "flex-direction", Kind::Choice, "row|column|row-reverse|column-reverse"},
        {"Along", "justify-content", Kind::Choice,
         "flex-start|center|flex-end|space-between|space-around|space-evenly"},
        {"Across", "align-items", Kind::Choice, "stretch|flex-start|center|flex-end|baseline"},
        {"Wrap", "flex-wrap", Kind::Choice, "nowrap|wrap|wrap-reverse"},
        {"Gap", "gap", Kind::Text, ""},
        {"Its own share", "flex", Kind::Text, ""}}},
      {"Text",
       {{"Font", "font-family", Kind::Text, ""},
        {"Size", "font-size", Kind::Length, ""},
        {"Weight", "font-weight", Kind::Choice, "normal|bold"},
        {"Color", "color", Kind::Color, ""},
        {"Align", "text-align", Kind::Choice, "left|center|right|justify"},
        {"Letter spacing", "letter-spacing", Kind::Length, ""},
        {"Line height", "line-height", Kind::Text, ""},
        {"Case", "text-transform", Kind::Choice, "none|uppercase|lowercase|capitalize"},
        {"Effect", "font-effect", Kind::Text, ""}}},
      {"Look",
       {{"Background", "background-color", Kind::Color, ""},
        {"Decorator", "decorator", Kind::Text, ""},
        {"Border", "border", Kind::Text, ""},
        {"Corners", "border-radius", Kind::Text, ""},
        {"Shadow", "box-shadow", Kind::Text, ""},
        {"Opacity", "opacity", Kind::Text, ""},
        {"Transform", "transform", Kind::Text, ""},
        {"Transition", "transition", Kind::Text, ""}}},
      {"Focus and mouse",
       {{"Tab stops", "tab-index", Kind::Choice, "auto|none"},
        {"Can have focus", "focus", Kind::Choice, "auto|none"},
        {"Arrows", "nav", Kind::Text, ""},
        {"Up goes to", "nav-up", Kind::Text, ""},
        {"Down goes to", "nav-down", Kind::Text, ""},
        {"Left goes to", "nav-left", Kind::Text, ""},
        {"Right goes to", "nav-right", Kind::Text, ""},
        {"Mouse", "pointer-events", Kind::Choice, "auto|none"},
        {"Cursor", "cursor", Kind::Text, ""}}},
  };
  return all;
}

bool isListed(const std::string &name) {
  for (const Group &group : groups())
    for (const Property &property : group.properties)
      if (name == property.name)
        return true;
  return false;
}

// Whether RmlUi takes it, which it would otherwise say in the log and leave out
bool takes(const std::string &name, const std::string &value) {
  Rml::PropertyDictionary parsed;
  return Rml::StyleSheetSpecification::ParsePropertyDeclaration(parsed, name, value);
}

std::string number(float value) {
  char text[32];
  std::snprintf(text, sizeof(text), "%.2f", value);
  std::string out = text;
  out.erase(out.find_last_not_of('0') + 1);
  if (out.back() == '.')
    out.pop_back();
  return out == "-0" ? "0" : out;
}

// "12dp": 12 and "dp". False for what is not one number with a unit.
bool splitLength(const std::string &text, float &value, std::string &unit) {
  char *end = nullptr;
  value = std::strtof(text.c_str(), &end);
  if (end == text.c_str() || !std::isfinite(value))
    return false;
  unit = end;
  if (unit.empty() && value == 0.0f)
    unit = "dp";
  return !unit.empty() && unit.find_first_not_of("abcdefghijklmnopqrstuvwxyz%") == std::string::npos;
}

std::string titleOf(const uiSource::Document &rml, int element) {
  std::string title = rml[element].tag;
  if (const std::string id = rml[element].attribute("id"); !id.empty())
    title += "#" + id;
  const std::string classes = uiSource::trimmed(rml[element].attribute("class"));
  for (size_t at = 0; at < classes.size();) {
    const size_t end = std::min(classes.find(' ', at), classes.size());
    if (end > at)
      title += "." + classes.substr(at, end - at);
    at = end + 1;
  }
  return title;
}

// A file as "ui/hud.rml": enough to tell it from the others
std::string shortPath(const std::string &file) {
  const fs::path path = fs::u8path(file);
  return (path.parent_path().filename() / path.filename()).generic_u8string();
}

const std::string kNewDocument = R"(<rml>
<head>
	<title>New UI</title>
	<style>
		/* RmlUi has no style of its own: without this every element is a word in a line */
		body, div { display: block; }
		body { width: 100%; height: 100%; font-family: Inter; font-size: 18dp; color: #ffffff; }
		/* What a gamepad, the arrows and Tab can reach; the one that has the focus is lit */
		body, button, input { nav: auto; }
		button, input { tab-index: auto; }
		button { display: inline-block; padding: 10dp 24dp; border-radius: 8dp; background-color: #2f6fde; }
		button:hover, button:focus-visible { background-color: #4b8bfa; }
	</style>
</head>
<body>
</body>
</rml>
)";
} // namespace

// --- Files ----------------------------------------------------------------------------------------------------------

std::string UiWindow::createFile(const std::string &folder) {
  const fs::path dir = fs::u8path(EngineConfig::resolveAsset(folder.empty() ? "." : folder));
  std::error_code ec;
  fs::create_directories(dir, ec);
  for (int n = 1; n < 1000; ++n) {
    const std::string name = n == 1 ? "New UI.rml" : "New UI " + std::to_string(n) + ".rml";
    if (fs::exists(dir / fs::u8path(name), ec))
      continue;
    std::ofstream out(dir / fs::u8path(name), std::ios::binary);
    out << kNewDocument;
    out.close();
    if (!out)
      return {};
    return folder.empty() ? name : (fs::u8path(folder) / fs::u8path(name)).generic_u8string();
  }
  return {};
}

bool UiWindow::load(const std::string &asset) {
  std::string error;
  if (!m_document.open(asset, error)) {
    m_editor.setStatus(error, true);
    return false;
  }
  m_history.removeKind("ui");
  m_before = m_document.state();
  m_beforeRevision = m_document.revision();
  m_screen = m_document.screens().empty() ? "" : m_document.screens().front();
  m_stale = m_shown = m_focus = true;
  m_changedOnDisk = false;
  m_drag = {};
  m_place.reset();
  m_state.clear();
  for (const std::string &file : m_document.missing())
    m_editor.setStatus(asset + " links " + file + ", which cannot be read", true);
  return true;
}

void UiWindow::open(const std::string &asset) {
  if (m_document.isOpen() && m_document.asset() == asset) {
    m_shown = m_focus = true;
  } else if (m_document.dirty()) {
    m_ask = Ask::Open;
    m_next = asset;
    m_shown = true;
  } else if (load(asset)) {
    m_fit = true;
  }
}

void UiWindow::close(Engine &engine) {
  if (UiPreview *shown = preview(engine))
    shown->clear();
  m_history.removeKind("ui");
  m_document.close();
  m_shown = m_keys = false;
  m_stale = true;
}

void UiWindow::toggle(Engine &engine) {
  if (!m_shown)
    m_shown = m_focus = true;
  else if (m_document.dirty())
    m_ask = Ask::Close;
  else
    close(engine);
}

bool UiWindow::save() {
  if (!m_document.isOpen())
    return false;
  std::string error;
  if (!m_document.save(error)) {
    m_editor.setStatus(error, true);
    return false;
  }
  m_changedOnDisk = false;
  m_editor.setStatus("Saved " + m_document.asset());
  return true;
}

// Another program saved one of the files: read again, unless there are edits here to lose
void UiWindow::watchFiles() {
  const double now = ImGui::GetTime();
  if (now - m_lookedAt < 0.5 || m_drag.on)
    return;
  m_lookedAt = now;
  m_changedOnDisk = m_document.changedOnDisk();
  if (!m_changedOnDisk || m_document.dirty())
    return;
  const int selected = m_document.selected();
  const std::string screen = m_screen;
  const bool focus = m_focus;
  if (std::string error; !m_document.open(m_document.asset(), error))
    return; // half written: again in a moment
  m_document.select(selected);
  const std::vector<std::string> screens = m_document.screens();
  if (std::find(screens.begin(), screens.end(), screen) == screens.end())
    m_screen = screens.empty() ? "" : screens.front();
  m_history.removeKind("ui"); // its steps are of the text from before
  m_before = m_document.state();
  m_beforeRevision = m_document.revision();
  m_changedOnDisk = false;
  m_focus = focus;
}

// --- The preview ----------------------------------------------------------------------------------------------------

UiPreview *UiWindow::preview(Engine &engine) const {
  return engine.getSystemManager().getSystem<GameUISystem>().preview();
}

bool UiWindow::shows(int element) const {
  if (m_document.hidden(element))
    return false;
  const std::string screen = m_document.screenOf(element);
  return screen.empty() || screen == m_screen;
}

void UiWindow::sync(Engine &engine) {
  UiPreview *shown = preview(engine);
  if (!shown || !m_document.isOpen())
    return;
  if (!m_stale && m_loaded == m_document.revision() && m_loadedSelection == m_document.selected())
    return;
  UiPreview::Files files;
  files.url = EngineConfig::resolveAsset(m_document.asset());
  for (const auto &[file, text] : m_document.texts())
    files.texts[EngineConfig::resolveAsset(file)] = text;
  // The options of a menu have texts of their own
  PlayerSettings &settings = engine.settings();
  const std::vector<std::string> names = settings.names();
  const auto sample = [&](const std::string &expression) {
    const size_t dot = expression.find('.');
    const std::string name = dot == std::string::npos ? "" : expression.substr(dot + 1);
    const std::string of = expression.substr(0, dot);
    const bool setting =
        (of == "labels" || of == "settings") && std::find(names.begin(), names.end(), name) != names.end();
    return setting ? settings.label(name) : std::string();
  };
  shown->load(m_document.rml(), files, sample);
  for (int i = 0; i < m_document.rml().count(); ++i)
    if (!shows(i))
      for (Rml::Element *element : shown->elements(i))
        element->SetProperty("display", "none");
  if (!m_state.empty())
    for (Rml::Element *element : shown->elements(m_document.selected()))
      element->SetPseudoClass(m_state, true);
  shown->layout();
  m_stale = false;
  m_loaded = m_document.revision();
  m_loadedSelection = m_document.selected();
}

void UiWindow::drawPreview(Engine &engine) {
  UiPreview *shown = m_shown && m_document.isOpen() ? preview(engine) : nullptr;
  m_texture = {};
  if (!shown)
    return;
  shown->setView(kSizes[static_cast<size_t>(m_size)].pixels, kDensities[static_cast<size_t>(m_density)], m_background);
  sync(engine);
  m_texture = shown->draw();
}

std::vector<UiDocument::Place> UiWindow::rules(const UiPreview &preview, const std::string &state) const {
  Rml::Element *element = preview.element(m_document.selected());
  if (!element)
    return {};
  return m_document.rulesFor([element](const std::string &selector) { return element->Matches(selector); }, state);
}

// --- The window -----------------------------------------------------------------------------------------------------

void UiWindow::drawDialogs(Engine &engine) {
  constexpr const char *kUnsaved = "Unsaved UI";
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
    else if (load(m_next))
      m_fit = true;
  };
  if (ImGui::Button("Save") && save())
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

void UiWindow::draw(Engine &engine, float uiScale) {
  m_uiScale = uiScale;
  if (std::exchange(m_focus, false))
    ImGui::SetNextWindowFocus();
  const ImGuiViewport *screen = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(screen->GetWorkCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(screen->WorkSize.x * 0.9f, screen->WorkSize.y * 0.85f), ImGuiCond_FirstUseEver);
  bool open = true;
  const bool visible = ImGui::Begin(kTitle, &open);
  if (!open) {
    if (m_document.dirty())
      m_ask = Ask::Close;
    else
      close(engine);
  }
  m_keys = false;
  UiPreview *shown = preview(engine);
  if (!visible || !m_document.isOpen() || !shown) {
    if (visible)
      ImGui::TextDisabled(shown ? "Double-click a .rml in Assets, or Create > UI there." : "The UI is not available.");
    drawDialogs(engine);
    ImGui::End();
    return;
  }
  watchFiles();
  if (!m_history.editing() && m_beforeRevision != m_document.revision()) {
    m_before = m_document.state();
    m_beforeRevision = m_document.revision();
  }

  drawToolbar(engine);
  // Each part may edit the document, and the next one looks at what is drawn
  if (m_document.isOpen()) {
    sync(engine);
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float tree = std::clamp(room.x * 0.22f, ui(180.0f), ui(340.0f));
    const float side = std::clamp(room.x * 0.27f, ui(260.0f), ui(380.0f));
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    ImGui::BeginChild("##uiTree", ImVec2(tree, 0.0f), ImGuiChildFlags_Borders);
    drawTree(*shown);
    ImGui::EndChild();
    ImGui::SameLine();
    sync(engine);
    ImGui::BeginChild("##uiCanvas", ImVec2(std::max(room.x - tree - side - gap * 2.0f, ui(80.0f)), 0.0f),
                      ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawCanvas(*shown);
    ImGui::EndChild();
    ImGui::SameLine();
    sync(engine);
    ImGui::BeginChild("##uiSide", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    drawInspector(*shown);
    ImGui::EndChild();
    pressKeys(*shown);
  }

  // One undo step for what this frame changed (closed by commitAssetEdit once nothing is held)
  if (!m_history.editing() && m_document.revision() != m_beforeRevision && !(m_document.state() == m_before)) {
    AssetHistory::Step step;
    step.kind = "ui";
    step.asset = m_document.asset();
    step.before = m_before;
    m_history.beginEdit(step);
  }
  drawDialogs(engine);
  ImGui::End();
}

void UiWindow::drawToolbar(Engine &engine) {
  const std::vector<std::string> dirty = m_document.dirtyFiles();
  ImGui::AlignTextToFramePadding();
  ImGui::Text("%s%s", shortPath(m_document.asset()).c_str(), dirty.empty() ? "" : " *");
  if (ImGui::IsItemHovered()) {
    std::string files = m_document.asset() + (dirty.empty() ? "" : "\nNot saved:");
    for (const std::string &file : dirty)
      files += "\n  " + file;
    ImGui::SetTooltip("%s", files.c_str());
  }
  ImGui::SameLine();
  if (ImGui::Button("Save") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                                ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)))
    save();
  ImGui::SameLine();
  ImGui::BeginDisabled(dirty.empty());
  if (ImGui::Button("Revert"))
    load(std::string(m_document.asset()));
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Open as text"))
    openInEditor(EngineConfig::resolveAsset(m_document.asset()));
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ui(150.0f));
  if (ImGui::BeginCombo("##size", kSizes[static_cast<size_t>(m_size)].name)) {
    for (size_t i = 0; i < kSizes.size(); ++i)
      if (ImGui::Selectable(kSizes[i].name, static_cast<int>(i) == m_size)) {
        m_size = static_cast<int>(i);
        m_fit = true;
      }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ui(70.0f));
  const auto percent = [](float density) { return number(density * 100.0f) + "%"; };
  if (ImGui::BeginCombo("##density", percent(kDensities[static_cast<size_t>(m_density)]).c_str())) {
    for (size_t i = 0; i < kDensities.size(); ++i)
      if (ImGui::Selectable(percent(kDensities[i]).c_str(), static_cast<int>(i) == m_density))
        m_density = static_cast<int>(i);
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The scale of the display: how many pixels a dp is");
  ImGui::SameLine();
  ImGui::ColorEdit3("##background", &m_background.x, ImGuiColorEditFlags_NoInputs);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("What is behind the UI here, in the game's place");
  if (const std::vector<std::string> screens = m_document.screens(); !screens.empty()) {
    if (std::find(screens.begin(), screens.end(), m_screen) == screens.end())
      m_screen = screens.front();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ui(110.0f));
    if (ImGui::BeginCombo("##screen", m_screen.c_str())) {
      for (const std::string &screen : screens)
        if (ImGui::Selectable(screen.c_str(), screen == m_screen)) {
          m_screen = screen;
          m_stale = true;
        }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The menu's screen shown: its parts have data-if=\"screen == '%s'\"", m_screen.c_str());
  }
  ImGui::SameLine();
  if (ImGui::Button("Fit"))
    m_fit = true;
  if (m_changedOnDisk) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "Changed by another program");
    ImGui::SameLine();
    if (ImGui::Button("Reload"))
      load(std::string(m_document.asset()));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Reads the files again, without the edits not saved here. Save keeps these instead.");
  }
  if (const UiPreview *shown = preview(engine); shown && !shown->problems().empty()) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%d warning(s)", static_cast<int>(shown->problems().size()));
    if (ImGui::IsItemHovered()) {
      std::string all;
      for (const std::string &problem : shown->problems())
        all += (all.empty() ? "" : "\n") + problem;
      ImGui::SetTooltip("%s", all.c_str());
    }
  }
}

// --- The tree -------------------------------------------------------------------------------------------------------

void UiWindow::drawAddMenu(int parent, int index, const std::string &style) {
  for (const Piece &piece : kPieces)
    if (ImGui::MenuItem(piece.name)) {
      m_document.insert(parent, index, written(piece, style));
      m_reveal = true;
    }
}

// The popup's items for an element. Each closes the popup, so nothing after one looks at an element that moved.
void UiWindow::drawElementMenu(int element) {
  const uiSource::Document &rml = m_document.rml();
  const bool movable = m_document.canMove(element);
  if (ImGui::BeginMenu("Add inside", m_document.canHold(element))) {
    drawAddMenu(element, -1, "");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Add after", movable)) {
    const std::vector<int> &siblings = rml[rml[element].parent].children;
    const auto own = std::find(siblings.begin(), siblings.end(), element);
    drawAddMenu(rml[element].parent, static_cast<int>(own - siblings.begin()) + 1, "");
    ImGui::EndMenu();
  }
  ImGui::Separator();
  if (ImGui::MenuItem("Put in a row", nullptr, false, movable))
    m_document.wrap(element, "<div style=\"display: flex; flex-direction: row;\">", "</div>");
  else if (ImGui::MenuItem("Put in a box", nullptr, false, movable))
    m_document.wrap(element, "<div style=\"display: block;\">", "</div>");
  ImGui::Separator();
  if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, movable))
    m_document.duplicate(element);
  else if (ImGui::MenuItem("Copy", "Ctrl+C", false, movable))
    copy(Copying::Copy);
  else if (ImGui::MenuItem("Cut", "Ctrl+X", false, movable))
    copy(Copying::Cut);
  else if (ImGui::MenuItem("Paste", "Ctrl+V", false, !m_copied.empty()))
    paste();
  else if (ImGui::MenuItem("Delete", "Del", false, movable))
    m_document.remove(element);
}

void UiWindow::drawTree(const UiPreview &) {
  if (ImGui::Button("Add"))
    ImGui::OpenPopup("##uiAdd");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Into the element selected, or after it if it holds no others");
  if (ImGui::BeginPopup("##uiAdd")) {
    const int selected = m_document.selected();
    if (m_document.canHold(selected) || !m_document.canMove(selected)) {
      drawAddMenu(m_document.canHold(selected) ? selected : m_document.body(), -1, "");
    } else {
      const uiSource::Document &rml = m_document.rml();
      const std::vector<int> &siblings = rml[rml[selected].parent].children;
      const auto own = std::find(siblings.begin(), siblings.end(), selected);
      drawAddMenu(rml[selected].parent, static_cast<int>(own - siblings.begin()) + 1, "");
    }
    ImGui::EndPopup();
  }
  ImGui::BeginChild("##uiElements");
  if (ImGui::IsWindowFocused())
    m_keys = true;
  drawTreeRow(m_document.body());
  ImGui::EndChild();
  m_reveal = false;
}

// A row and those under it. An edit from one changes the numbers of the others: the rest waits for the next frame.
void UiWindow::drawTreeRow(int element) {
  const unsigned revision = m_document.revision();
  const uiSource::Element &item = m_document.rml()[element];
  const int selected = m_document.selected();
  ImGui::PushID(element);
  if (m_reveal && element != selected && m_document.rml().isInside(selected, element))
    ImGui::SetNextItemOpen(true);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap;
  if (item.children.empty())
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (element == selected)
    flags |= ImGuiTreeNodeFlags_Selected;
  const bool dim = !shows(element);
  if (dim)
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  std::string label = titleOf(m_document.rml(), element);
  if (m_document.rml().isText(element))
    if (const std::string text = m_document.rml().content(element); !text.empty())
      label += "  \"" + text.substr(0, text.find('\n')) + "\"";
  // "hide" is there under the mouse, and "show" for as long as it is hidden: the name has the rest of the row
  const ImVec2 row = ImGui::GetCursorScreenPos();
  const float end = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;
  const bool hidden = m_document.hidden(element);
  const bool under = !ImGui::GetDragDropPayload() && // and it is still there while it is pressed
                     ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                     ImGui::IsMouseHoveringRect(row, ImVec2(end, row.y + ImGui::GetTextLineHeight()));
  const bool eye = element != m_document.body() && (hidden || under);
  const float eyeWidth = ImGui::CalcTextSize("show").x;
  const float labelEnd = eye ? end - eyeWidth - ImGui::GetStyle().ItemSpacing.x : end;
  const bool open = ImGui::TreeNodeEx("##row", flags, "%s", "");
  const ImVec2 name(row.x + ImGui::GetTreeNodeToLabelSpacing(), row.y);
  const ImVec4 clip(name.x, row.y, labelEnd, row.y + ImGui::GetTextLineHeightWithSpacing());
  ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), name, ImGui::GetColorU32(ImGuiCol_Text),
                                      label.c_str(), nullptr, 0.0f, &clip);
  if (dim)
    ImGui::PopStyleColor();
  if (ImGui::IsItemHovered() && name.x + ImGui::CalcTextSize(label.c_str()).x > labelEnd)
    ImGui::SetTooltip("%s", label.c_str());
  if (m_reveal && element == selected)
    ImGui::SetScrollHereY();
  if ((ImGui::IsItemClicked() || ImGui::IsItemClicked(ImGuiMouseButton_Right)) && !ImGui::IsItemToggledOpen())
    m_document.select(element);
  const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
  if (m_document.canMove(element) && ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload(kPayload, &element, sizeof(element));
    ImGui::TextUnformatted(label.c_str());
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    // On the edges of the row it goes before or after it, in the middle into it
    const float at = (ImGui::GetMousePos().y - low.y) / std::max(high.y - low.y, 1.0f);
    const bool into = m_document.canHold(element) && (!m_document.canMove(element) || (at > 0.25f && at < 0.75f));
    int parent = element, index = -1;
    if (!into) {
      const std::vector<int> &siblings = m_document.rml()[item.parent].children;
      parent = item.parent;
      index = static_cast<int>(std::find(siblings.begin(), siblings.end(), element) - siblings.begin());
      index += at < 0.5f ? 0 : 1;
      const float y = at < 0.5f ? low.y : high.y;
      ImGui::GetWindowDrawList()->AddLine(ImVec2(low.x, y), ImVec2(high.x, y), IM_COL32(90, 170, 255, 255), 2.0f);
    }
    if (const ImGuiPayload *dropped = ImGui::AcceptDragDropPayload(kPayload))
      m_document.move(*static_cast<const int *>(dropped->Data), parent, index);
    else if (const ImGuiPayload *asset = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      addPicture(parent, index, static_cast<const char *>(asset->Data));
    ImGui::EndDragDropTarget();
  }
  if (revision == m_document.revision() && ImGui::BeginPopupContextItem("##menu")) {
    drawElementMenu(element);
    ImGui::EndPopup();
  }
  if (revision == m_document.revision() && eye) {
    ImGui::SameLine(ImGui::GetContentRegionMax().x - eyeWidth);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (ImGui::Selectable(hidden ? "show" : "hide", false, 0, ImGui::CalcTextSize("show"))) {
      m_document.setHidden(element, !hidden);
      m_stale = true;
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Only on this canvas, to reach what is under it: the file does not change");
  }
  if (open) {
    if (revision == m_document.revision()) { // `item` is gone with an edit
      const std::vector<int> children = item.children;
      for (const int child : children)
        if (revision == m_document.revision())
          drawTreeRow(child);
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

// --- The canvas -----------------------------------------------------------------------------------------------------

std::string UiWindow::lengthened(const std::string &length, float pixels, float density, float whole) {
  float value = 0.0f;
  std::string unit;
  if (!splitLength(length, value, unit))
    return number(std::round(pixels / density)) + "dp";
  if (unit == "%" && whole > 0.0f)
    return number(std::round((value + pixels / whole * 100.0f) * 10.0f) / 10.0f) + "%";
  if (unit == "px")
    return number(std::round(value + pixels)) + "px";
  if (unit == "dp")
    return number(std::round(value + pixels / density)) + "dp";
  return length; // em, vw...: a step of them is not one of the mouse
}

// What moves the element, or with a handle (-1 or 1 for each axis) resizes it: the properties it has for that, else
// new ones where its others are
void UiWindow::startDrag(const UiPreview &shown, glm::vec2 point, glm::ivec2 handle) {
  m_drag.edges.clear();
  m_drag.from = point;
  m_drag.on = true;
  m_drag.moved = false;
  m_drag.start = m_document.state();
  const int selected = m_document.selected();
  Rml::Element *element = shown.element(selected);
  if (!element || selected == m_document.body())
    return;
  const auto &style = element->GetComputedValues();
  const bool placed = style.position() != Rml::Style::Position::Static;
  const std::vector<UiDocument::Place> found = rules(shown, "");
  const Rml::Vector2f block = element->GetContainingBlock();
  const float density = shown.density();
  const Rml::Box &box = element->GetBox();
  const auto edge = [&](const char *property, int axis, float sign, float now) {
    const std::optional<UiDocument::Place> from = m_document.winner(selected, found, property);
    std::string value = from ? m_document.property(selected, *from, property) : std::string();
    float number_ = 0.0f;
    std::string unit;
    if (!splitLength(value, number_, unit) || (unit != "dp" && unit != "px" && unit != "%"))
      value = number(std::round(now / density)) + "dp";
    m_drag.edges.push_back(
        {from.value_or(m_document.usualPlace(found)), property, value, axis, sign, axis == 0 ? block.x : block.y});
  };
  const auto has = [&](const char *property) {
    const std::optional<UiDocument::Place> from = m_document.winner(selected, found, property);
    return from && m_document.property(selected, *from, property) != "auto";
  };
  const char *const low[] = {"left", "top"}, *const high[] = {"right", "bottom"}, *const size[] = {"width", "height"};
  const Rml::Vector2f offset{element->GetOffsetLeft(), element->GetOffsetTop()};
  const bool borderBox = style.box_sizing() == Rml::Style::BoxSizing::BorderBox;
  const Rml::Vector2f sizes = box.GetSize(borderBox ? Rml::BoxArea::Border : Rml::BoxArea::Content);
  for (int axis = 0; axis < 2; ++axis) {
    const float now = axis == 0 ? sizes.x : sizes.y;
    const float at = style.position() == Rml::Style::Position::Relative ? 0.0f : axis == 0 ? offset.x : offset.y;
    if (handle == glm::ivec2(0)) {
      if (!placed)
        continue;
      if (has(high[axis])) {
        edge(high[axis], axis, -1.0f, 0.0f);
        if (!has(low[axis]))
          continue;
      }
      edge(low[axis], axis, 1.0f, at);
    } else if (handle[axis] != 0) {
      edge(size[axis], axis, static_cast<float>(handle[axis]), now);
      // The other side stays where it is: what is placed by the side that is dragged moves with it
      if (placed && handle[axis] < 0 && !has(high[axis]))
        edge(low[axis], axis, 1.0f, at);
      else if (placed && handle[axis] > 0 && has(high[axis]))
        edge(high[axis], axis, -1.0f, 0.0f);
    }
  }
}

void UiWindow::continueDrag(const UiPreview &shown, glm::vec2 point) {
  glm::vec2 by = point - m_drag.from;
  if (!m_drag.moved && glm::length(by) * m_zoom < kClick)
    return;
  m_drag.moved = true;
  if (m_drag.edges.empty())
    return;
  if (ImGui::GetIO().KeyShift) // along one axis
    by[std::abs(by.x) > std::abs(by.y) ? 1 : 0] = 0.0f;
  const int selected = m_document.selected();
  m_document.restore(m_drag.start);
  m_document.select(selected);
  for (const Edge &edge : m_drag.edges) {
    std::string value = lengthened(edge.value, by[edge.axis] * edge.sign, shown.density(), edge.whole);
    if ((edge.property == "width" || edge.property == "height") && value[0] == '-')
      value = "0dp";
    m_document.setProperty(selected, edge.place, edge.property, value);
  }
}

void UiWindow::addPicture(int parent, int index, const std::string &asset) {
  if (AssetBrowser::classify(asset) != AssetBrowser::Kind::Texture) {
    m_editor.setStatus("Only pictures go into a UI", true);
    return;
  }
  const std::string from =
      fs::u8path(asset).lexically_relative(fs::u8path(m_document.asset()).parent_path()).generic_u8string();
  m_document.insert(parent, index, "<img src=\"" + uiSource::encoded(from.empty() ? asset : from) + "\"/>");
  m_reveal = true;
}

// Where a box has its handles, on the screen. The ones between two corners only where there is room to tell them apart
std::vector<std::pair<glm::ivec2, glm::vec2>> UiWindow::handles(glm::vec2 low, glm::vec2 high) const {
  std::vector<std::pair<glm::ivec2, glm::vec2>> all;
  const glm::vec2 size = (high - low) * m_zoom;
  const float room = ui(kHandle) * 8.0f;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
      if ((x != 0 || y != 0) && (x != 0 || size.x >= room) && (y != 0 || size.y >= room))
        all.emplace_back(glm::ivec2(x, y), onScreen((low + high) * 0.5f + (high - low) * 0.5f * glm::vec2(x, y)));
  return all;
}

void UiWindow::drawBoxes(UiPreview &shown, int hovered) {
  ImDrawList *draw = ImGui::GetWindowDrawList();
  const auto outline = [&](Rml::Element &element, ImU32 color, float width) {
    glm::vec2 low, high;
    if (!UiPreview::box(element, low, high))
      return;
    low = onScreen(low);
    high = onScreen(high);
    draw->AddRect(ImVec2(low.x, low.y), ImVec2(high.x, high.y), color, 0.0f, 0, width);
  };
  const int selected = m_document.selected();
  if (hovered != selected)
    for (Rml::Element *element : shown.elements(hovered))
      outline(*element, IM_COL32(90, 170, 255, 140), 1.0f);
  for (Rml::Element *element : shown.elements(selected))
    outline(*element, IM_COL32(90, 170, 255, 255), 2.0f);
  Rml::Element *element = shown.element(selected);
  glm::vec2 low, high;
  if (!element || !UiPreview::box(*element, low, high))
    return;
  // What it keeps clear around it and inside
  const Rml::Box &box = element->GetBox();
  const auto around = [&](Rml::BoxArea area, ImU32 color) {
    const Rml::Vector2f corner = element->GetAbsoluteOffset(area), size = box.GetSize(area);
    const glm::vec2 a = onScreen({corner.x, corner.y}), b = onScreen({corner.x + size.x, corner.y + size.y});
    draw->AddRect(ImVec2(a.x, a.y), ImVec2(b.x, b.y), color);
  };
  around(Rml::BoxArea::Margin, IM_COL32(255, 170, 80, 120));
  around(Rml::BoxArea::Content, IM_COL32(120, 220, 130, 120));
  if (selected == m_document.body())
    return;
  const float side = ui(kHandle);
  for (const auto &[handle, at] : handles(low, high)) {
    const ImVec2 from(at.x - side, at.y - side), to(at.x + side, at.y + side);
    draw->AddRectFilled(from, to, IM_COL32(255, 255, 255, 255));
    draw->AddRect(from, to, IM_COL32(40, 110, 200, 255));
  }
}

void UiWindow::drawCanvas(UiPreview &shown) {
  ImDrawList *draw = ImGui::GetWindowDrawList();
  const ImVec2 corner = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
  if (size.x < 10.0f || size.y < 10.0f)
    return;
  ImGui::InvisibleButton("##canvas", size,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                             ImGuiButtonFlags_MouseButtonMiddle);
  const bool over = ImGui::IsItemHovered();
  if (over || ImGui::IsItemActive())
    m_keys = true;
  const ImGuiIO &io = ImGui::GetIO();
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y), low(corner.x, corner.y), room(size.x, size.y);
  const glm::vec2 page(shown.size());

  if (m_fit) {
    m_zoom = std::max(std::min((room.x - ui(24.0f)) / page.x, (room.y - ui(24.0f)) / page.y), 0.05f);
    m_pan = (room - page * m_zoom) * 0.5f;
    if (ImGui::IsItemActive() || io.MouseWheel != 0.0f || !over)
      m_fit = !(over && io.MouseWheel != 0.0f); // it stays so until the view is moved by hand
  }
  if (over && io.MouseWheel != 0.0f) {
    const glm::vec2 under = (mouse - low - m_pan) / m_zoom;
    m_zoom = std::clamp(m_zoom * std::pow(1.15f, io.MouseWheel), 0.05f, 8.0f);
    m_pan = mouse - low - under * m_zoom;
    m_fit = false;
  }
  if (ImGui::IsItemActive() &&
      (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
    m_pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
    m_fit = false;
  }
  m_origin = low + m_pan;
  const glm::vec2 point = (mouse - m_origin) / m_zoom;

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *asset = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
      const int under = shown.at(point);
      addPicture(m_document.canHold(under) ? under : m_document.body(), -1, static_cast<const char *>(asset->Data));
    }
    ImGui::EndDragDropTarget();
  }

  // The handle under the mouse, then what is there
  const int selected = m_document.selected();
  glm::ivec2 handle(0);
  bool inside = false;
  glm::vec2 boxLow, boxHigh;
  if (Rml::Element *element = shown.element(selected);
      element && selected != m_document.body() && UiPreview::box(*element, boxLow, boxHigh)) {
    inside = glm::all(glm::greaterThanEqual(point, boxLow)) && glm::all(glm::lessThanEqual(point, boxHigh));
    const float reach = ui(kHandle) + 2.0f;
    for (const auto &[which, at] : handles(boxLow, boxHigh))
      if (glm::all(glm::lessThanEqual(glm::abs(mouse - at), glm::vec2(reach))))
        handle = which;
  }
  const int under = over && !m_drag.on ? shown.at(point) : -1;
  if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    // What is selected already is dragged from anywhere in it, and what is in it is selected by a click alone
    if (handle == glm::ivec2(0) && !inside)
      m_document.select(under);
    startDrag(shown, point, handle);
    m_drag.clicked = handle == glm::ivec2(0) ? under : m_document.selected();
  }
  if (m_drag.on) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      continueDrag(shown, point);
    } else {
      if (!m_drag.moved) {
        m_document.select(m_drag.clicked);
        m_reveal = true;
      }
      m_drag.on = false;
    }
  }
  if (handle != glm::ivec2(0) && over)
    ImGui::SetMouseCursor(handle.x == 0             ? ImGuiMouseCursor_ResizeNS
                          : handle.y == 0           ? ImGuiMouseCursor_ResizeEW
                          : handle.x * handle.y > 0 ? ImGuiMouseCursor_ResizeNWSE
                                                    : ImGuiMouseCursor_ResizeNESW);

  draw->PushClipRect(corner, ImVec2(corner.x + size.x, corner.y + size.y), true);
  draw->AddRectFilled(corner, ImVec2(corner.x + size.x, corner.y + size.y), IM_COL32(24, 24, 27, 255));
  const glm::vec2 end = onScreen(page);
  if (m_texture)
    draw->AddImage(m_texture.id, ImVec2(m_origin.x, m_origin.y), ImVec2(end.x, end.y), ImVec2(0, 1), ImVec2(1, 0));
  draw->AddRect(ImVec2(m_origin.x, m_origin.y), ImVec2(end.x, end.y), IM_COL32(70, 70, 78, 255));
  drawBoxes(shown, under);
  if (m_drag.on && m_drag.moved && m_drag.edges.empty() && selected != m_document.body() && selected >= 0)
    ImGui::SetTooltip("It is placed by the ones around it: drag it in the tree to reorder,\n"
                      "or set its Position to absolute to put it anywhere");
  draw->PopClipRect();

  const ImVec2 dragged = ImGui::GetMouseDragDelta(ImGuiMouseButton_Right);
  if (over && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
      dragged.x * dragged.x + dragged.y * dragged.y < kClick * kClick) {
    if (!inside)
      m_document.select(under);
    m_menuAt = point;
    ImGui::OpenPopup("##canvasMenu");
  }
  if (ImGui::BeginPopup("##canvasMenu")) {
    if (ImGui::BeginMenu("Add here")) {
      const glm::vec2 at = glm::round(m_menuAt / shown.density());
      drawAddMenu(m_document.body(), -1,
                  "position: absolute; left: " + number(at.x) + "dp; top: " + number(at.y) + "dp;");
      ImGui::EndMenu();
    }
    if (m_document.selected() >= 0) {
      ImGui::SeparatorText(titleOf(m_document.rml(), m_document.selected()).c_str());
      drawElementMenu(m_document.selected());
    }
    ImGui::EndPopup();
  }
}

void UiWindow::copy(Copying how) {
  const int selected = m_document.selected();
  if (!m_document.canMove(selected))
    return;
  m_copied = m_document.rml().fragment(selected);
  if (how == Copying::Cut)
    m_document.remove(selected);
}

void UiWindow::paste() {
  const int selected = m_document.selected();
  if (m_copied.empty())
    return;
  if (!m_document.canMove(selected)) {
    m_document.insert(m_document.body(), -1, m_copied);
  } else {
    const uiSource::Document &rml = m_document.rml();
    const std::vector<int> &siblings = rml[rml[selected].parent].children;
    const auto own = std::find(siblings.begin(), siblings.end(), selected);
    m_document.insert(rml[selected].parent, static_cast<int>(own - siblings.begin()) + 1, m_copied);
  }
  m_reveal = true;
}

void UiWindow::pressKeys(const UiPreview &shown) {
  const ImGuiIO &io = ImGui::GetIO();
  if (!m_keys || io.WantTextInput || m_drag.on || m_ask != Ask::None ||
      ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    return;
  const int selected = m_document.selected();
  if (io.KeyCtrl) {
    if (ImGui::IsKeyPressed(ImGuiKey_D, false))
      m_document.duplicate(selected);
    else if (ImGui::IsKeyPressed(ImGuiKey_C, false))
      copy(Copying::Copy);
    else if (ImGui::IsKeyPressed(ImGuiKey_X, false))
      copy(Copying::Cut);
    else if (ImGui::IsKeyPressed(ImGuiKey_V, false))
      paste();
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
    m_document.remove(selected);
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && selected >= 0) {
    m_document.select(selected == m_document.body() ? -1 : m_document.rml()[selected].parent);
    return;
  }
  const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key) ? 1.0f : 0.0f; };
  const glm::vec2 by(pressed(ImGuiKey_RightArrow) - pressed(ImGuiKey_LeftArrow),
                     pressed(ImGuiKey_DownArrow) - pressed(ImGuiKey_UpArrow));
  // The preview is of before this frame's edits, if it had any: the next press will do
  if (by == glm::vec2(0.0f) || m_loaded != m_document.revision())
    return;
  const float step = (io.KeyShift ? 10.0f : 1.0f) * shown.density();
  startDrag(shown, glm::vec2(0.0f), glm::ivec2(0));
  for (const Edge &edge : m_drag.edges)
    if (by[edge.axis] != 0.0f)
      m_document.setProperty(selected, edge.place, edge.property,
                             lengthened(edge.value, by[edge.axis] * step * edge.sign, shown.density(), edge.whole));
  m_drag = {};
}

// --- The inspector --------------------------------------------------------------------------------------------------

void UiWindow::drawInspector(UiPreview &shown) {
  const int selected = m_document.selected();
  if (selected < 0) {
    ImGui::TextWrapped("Click an element on the canvas or in the tree. Right-click the canvas to add one there.");
    return;
  }
  if (m_placeOf != selected) { // another element: where its own things are
    m_placeOf = selected;
    m_place.reset();
  }
  ImGui::PushItemWidth(-ui(105.0f));
  const unsigned revision = m_document.revision();
  drawElementFields(selected);
  // An edit up there may have made it match other rules: they are looked for in the next frame's preview
  if (revision == m_document.revision() && shown.element(selected)) {
    drawPlaces(shown, selected);
    if (revision == m_document.revision())
      drawProperties(shown, selected);
  }
  ImGui::PopItemWidth();
}

void UiWindow::drawElementFields(int element) {
  const uiSource::Element item = m_document.rml()[element]; // a copy: an edit reads the text again
  ImGui::SeparatorText(("<" + item.tag + ">").c_str());
  const auto field = [&](const char *label, const char *attribute, const char *tip) {
    std::string value = item.attribute(attribute);
    if (ImGui::InputText(label, &value)) {
      if (uiSource::trimmed(value).empty())
        m_document.removeAttribute(element, attribute);
      else
        m_document.setAttribute(element, attribute, value);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", tip);
  };
  field("Id", "id", "Its own name, for scripts (ui.text(\"score\", ...)) and for a rule about it alone (#score)");
  field("Classes", "class", "Names it shares with others, separated by spaces, for the rules about them (.card)");
  if (m_document.rml().isText(element) && m_document.canHold(element)) {
    std::string text = m_document.rml().content(element);
    if (ImGui::InputTextMultiline("Text", &text, ImVec2(0.0f, ImGui::GetTextLineHeight() * 3.5f)))
      m_document.setContent(element, text);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("{{ name }} shows a value of the document's data model");
  }

  if (!ImGui::CollapsingHeader("Attributes and events"))
    return;
  for (const uiSource::Attribute &attribute : item.attributes) {
    if (attribute.name == "id" || attribute.name == "class" || attribute.name == "style")
      continue;
    ImGui::PushID(attribute.name.c_str());
    std::string value = attribute.value;
    if (ImGui::InputText("##value", &value))
      m_document.setAttribute(element, attribute.name, value);
    ImGui::SameLine();
    if (ImGui::SmallButton("x"))
      m_document.removeAttribute(element, attribute.name);
    ImGui::SameLine();
    ImGui::TextUnformatted(attribute.name.c_str());
    ImGui::PopID();
  }
  if (ImGui::BeginCombo("##addAttribute", "Add...", ImGuiComboFlags_HeightLarge)) {
    for (const char *name : {"data-event-click", "data-if", "data-for", "data-value", "data-class-", "data-model",
                             "autofocus", "disabled", "value", "src", "type"})
      if (!item.find(name) && ImGui::Selectable(name))
        m_document.setAttribute(element, std::string(name) == "data-class-" ? "data-class-name" : name, "");
    ImGui::Separator();
    if (ImGui::InputTextWithHint("##other", "another, then Enter", &m_newName, ImGuiInputTextFlags_EnterReturnsTrue)) {
      if (m_document.setAttribute(element, m_newName, ""))
        ImGui::CloseCurrentPopup();
      m_newName.clear();
    }
    ImGui::EndCombo();
  }
}

// Which state is looked at, and which rule is edited
void UiWindow::drawPlaces(const UiPreview &shown, int element) {
  ImGui::SeparatorText("Style");
  if (ImGui::BeginCombo("State", m_state.empty() ? "normal" : m_state.c_str())) {
    const auto choose = [this](const std::string &state) {
      m_state = state;
      m_place.reset();
      m_stale = true;
    };
    if (ImGui::Selectable("normal", m_state.empty()))
      choose("");
    for (const char *state : kStates)
      if (ImGui::Selectable(state, m_state == state))
        choose(state);
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How it looks under the mouse, with the focus of a gamepad (focus-visible)...");

  std::vector<UiDocument::Place> found = rules(shown, m_state);
  if (!m_state.empty()) // those of the state alone: the others are changed in \"normal\"
    found.erase(std::remove_if(found.begin(), found.end(),
                               [this](const UiDocument::Place &place) {
                                 std::vector<std::string> states;
                                 uiSource::withoutStates(m_document.rule(place)->selector, &states);
                                 return states.empty();
                               }),
                found.end());
  if (m_place && !m_place->own() && std::find(found.begin(), found.end(), *m_place) == found.end())
    m_place.reset(); // the rule is gone, or no longer about it
  if (!m_place && m_state.empty())
    m_place = m_document.usualPlace(found);
  else if (!m_place && !found.empty())
    m_place = found.back();

  const auto nameOf = [this](const UiDocument::Place &place) -> std::string {
    if (place.own())
      return "this element only";
    const uiSource::Rule &rule = *m_document.rule(place);
    return rule.selector + (rule.media.empty() ? "" : "  @media " + rule.media);
  };
  if (ImGui::BeginCombo("Rule", m_place ? nameOf(*m_place).c_str() : "none for this state")) {
    if (m_state.empty() && ImGui::Selectable("this element only", m_place && m_place->own()))
      m_place = UiDocument::Place();
    for (size_t i = found.size(); i > 0; --i) {
      const UiDocument::Place &place = found[i - 1];
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(nameOf(place).c_str(), m_place && *m_place == place))
        m_place = place;
      ImGui::SameLine();
      ImGui::TextDisabled("  %s", m_document.sheets()[static_cast<size_t>(place.sheet)].file.c_str());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Where what is changed below is written: in the element, or in a rule about all that match it.\n"
                      "The ones on top count over those under them.");
  if (m_place && !m_place->own()) {
    int count = 0;
    for (int i = 0; i < m_document.rml().count(); ++i)
      if (Rml::Element *other = shown.element(i))
        for (const std::string &selector : uiSource::splitSelectors(m_document.rule(*m_place)->selector))
          if (other->Matches(uiSource::withoutStates(selector))) {
            ++count;
            break;
          }
    const std::string &file = m_document.sheets()[static_cast<size_t>(m_place->sheet)].file;
    ImGui::TextDisabled("%d here; %s", count, shortPath(file).c_str());
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The rule is about %d element(s) of this document, and any other that uses\n%s", count,
                        file.c_str());
  }

  if (ImGui::Button("New rule...")) {
    // About what it is called, or else about its kind
    const uiSource::Element &item = m_document.rml()[element];
    const std::string id = item.attribute("id"), classes = uiSource::trimmed(item.attribute("class"));
    m_newRule = !id.empty() ? "#" + id : !classes.empty() ? "." + classes.substr(0, classes.find(' ')) : item.tag;
    if (!m_state.empty())
      m_newRule += ":" + m_state;
    ImGui::OpenPopup("##newRule");
  }
  if (ImGui::BeginPopup("##newRule")) {
    ImGui::TextUnformatted("What it is about: #id, .class, button.quit, .card button:hover");
    ImGui::SetNextItemWidth(ui(260.0f));
    const bool entered = ImGui::InputText("##selector", &m_newRule, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Add") || entered) {
      if (const std::optional<UiDocument::Place> made = m_document.addRule(m_newRule)) {
        m_place = made;
        ImGui::CloseCurrentPopup();
      } else {
        m_editor.setStatus("\"" + m_newRule + "\" is not a selector", true);
      }
    }
    ImGui::EndPopup();
  }
}

void UiWindow::drawProperties(const UiPreview &shown, int element) {
  if (!m_place)
    return;
  const UiDocument::Place place = *m_place;
  Rml::Element &drawn = *shown.element(element);
  const auto set = [&](const std::string &name, const std::string &value) {
    if (takes(name, value))
      m_document.setProperty(element, place, name, value);
  };
  const auto field = [&](const Property &property) {
    const std::string name = property.name;
    const std::string here = m_document.property(element, place, name);
    const Rml::Property *computed = drawn.GetProperty(name); // none for the ones that stand for several
    const std::string value = !here.empty() ? here : computed ? computed->ToString() : std::string();
    ImGui::PushID(property.name);
    if (here.empty())
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    float amount = 0.0f;
    std::string unit;
    if (property.kind == Kind::Choice) {
      if (ImGui::BeginCombo("##value", value.c_str())) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_CheckMark]);
        const std::string choices = property.choices;
        for (size_t at = 0; at < choices.size();) {
          const size_t end = std::min(choices.find('|', at), choices.size());
          const std::string choice = choices.substr(at, end - at);
          if (ImGui::Selectable(choice.c_str(), choice == value))
            set(name, choice);
          at = end + 1;
        }
        ImGui::PopStyleColor();
        ImGui::EndCombo();
      }
    } else if (property.kind == Kind::Color) {
      Rml::PropertyDictionary parsed;
      Rml::Colourb color(255, 255, 255, 255);
      if (Rml::StyleSheetSpecification::ParsePropertyDeclaration(parsed, name, value))
        if (const Rml::Property *one = parsed.GetProperty(Rml::StyleSheetSpecification::GetPropertyId(name)))
          color = one->Get<Rml::Colourb>();
      float parts[4] = {color.red / 255.0f, color.green / 255.0f, color.blue / 255.0f, color.alpha / 255.0f};
      if (ImGui::ColorEdit4("##value", parts, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayHex)) {
        char text[16];
        const auto byte = [&parts](int i) { return static_cast<int>(std::lround(parts[i] * 255.0f)); };
        std::snprintf(text, sizeof(text), "#%02x%02x%02x%02x", byte(0), byte(1), byte(2), byte(3));
        set(name, std::string(text, byte(3) == 255 ? 7 : 9));
      }
    } else if (property.kind == Kind::Length && splitLength(value, amount, unit)) {
      const float full = ImGui::CalcItemWidth(), units = ui(52.0f);
      ImGui::SetNextItemWidth(full - units - ImGui::GetStyle().ItemInnerSpacing.x);
      if (ImGui::DragFloat("##value", &amount, unit == "em" ? 0.02f : 0.5f, 0.0f, 0.0f, "%.6g"))
        set(name, number(amount) + unit);
      ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
      ImGui::SetNextItemWidth(units);
      if (ImGui::BeginCombo("##unit", unit.c_str(), ImGuiComboFlags_NoArrowButton)) {
        for (const char *other : {"dp", "%", "px", "em", "vw", "vh"})
          if (ImGui::Selectable(other, unit == other))
            set(name, number(amount) + other);
        if (ImGui::Selectable("auto"))
          set(name, "auto");
        ImGui::EndCombo();
      }
    } else {
      std::string text = value;
      if (ImGui::InputText("##value", &text)) {
        if (text.empty())
          m_document.setProperty(element, place, name, "");
        else
          set(name, text);
      }
      if (ImGui::IsItemActive() && ImGui::IsItemEdited() && !text.empty() && !takes(name, text))
        ImGui::SetTooltip("Not a value for %s yet", property.name);
    }
    if (here.empty())
      ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    if (here.empty()) {
      ImGui::TextDisabled("%s", property.label);
    } else {
      if (ImGui::SmallButton("x"))
        m_document.setProperty(element, place, name, "");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Takes it out of here");
      ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
      ImGui::TextUnformatted(property.label);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s%s", property.name, here.empty() ? ": set in another rule, or as RmlUi has it" : "");
    ImGui::PopID();
  };

  for (const Group &group : groups()) {
    const bool set_ = std::any_of(group.properties.begin(), group.properties.end(), [&](const Property &property) {
      return !m_document.property(element, place, property.name).empty();
    });
    if (ImGui::CollapsingHeader(group.title, set_ ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
      ImGui::PushID(group.title);
      for (const Property &property : group.properties)
        field(property);
      ImGui::PopID();
    }
  }
  if (ImGui::CollapsingHeader("Others", ImGuiTreeNodeFlags_DefaultOpen)) {
    std::vector<std::string> names;
    for (const uiSource::Declaration &one : m_document.properties(element, place))
      if (!isListed(one.name) && std::find(names.begin(), names.end(), one.name) == names.end())
        names.push_back(one.name);
    for (const std::string &name : names)
      field({name.c_str(), name.c_str(), Kind::Text, ""});
    ImGui::SetNextItemWidth(ui(110.0f));
    ImGui::InputTextWithHint("##name", "property", &m_newName);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::SetNextItemWidth(-ui(50.0f));
    const bool entered =
        ImGui::InputTextWithHint("##newValue", "value", &m_newValue, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    if ((ImGui::Button("Add##property") || entered) && !m_newName.empty()) {
      if (takes(m_newName, m_newValue)) {
        m_document.setProperty(element, place, m_newName, m_newValue);
        m_newName.clear();
        m_newValue.clear();
      } else {
        m_editor.setStatus("RmlUi has no " + m_newName + ": " + m_newValue, true);
      }
    }
  }
}
