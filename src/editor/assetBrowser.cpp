// The asset browser panel (see assetBrowser.h).

#include "editor/assetBrowser.h"

#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/shaderGraph.h"
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_misc.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <imgui/imgui.h>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {
constexpr size_t kMaxEntries = 50000; // a folder with more than this is not an asset folder

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

ImVec4 colorOf(AssetBrowser::Kind kind) {
  switch (kind) {
  case AssetBrowser::Kind::Folder:
    return ImVec4(0.95f, 0.8f, 0.4f, 1.0f);
  case AssetBrowser::Kind::Model:
    return ImVec4(0.55f, 0.8f, 1.0f, 1.0f);
  case AssetBrowser::Kind::Prefab:
    return ImVec4(0.45f, 0.65f, 1.0f, 1.0f);
  case AssetBrowser::Kind::Scene:
    return ImVec4(0.7f, 0.9f, 0.5f, 1.0f);
  case AssetBrowser::Kind::Sound:
    return ImVec4(0.95f, 0.6f, 0.9f, 1.0f);
  case AssetBrowser::Kind::Script:
    return ImVec4(0.6f, 0.95f, 0.8f, 1.0f);
  case AssetBrowser::Kind::Shader:
    return ImVec4(0.8f, 0.7f, 1.0f, 1.0f);
  case AssetBrowser::Kind::Material:
    return ImVec4(1.0f, 0.55f, 0.55f, 1.0f);
  case AssetBrowser::Kind::Texture:
    return ImVec4(1.0f, 0.7f, 0.5f, 1.0f);
  case AssetBrowser::Kind::UI:
    return ImVec4(0.85f, 0.85f, 0.6f, 1.0f);
  case AssetBrowser::Kind::Animator:
    return ImVec4(0.95f, 0.75f, 0.55f, 1.0f);
  case AssetBrowser::Kind::Behavior:
    return ImVec4(0.55f, 0.85f, 0.65f, 1.0f);
  case AssetBrowser::Kind::Other:
    break;
  }
  return ImVec4(0.6f, 0.6f, 0.6f, 1.0f);
}
} // namespace

std::optional<AssetBrowser::ModelMaterial> AssetBrowser::modelMaterialOf(const std::string &path) {
  const size_t mark = path.rfind('#');
  if (mark == std::string::npos || mark + 1 == path.size() || path.size() - mark > 7 ||
      !std::all_of(path.begin() + static_cast<std::ptrdiff_t>(mark) + 1, path.end(),
                   [](unsigned char c) { return std::isdigit(c) != 0; }))
    return std::nullopt;
  const std::string model = path.substr(0, mark);
  if (classify(model) != Kind::Model)
    return std::nullopt;
  return ModelMaterial{model, std::stoi(path.substr(mark + 1))};
}

AssetBrowser::Kind AssetBrowser::classify(const std::string &relativePath) {
  const std::string extension = lower(fs::path(relativePath).extension().generic_string());
  if (extension == ".obj" || extension == ".glb" || extension == ".gltf")
    return Kind::Model;
  if (modelMaterialOf(relativePath))
    return Kind::Material;
  if (extension == ".json") {
    const std::string name = lower(fs::path(relativePath).filename().generic_string());
    if (name.size() > 17 && name.compare(name.size() - 17, 17, ".shadergraph.json") == 0)
      return Kind::Shader;
    if (name.size() > 9 && name.compare(name.size() - 9, 9, ".mat.json") == 0)
      return Kind::Material;
    if (name.size() > 14 && name.compare(name.size() - 14, 14, ".behavior.json") == 0)
      return Kind::Behavior;
    // The folder it is in says what it is, the nearest of them winning: "scenes/a.json", and a game's own
    // "games/knight/scenes/streaming/area_a.json" or "games/aliens/prefabs/alien.json" as well
    const fs::path folder = fs::path(relativePath).parent_path();
    std::vector<std::string> parts;
    for (const fs::path &part : folder)
      parts.push_back(part.generic_string());
    for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
      if (*part == "prefabs")
        return Kind::Prefab;
      if (*part == "scenes")
        return Kind::Scene;
      if (*part == "animators")
        return Kind::Animator;
    }
    return Kind::Other;
  }
  if (extension == ".wav" || extension == ".mp3" || extension == ".ogg" || extension == ".flac")
    return Kind::Sound;
  if (extension == ".lua")
    return Kind::Script;
  if (extension == ".glsl")
    return Kind::Shader;
  if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" ||
      extension == ".bmp" || extension == ".hdr")
    return Kind::Texture;
  if (extension == ".rml" || extension == ".rcss" || extension == ".ttf" || extension == ".otf")
    return Kind::UI;
  return Kind::Other;
}

const char *AssetBrowser::kindName(Kind kind) {
  switch (kind) {
  case Kind::Folder:
    return "Folder";
  case Kind::Model:
    return "Model";
  case Kind::Prefab:
    return "Prefab";
  case Kind::Scene:
    return "Scene";
  case Kind::Sound:
    return "Sound";
  case Kind::Script:
    return "Script";
  case Kind::Shader:
    return "Shader";
  case Kind::Material:
    return "Material";
  case Kind::Texture:
    return "Texture";
  case Kind::Behavior:
    return "Behavior";
  case Kind::UI:
    return "UI";
  case Kind::Animator:
    return "Animator";
  case Kind::Other:
    break;
  }
  return "Other";
}

std::string AssetBrowser::rootPath() {
  fs::path root = fs::path(EngineConfig::resolvePath(EngineConfig::ASSETS_PREFIX)).lexically_normal();
  if (!root.has_filename())
    root = root.parent_path();
  return root.generic_string();
}

std::string AssetBrowser::fileUrl(const std::string &path) {
  std::error_code error;
  fs::path absolute = fs::absolute(path, error);
  if (error)
    absolute = path;
  const std::string generic = absolute.generic_string();
  std::string url = generic.rfind('/', 0) == 0 ? "file://" : "file:///";
  for (unsigned char c : generic) {
    if (std::isalnum(c) || std::strchr("/-._~:", c)) {
      url += static_cast<char>(c);
    } else {
      static const char *hex = "0123456789ABCDEF";
      url += '%';
      url += hex[c >> 4];
      url += hex[c & 15];
    }
  }
  return url;
}

void AssetBrowser::revealInFileManager(const std::string &absolutePath) {
  std::error_code error;
  fs::path folder = fs::path(absolutePath);
  if (!fs::is_directory(folder, error))
    folder = folder.parent_path();
  if (!SDL_OpenURL(fileUrl(folder.generic_string()).c_str()))
    LOG_W("[Assets] Could not show %s: %s", folder.generic_string().c_str(), SDL_GetError());
}

std::vector<std::string> AssetBrowser::listFiles(Kind kind) {
  std::vector<std::string> files;
  std::unordered_set<std::string> known;
  for (const std::string &folder : EngineConfig::resolveFolders(EngineConfig::ASSETS_PREFIX)) {
    const fs::path root = fs::path(folder).lexically_normal();
    std::error_code error;
    size_t visited = 0;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end && ++visited < kMaxEntries; it.increment(error)) {
      const std::string name = it->path().filename().generic_string();
      std::error_code entryError;
      if (name.empty() || name[0] == '.') {
        if (it->is_directory(entryError))
          it.disable_recursion_pending();
        continue;
      }
      if (it->is_directory(entryError))
        continue;
      std::string path = it->path().lexically_relative(root).generic_string();
      if (classify(path) == kind && known.insert(path).second)
        files.push_back(std::move(path));
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}

void AssetBrowser::scan() {
  const auto start = std::chrono::steady_clock::now();
  m_entries.clear();
  // The examples' folder too, when there is one: the game's own file or folder wins over one of the same path
  std::vector<fs::path> roots;
  for (const std::string &folder : EngineConfig::resolveFolders(EngineConfig::ASSETS_PREFIX))
    roots.push_back(fs::path(folder).lexically_normal());
  std::unordered_set<std::string> known;
  for (const fs::path &root : roots) {
    std::error_code error;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
      const std::string name = it->path().filename().generic_string();
      std::error_code entryError;
      const bool directory = it->is_directory(entryError);
      if (name.empty() || name[0] == '.') { // .DS_Store, .git...
        if (directory)
          it.disable_recursion_pending();
        continue;
      }
      Entry entry;
      entry.path = it->path().lexically_relative(root).generic_string();
      if (!known.insert(entry.path).second)
        continue;
      entry.name = name;
      const size_t slash = entry.path.rfind('/');
      entry.folder = slash == std::string::npos ? std::string() : entry.path.substr(0, slash);
      entry.kind = directory ? Kind::Folder : classify(entry.path);
      m_entries.push_back(std::move(entry));
      if (m_entries.size() >= kMaxEntries)
        break;
    }
  }
  m_scanned = true;
  m_dirty = false;
  ++m_generation;
  m_scanSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  m_lastScanTime = ImGui::GetTime();
}

void AssetBrowser::rebuildRows() {
  m_rows.clear();
  const std::string needle = lower(m_search);
  const bool searching = !needle.empty();
  const bool filtering = m_filter >= 0;
  for (size_t i = 0; i < m_entries.size(); ++i) {
    const Entry &entry = m_entries[i];
    const bool kindShown = m_filter < 0 || static_cast<int>(entry.kind) == m_filter;
    if (searching) {
      if (entry.kind != Kind::Folder && kindShown && lower(entry.path).find(needle) != std::string::npos)
        m_rows.push_back({static_cast<int>(i)});
    } else if (filtering) {
      // A kind alone: every file of it in this folder and the ones below (the Folder column tells where)
      const bool below = m_folder.empty() || entry.folder == m_folder ||
                         entry.folder.compare(0, m_folder.size() + 1, m_folder + "/") == 0;
      if (entry.kind != Kind::Folder && kindShown && below)
        m_rows.push_back({static_cast<int>(i)});
    } else if (entry.folder == m_folder) {
      m_rows.push_back({static_cast<int>(i)});
    }
  }
  const bool flat = searching || filtering;
  std::sort(m_rows.begin(), m_rows.end(), [&](const Row &a, const Row &b) {
    const Entry &x = m_entries[a.entry], &y = m_entries[b.entry];
    if ((x.kind == Kind::Folder) != (y.kind == Kind::Folder))
      return x.kind == Kind::Folder;
    return lower(flat ? x.path : x.name) < lower(flat ? y.path : y.name);
  });
  m_shownFiles = m_rows.size();
  if (!m_open.empty()) {
    std::vector<Row> files;
    files.swap(m_rows);
    for (const Row &file : files) {
      m_rows.push_back(file);
      const auto open = m_open.find(m_entries[file.entry].path);
      for (size_t i = 0; open != m_open.end() && i < open->second.materials.size(); ++i)
        m_rows.push_back({file.entry, static_cast<int>(i)});
    }
  }
  m_rowsFolder = m_folder;
  m_rowsSearch = m_search;
  m_rowsFilter = m_filter;
  m_rowsGeneration = m_generation;
}

void AssetBrowser::setOpen(const std::string &model, bool open) {
  if (open)
    m_open.try_emplace(model);
  else
    m_open.erase(model);
  m_rowsFilter = -2; // the rows change
}

// The materials of the models just opened, once their files are read
void AssetBrowser::readOpenModels() {
  if (!modelMaterials)
    return;
  for (auto &[model, open] : m_open) {
    if (open.read)
      continue;
    if (std::optional<std::vector<MaterialName>> materials = modelMaterials(model)) {
      open.materials = std::move(*materials);
      open.read = true;
      m_rowsFilter = -2;
    }
  }
}

std::string AssetBrowser::pathOf(const Row &row) const {
  const std::string &path = m_entries[row.entry].path;
  const auto open = m_open.find(path);
  return row.material < 0 || open == m_open.end() ? path
                                                  : modelMaterialPath(path, open->second.materials[row.material].index);
}

std::vector<std::string> AssetBrowser::shownRows(const std::string &folder, int filter, const std::string &search) {
  if (m_dirty || !m_scanned) {
    scan();
    m_dirty = false;
  }
  m_folder = folder;
  m_filter = filter;
  std::snprintf(m_search, sizeof(m_search), "%s", search.c_str());
  readOpenModels();
  rebuildRows();
  std::vector<std::string> paths;
  for (const Row &row : m_rows)
    paths.push_back(pathOf(row));
  return paths;
}

void AssetBrowser::reveal(const std::string &relativePath) {
  const size_t slash = relativePath.rfind('/');
  m_folder = slash == std::string::npos ? std::string() : relativePath.substr(0, slash);
  m_filter = -1;
  m_search[0] = '\0';
  m_selected = relativePath;
  m_scrollTo = relativePath;
}

AssetBrowser::Event AssetBrowser::draw(bool appFocused) {
  Event event;
  // Listed again: asked for, focus came back (files may have changed meanwhile), or a while has passed (longer for
  // a listing that took long)
  if (appFocused && !m_wasFocused)
    m_dirty = true;
  m_wasFocused = appFocused;
  if (!m_scanned || m_dirty || ImGui::GetTime() - m_lastScanTime > std::max(5.0, m_scanSeconds * 50.0))
    scan();
  readOpenModels();

  if (ImGui::SmallButton("Refresh"))
    m_dirty = true;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("List the assets folder again (it is also listed when the window gets focus back)");
  struct FilterChoice {
    const char *label;
    int kind;
  };
  static const FilterChoice filters[] = {{"All", -1},
                                         {"Models", static_cast<int>(Kind::Model)},
                                         {"Prefabs", static_cast<int>(Kind::Prefab)},
                                         {"Scenes", static_cast<int>(Kind::Scene)},
                                         {"Sounds", static_cast<int>(Kind::Sound)},
                                         {"Scripts", static_cast<int>(Kind::Script)},
                                         {"Shaders", static_cast<int>(Kind::Shader)},
                                         {"Materials", static_cast<int>(Kind::Material)},
                                         {"Textures", static_cast<int>(Kind::Texture)},
                                         {"UI", static_cast<int>(Kind::UI)},
                                         {"Animators", static_cast<int>(Kind::Animator)},
                                         {"Behaviors", static_cast<int>(Kind::Behavior)}};
  for (const FilterChoice &filter : filters) {
    ImGui::SameLine();
    const bool active = m_filter == filter.kind;
    if (active)
      ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::SmallButton(filter.label))
      m_filter = filter.kind;
    if (active)
      ImGui::PopStyleColor();
  }

  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
  ImGui::InputTextWithHint("##assetSearch", "Search", m_search, sizeof(m_search));
  ImGui::SameLine();
  // The rows for this frame's folder, filter and search, before their counts are shown
  if (m_rowsGeneration != m_generation || m_rowsFolder != m_folder || m_rowsSearch != m_search ||
      m_rowsFilter != m_filter)
    rebuildRows();
  const bool searching = m_search[0] != '\0';
  if (searching) {
    ImGui::TextDisabled("%zu result(s) in all folders", m_shownFiles);
  } else {
    // Breadcrumbs: each part goes back to that folder
    if (ImGui::SmallButton("assets"))
      m_folder.clear();
    std::string walked;
    size_t begin = 0;
    int level = 0;
    while (begin < m_folder.size()) {
      size_t end = m_folder.find('/', begin);
      if (end == std::string::npos)
        end = m_folder.size();
      walked = m_folder.substr(0, end);
      ImGui::SameLine(0.0f, 2.0f);
      ImGui::TextUnformatted("/");
      ImGui::SameLine(0.0f, 2.0f);
      ImGui::PushID(level++);
      if (ImGui::SmallButton(m_folder.substr(begin, end - begin).c_str()))
        m_folder = walked;
      ImGui::PopID();
      begin = end + 1;
    }
    if (m_filter >= 0) {
      ImGui::SameLine();
      ImGui::TextDisabled("%zu here and in the folders below", m_shownFiles);
    }
  }

  if (m_rowsGeneration != m_generation || m_rowsFolder != m_folder || m_rowsSearch != m_search ||
      m_rowsFilter != m_filter)
    rebuildRows();

  constexpr ImGuiTableFlags kTable = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                     ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV;
  if (!ImGui::BeginTable("##assetRows", 3, kTable, ImVec2(0.0f, 0.0f)))
    return event;
  ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 3.0f);
  ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthStretch, 1.0f);
  ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch, 2.0f);
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableHeadersRow();

  // A row up, unless at the top
  if (!searching && !m_folder.empty()) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (ImGui::Selectable("..##up", false,
                          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      const size_t slash = m_folder.rfind('/');
      m_folder = slash == std::string::npos ? std::string() : m_folder.substr(0, slash);
    }
  }

  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(m_rows.size()));
  while (clipper.Step()) {
    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      ImGui::PushID(pathOf(m_rows[row]).c_str()); // the same while other rows open and close
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      drawRow(row, event);
      ImGui::PopID();
    }
  }
  if (m_rows.empty()) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if (m_entries.empty())
      ImGui::TextDisabled("No assets in %s", rootPath().c_str());
    else
      ImGui::TextDisabled("Nothing here");
  }
  if (!searching && ImGui::BeginPopupContextWindow("##assetEmptyMenu", ImGuiPopupFlags_MouseButtonRight |
                                                                           ImGuiPopupFlags_NoOpenOverItems)) {
    if (ImGui::BeginMenu("Create")) {
      if (ImGui::MenuItem("Material"))
        event = {Event::Type::CreateMaterial, m_folder, Kind::Material};
      if (ImGui::MenuItem("Shader Graph"))
        event = {Event::Type::CreateShaderGraph, m_folder, Kind::Shader};
      if (ImGui::MenuItem("UI"))
        event = {Event::Type::CreateUi, m_folder, Kind::UI};
      if (ImGui::MenuItem("Behavior Tree"))
        event = {Event::Type::CreateBehavior, m_folder, Kind::Behavior};
      ImGui::EndMenu();
    }
    ImGui::EndPopup();
  }
  ImGui::EndTable();
  return event;
}

// The arrow of a model's row, which opens it on its materials
void AssetBrowser::drawArrow(const Entry &model) {
  const auto found = m_open.find(model.path);
  const bool open = found != m_open.end();
  const bool none = open && found->second.read && found->second.materials.empty();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f)); // as tall as the text
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  if (ImGui::ArrowButton("##open", open ? ImGuiDir_Down : ImGuiDir_Right))
    setOpen(model.path, !open);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", none   ? "It has no materials of its own"
                            : open ? "Hide its materials"
                                   : "Show its materials");
}

void AssetBrowser::drawRow(int index, Event &event) {
  const Entry &entry = m_entries[m_rows[index].entry];
  if (m_rows[index].material >= 0) {
    // (none when the row was closed just above, in this frame)
    if (const auto open = m_open.find(entry.path); open != m_open.end())
      drawMaterialRow(entry, open->second.materials[m_rows[index].material], event);
    return;
  }
  const float side = ImGui::GetTextLineHeight();
  // A slot before every name, so they line up: a model's arrow, a material's sphere
  if (entry.kind == Kind::Model && modelMaterials)
    drawArrow(entry);
  else if (entry.kind == Kind::Material && materialIcon)
    materialIcon(entry.path, side);
  else
    ImGui::Dummy(ImVec2(side, side));
  ImGui::SameLine(0.0f, 4.0f);
  ImGui::PushStyleColor(ImGuiCol_Text, colorOf(entry.kind));
  const bool selected = entry.path == m_selected;
  if (ImGui::Selectable(entry.name.c_str(), selected,
                        ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
    m_selected = entry.path;
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (entry.kind == Kind::Folder) {
        m_folder = entry.path;
        m_search[0] = '\0';
      } else {
        event = {Event::Type::Open, entry.path, entry.kind};
      }
    }
  }
  ImGui::PopStyleColor();
  if (m_scrollTo == entry.path) {
    ImGui::SetScrollHereY();
    m_scrollTo.clear();
  }

  if (entry.kind != Kind::Folder && ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload(kPayload, entry.path.c_str(), entry.path.size() + 1);
    ImGui::Text("%s  (%s)", entry.name.c_str(), kindName(entry.kind));
    switch (entry.kind) {
    case Kind::Model:
    case Kind::Prefab:
      ImGui::TextDisabled("Drop in the view to place it");
      break;
    case Kind::Script:
      ImGui::TextDisabled("Drop on an entity to give it this script");
      break;
    case Kind::Behavior:
      ImGui::TextDisabled("Double-click to edit; drop on an entity to have it decide what it does");
      break;
    case Kind::Sound:
      ImGui::TextDisabled("Drop on an entity to give it this sound");
      break;
    case Kind::Shader:
      ImGui::TextDisabled(isShaderGraphPath(entry.path) ? "Double-click to edit; drop on a part's Shader field"
                                                        : "Drop on a part's Shader field (Material section)");
      break;
    case Kind::Material:
      ImGui::TextDisabled("Drop on a model in the view, or on a part's Material field");
      break;
    case Kind::Texture:
      ImGui::TextDisabled("Drop on a texture slot of a part (Material section), or on the canvas of the UI Editor");
      break;
    case Kind::Scene:
      ImGui::TextDisabled("Drop in the view to load it");
      break;
    default:
      ImGui::TextDisabled("Nothing to do with it in the scene");
      break;
    }
    ImGui::EndDragDropSource();
  }

  if (ImGui::BeginPopupContextItem("##assetMenu")) {
    m_selected = entry.path;
    const char *openLabel = entry.kind == Kind::Folder                                  ? "Open"
                            : entry.kind == Kind::Scene                                 ? "Load scene"
                            : entry.kind == Kind::Script                                ? "Open in editor"
                            : (entry.kind == Kind::Model || entry.kind == Kind::Prefab) ? "Place in front of the camera"
                                                                                        : "Open";
    if (ImGui::MenuItem(openLabel)) {
      if (entry.kind == Kind::Folder) {
        m_folder = entry.path;
        m_search[0] = '\0';
      } else {
        event = {Event::Type::Open, entry.path, entry.kind};
      }
    }
    if (entry.kind == Kind::Prefab && ImGui::MenuItem("Select instances"))
      event = {Event::Type::SelectInstances, entry.path, entry.kind};
    if (entry.kind == Kind::Model && ImGui::MenuItem("Extract materials and textures"))
      event = {Event::Type::Extract, entry.path, entry.kind};
    if (entry.kind == Kind::Texture && ImGui::MenuItem("Create material from texture set"))
      event = {Event::Type::CreateMaterialFromTextureSet, entry.path, entry.kind};
    if (entry.kind == Kind::Folder) {
      ImGui::Separator();
      if (ImGui::BeginMenu("Create")) {
        if (ImGui::MenuItem("Material"))
          event = {Event::Type::CreateMaterial, entry.path, Kind::Material};
        if (ImGui::MenuItem("Shader Graph"))
          event = {Event::Type::CreateShaderGraph, entry.path, Kind::Shader};
        if (ImGui::MenuItem("UI"))
          event = {Event::Type::CreateUi, entry.path, Kind::UI};
        if (ImGui::MenuItem("Behavior Tree"))
          event = {Event::Type::CreateBehavior, entry.path, Kind::Behavior};
        ImGui::EndMenu();
      }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Reveal in file manager"))
      revealInFileManager(EngineConfig::resolveAsset(entry.path));
    if (ImGui::MenuItem("Copy relative path"))
      SDL_SetClipboardText(entry.path.c_str());
    ImGui::EndPopup();
  }

  ImGui::TableNextColumn();
  ImGui::TextColored(colorOf(entry.kind), "%s", kindName(entry.kind));
  ImGui::TableNextColumn();
  ImGui::TextDisabled("%s", entry.folder.c_str());
}

// A material inside a model: dragged like a file, which it becomes where it is dropped
void AssetBrowser::drawMaterialRow(const Entry &model, const MaterialName &material, Event &event) {
  const std::string path = modelMaterialPath(model.path, material.index);
  const float side = ImGui::GetTextLineHeight();
  ImGui::Dummy(ImVec2(side, side));
  ImGui::SameLine(0.0f, 4.0f);
  if (materialIcon) {
    materialIcon(path, side);
    ImGui::SameLine(0.0f, 4.0f);
  }
  ImGui::PushStyleColor(ImGuiCol_Text, colorOf(Kind::Material));
  if (ImGui::Selectable(material.name.c_str(), path == m_selected, ImGuiSelectableFlags_SpanAllColumns))
    m_selected = path;
  ImGui::PopStyleColor();
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload(kPayload, path.c_str(), path.size() + 1);
    ImGui::Text("%s  (%s of %s)", material.name.c_str(), kindName(Kind::Material), model.name.c_str());
    ImGui::TextDisabled("Drop on a model in the view, or on a part's Material field");
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginPopupContextItem("##assetMenu")) {
    m_selected = path;
    if (ImGui::MenuItem("Extract this material"))
      event = {Event::Type::Extract, path, Kind::Material};
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Writes it and its textures as files beside the model, which then uses them");
    ImGui::EndPopup();
  }
  ImGui::TableNextColumn();
  ImGui::TextColored(colorOf(Kind::Material), "%s", kindName(Kind::Material));
  ImGui::TableNextColumn();
  ImGui::TextDisabled("%s", model.path.c_str());
}
