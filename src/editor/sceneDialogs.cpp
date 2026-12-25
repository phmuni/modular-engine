#include "editor/sceneDialogs.h"

#include "editor/assetBrowser.h"
#include "editor/assetHistory.h"
#include "editor/editorUISystem.h"
#include "editor/sceneFiles.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

namespace {
void setName(char *buffer, size_t size, const std::string &text) {
  std::strncpy(buffer, text.c_str(), size - 1);
  buffer[size - 1] = '\0';
}
} // namespace

std::string SceneDialogs::findParentScene(const std::string &areaPath) {
  const std::string targetKey = SceneSerializer::sceneKey(areaPath);
  if (targetKey.empty())
    return {};
  std::error_code error;
  for (const std::string &root : EngineConfig::resolveFolders(EngineConfig::SCENES_DIR)) {
    for (const auto &entry : std::filesystem::recursive_directory_iterator(root, error)) {
      if (!entry.is_regular_file(error) || entry.path().extension() != ".json")
        continue;
      std::ifstream in(entry.path());
      if (!in)
        continue;
      const nlohmann::json parsed = nlohmann::json::parse(in, nullptr, false);
      if (parsed.is_discarded() || !parsed.is_object() || !parsed.contains("areas") || !parsed["areas"].is_array())
        continue;
      for (const auto &area : parsed["areas"]) {
        if (area.is_object() && area.contains("scene") && area["scene"].is_string() &&
            SceneSerializer::sceneKey(area["scene"].get<std::string>()) == targetKey)
          return EngineConfig::relativePath(entry.path().string());
      }
    }
  }
  return {};
}

void SceneDialogs::forgetParent() {
  m_parentKey.clear();
  m_parentStem.clear();
}

std::string SceneDialogs::parentOfActive(const EntityManager::Scene *active) {
  if (!active || active->kind != "area") {
    m_editingAreaParent.clear();
    forgetParent();
    return {};
  }
  if (!m_editingAreaParent.empty())
    return m_editingAreaParent;
  if (m_parentKey != active->key) {
    m_parentKey = active->key;
    const std::string parent = findParentScene(active->path);
    m_parentStem = parent.empty() ? std::string() : sceneFiles::stem(parent);
  }
  return m_parentStem;
}

void SceneDialogs::remember(const std::string &path) {
  if (path.empty())
    return;
  if (SceneSerializer::readKind(path) == "area")
    return; // Open Recent lists scenes only
  sceneFiles::pushRecent(m_recent, sceneFiles::normalized(path));
}

void SceneDialogs::request(Engine &engine, Action::Kind kind, const std::string &path) {
  if (engine.editing().isTesting())
    return;
  if (kind == Action::Kind::Open && !path.empty() && m_editingAreaParent.empty() &&
      SceneSerializer::readKind(path) == "area") {
    const std::string parent = findParentScene(path);
    if (!parent.empty()) {
      m_openArea.path = path;
      m_openArea.parent = parent;
      return;
    }
  }
  const Action action{kind, path};
  // Adding loses nothing; replacing loses every scene's changes, unloading the one scene's
  const bool unsaved = kind == Action::Kind::Add      ? false
                       : kind == Action::Kind::Unload ? engine.editing().isSceneDirty(path)
                                                      : engine.editing().isSceneDirty();
  if (unsaved)
    m_pending = action; // asked about first
  else
    perform(engine, action);
}

bool SceneDialogs::saveOne(Engine &engine, const std::string &scene) {
  if (engine.editing().saveOpenScene(scene)) {
    remember(scene);
    return true;
  }
  m_editor.setStatus("Could not save " + sceneFiles::displayName(scene), true);
  return false;
}

bool SceneDialogs::saveDirty(Engine &engine) {
  bool ok = true;
  for (const std::string &scene : engine.editing().dirtyScenes()) {
    if (scene.empty()) {
      m_editor.setStatus("Could not save: an open scene or Game layer has no file path", true);
      ok = false; // no file yet: only Save As can name it
    } else if (!saveOne(engine, scene)) {
      ok = false;
    }
  }
  return ok;
}

void SceneDialogs::perform(Engine &engine, const Action &action) {
  // Like the engine's undo history, which the scene change clears: asset edits of the old scene are not undone now
  m_history.clear();
  forgetParent();
  if (action.kind == Action::Kind::New) {
    engine.editing().newScene();
  } else if (action.kind == Action::Kind::Open) {
    engine.loadScene(action.path);
    if (sceneFiles::exists(action.path))
      remember(action.path);
  } else if (action.kind == Action::Kind::Add) {
    engine.loadSceneAdditive(action.path);
    if (sceneFiles::exists(action.path))
      remember(action.path);
  } else if (action.kind == Action::Kind::Unload) {
    if (!m_deletingArea.empty() && SceneSerializer::sceneKey(m_deletingArea) == SceneSerializer::sceneKey(action.path))
      removeArea(engine, m_deletingArea);
    m_deletingArea.clear();
    engine.unloadScene(action.path);
  }
}

void SceneDialogs::save(Engine &engine) {
  if (engine.editing().isTesting())
    return;
  forgetParent();
  const std::string active = engine.activeScene();
  // The other scenes with changes first; the active one is always written
  for (const std::string &scene : engine.editing().dirtyScenes()) {
    if (scene.empty() || scene == active)
      continue;
    saveOne(engine, scene);
  }
  if (active.empty()) {
    askSaveAs();
    return;
  }
  saveOne(engine, active);
}

bool SceneDialogs::saveAs(Engine &engine, const std::string &name, std::string *error) {
  if (engine.editing().isTesting()) {
    if (error)
      *error = kTestingTip;
    return false;
  }
  const std::string file = sceneFiles::fileName(name, error);
  if (file.empty())
    return false;
  const std::string path = std::string(EngineConfig::SCENES_DIR) + "/" + file;
  std::error_code ignored;
  std::filesystem::create_directories(EngineConfig::resolvePath(EngineConfig::SCENES_DIR), ignored);
  if (!engine.editing().saveScene(path)) {
    if (error)
      *error = "Could not write " + path;
    m_editor.setStatus("Could not write " + path, true);
    return false;
  }
  forgetParent();
  remember(path);
  return true;
}

bool SceneDialogs::duplicate(Engine &engine, const std::string &name, std::string *error) {
  auto fail = [&](const std::string &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (engine.editing().isTesting())
    return fail(kTestingTip);
  const std::string file = sceneFiles::fileName(name, error);
  if (file.empty())
    return false;
  const std::string current = engine.activeScene();
  const std::string path = current.substr(0, current.size() - sceneFiles::displayName(current).size()) + file;
  if (std::error_code ignored; std::filesystem::exists(EngineConfig::resolveAsset(path), ignored))
    return fail(file + " already exists");
  // Beside the original, which may be in the examples' assets: the path alone would put it in assets/
  const std::filesystem::path folder = std::filesystem::path(EngineConfig::resolveAsset(current)).parent_path();
  if (!engine.editing().saveScene(EngineConfig::relativePath((folder / file).string())))
    return fail("Could not write " + file);
  remember(engine.activeScene());
  m_assets.refresh();
  return true;
}

void SceneDialogs::drawName(Engine &engine) {
  NameDialog &dialog = m_name;
  if (dialog.path.empty())
    return;
  const char *title = dialog.duplicate ? "Duplicate Scene###sceneName" : "Rename###sceneName";
  if (dialog.request) {
    dialog.request = false;
    if (engine.editing().isTesting()) {
      dialog = NameDialog();
      return;
    }
    setName(dialog.name, sizeof(dialog.name), sceneFiles::stem(dialog.path) + (dialog.duplicate ? "_copy" : ""));
    dialog.error.clear();
    ImGui::OpenPopup(title);
  }
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    dialog = NameDialog();
    return;
  }
  const auto close = [&] {
    dialog = NameDialog();
    ImGui::CloseCurrentPopup();
  };
  if (!dialog.scripts.empty()) { // renamed: what is left to do by hand
    ImGui::TextUnformatted("Renamed. These scripts have the old name, and were not changed:");
    for (const std::string &script : dialog.scripts)
      ImGui::BulletText("%s", script.c_str());
    if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape))
      close();
    ImGui::EndPopup();
    return;
  }
  if (dialog.duplicate)
    ImGui::TextDisabled("Saves a copy of the scene and opens it");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered = ImGui::InputText("Name", dialog.name, sizeof(dialog.name),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  std::string reason;
  const bool valid = !sceneFiles::fileName(dialog.name, &reason).empty();
  const ImVec4 red(0.9f, 0.4f, 0.3f, 1.0f);
  if (!valid && dialog.name[0] != '\0')
    ImGui::TextColored(red, "%s", reason.c_str());
  if (!dialog.error.empty())
    ImGui::TextColored(red, "%s", dialog.error.c_str());
  ImGui::BeginDisabled(!valid);
  const bool pressed = ImGui::Button(dialog.duplicate ? "Duplicate" : "Rename");
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    close();
  } else if ((pressed || entered) && valid) {
    dialog.error.clear();
    if (dialog.duplicate) {
      if (duplicate(engine, dialog.name, &dialog.error))
        close();
    } else if (engine.editing().renameScene(dialog.path, dialog.name, &dialog.error, &dialog.scripts)) {
      m_assets.refresh();
      // The recent list and the area's parent follow
      const std::string before = sceneFiles::normalized(dialog.path);
      const std::string after =
          before.substr(0, before.size() - sceneFiles::displayName(before).size()) + sceneFiles::fileName(dialog.name);
      std::replace(m_recent.begin(), m_recent.end(), before, after);
      if (m_editingAreaParent == sceneFiles::stem(before))
        m_editingAreaParent = sceneFiles::stem(after);
      if (dialog.scripts.empty())
        close();
    }
  }
  ImGui::EndPopup();
}

void SceneDialogs::removeArea(Engine &engine, const std::string &scene) {
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active)
    return;
  SceneWorld edited = active->world;
  const std::string key = SceneSerializer::sceneKey(scene);
  edited.areas.erase(
      std::remove_if(edited.areas.begin(), edited.areas.end(),
                     [&](const SceneArea &area) { return SceneSerializer::sceneKey(area.scene) == key; }),
      edited.areas.end());
  m_editor.deselectArea();
  m_editor.setAreaPinned(engine, scene, false);
  engine.editing().setSceneWorld(active->path, edited);
}

void SceneDialogs::deleteArea(Engine &engine, const std::string &scene) {
  if (engine.editing().isTesting())
    return;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *open = entities.findScene(entities.findSceneByKey(SceneSerializer::sceneKey(scene)));
  const std::string area = scene; // the caller's may be in the list this changes
  if (!open) {
    removeArea(engine, area);
    return;
  }
  m_deletingArea = area;
  request(engine, Action::Kind::Unload, open->path);
}

void SceneDialogs::askSaveAsOrCopy(Engine &engine) {
  if (engine.editing().isTesting())
    return;
  if (engine.activeScene().empty())
    askSaveAs();
  else
    askDuplicate(engine.activeScene());
}

void SceneDialogs::deleteRequestedArea(Engine &engine) {
  if (m_areaToDelete.empty())
    return;
  deleteArea(engine, m_areaToDelete);
  m_areaToDelete.clear();
}

void SceneDialogs::draw(Engine &engine) {
  drawUnsavedQuestion(engine);
  drawQuit(engine);
  drawOpen(engine);
  drawOpenArea(engine);
  drawSaveAs(engine);
  drawName(engine);
}

void SceneDialogs::drawOpen(Engine &engine) {
  constexpr const char *kTitle = "Open Scene";
  if (m_openRequest) {
    m_openRequest = false;
    if (!engine.editing().isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  // Every scene of the assets, in any "scenes" folder (a game's own too, as games/knight/scenes), as the Assets panel
  // sorts them; areas open through their scene, so they are left out
  const std::string current = SceneSerializer::sceneKey(engine.activeScene());
  if (ImGui::IsWindowAppearing()) { // read once as it opens: each file is looked into for its kind
    m_openFiles.clear();
    for (const std::string &file : AssetBrowser::listFiles(AssetBrowser::Kind::Scene)) {
      const std::string kind = SceneSerializer::readKind(std::string(EngineConfig::ASSETS_PREFIX) + file);
      if (kind != "area" && kind != "game")
        m_openFiles.push_back(file);
    }
  }
  ImGui::TextDisabled("Scenes in the assets (area files hidden)");
  ImGui::BeginChild("##openSceneList", ImVec2(ImGui::GetFontSize() * 28.0f, ImGui::GetFontSize() * 14.0f), true);
  bool any = false;
  for (const std::string &file : m_openFiles) {
    const std::string scene = std::string(EngineConfig::ASSETS_PREFIX) + file;
    any = true;
    if (ImGui::Selectable(file.c_str(), SceneSerializer::sceneKey(scene) == current)) {
      ImGui::CloseCurrentPopup();
      request(engine, Action::Kind::Open, scene);
    }
  }
  if (!any)
    ImGui::TextDisabled("No scenes found");
  ImGui::EndChild();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void SceneDialogs::drawOpenArea(Engine &engine) {
  if (m_openArea.path.empty())
    return;
  constexpr const char *kTitle = "Open Area";
  if (!ImGui::IsPopupOpen(kTitle))
    ImGui::OpenPopup(kTitle);
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const std::string parentName = sceneFiles::stem(m_openArea.parent);
  ImGui::Text("This is an area of scene %s. Open the scene?", parentName.c_str());
  if (ImGui::Button(("Open " + parentName).c_str())) {
    const std::string parent = m_openArea.parent;
    m_openArea.path.clear();
    m_openArea.parent.clear();
    m_editingAreaParent.clear();
    ImGui::CloseCurrentPopup();
    request(engine, Action::Kind::Open, parent);
  }
  ImGui::SameLine();
  if (ImGui::Button("Edit Area Alone")) {
    const std::string area = m_openArea.path;
    m_editingAreaParent = parentName;
    m_openArea.path.clear();
    m_openArea.parent.clear();
    ImGui::CloseCurrentPopup();
    request(engine, Action::Kind::Open, area);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_openArea.path.clear();
    m_openArea.parent.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void SceneDialogs::drawUnsavedQuestion(Engine &engine) {
  if (!pending())
    return;
  if (engine.editing().isTesting()) { // Play was pressed with the question open
    m_pending = Action();
    m_deletingArea.clear();
    return;
  }
  constexpr const char *kTitle = "Unsaved changes";
  if (!ImGui::IsPopupOpen(kTitle))
    ImGui::OpenPopup(kTitle);
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const bool isNew = m_pending.kind == Action::Kind::New;
  const bool isUnload = m_pending.kind == Action::Kind::Unload;
  const size_t open = engine.loadedScenes().size();
  if (isUnload)
    ImGui::Text("%s has changes that are not saved.", sceneFiles::displayName(m_pending.path).c_str());
  else
    ImGui::Text(open > 1 ? "The scenes have changes that are not saved." : "The scene has changes that are not saved.");
  if (isNew)
    ImGui::TextDisabled("Start a new scene anyway?");
  else if (isUnload)
    ImGui::TextDisabled("Unload it anyway?");
  else
    ImGui::TextDisabled("Open %s anyway?", m_pending.path.c_str());
  // The active scene with no file yet is named by Save As; an unload of one has no file to save to
  const bool activeUntitled = !isUnload && engine.activeScene().empty() && engine.editing().isSceneDirty("");
  const char *saveLabel = isNew ? "Save and start new" : isUnload ? "Save and unload" : "Save and open";
  ImGui::BeginDisabled(isUnload && m_pending.path.empty());
  if (ImGui::Button(saveLabel)) {
    const Action action = m_pending;
    m_pending = Action();
    ImGui::CloseCurrentPopup();
    if (isUnload) {
      if (engine.editing().saveOpenScene(action.path))
        perform(engine, action);
      m_deletingArea.clear(); // not saved: not deleted either
    } else if (activeUntitled) {
      saveDirty(engine); // the others; Save As names the active one, then goes on
      m_afterSaveAs = action;
      askSaveAs();
    } else if (saveDirty(engine)) {
      perform(engine, action);
    }
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    if (isUnload && m_pending.path.empty())
      ImGui::SetTooltip("This scene has no file yet: make it the active one and use Save As");
    else if (activeUntitled)
      ImGui::SetTooltip("The active scene has no file yet: Save As asks for a name first");
  }
  ImGui::SameLine();
  if (ImGui::Button(isNew ? "Start new without saving" : isUnload ? "Unload without saving" : "Open without saving")) {
    const Action action = m_pending;
    m_pending = Action();
    ImGui::CloseCurrentPopup();
    perform(engine, action);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    m_pending = Action();
    m_deletingArea.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

bool SceneDialogs::askBeforeQuit(Engine &engine) {
  // In a game for players there is no editor to ask in, nor anything to save: what the game did to its scene would hold
  // the window open for ever
  if (!Engine::developerTools() || m_quitConfirmed || m_editor.unsavedChanges(engine).empty())
    return false;
  m_quitPrompt = true;
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true); // the panels, to ask
  m_editor.setMaximized(false);
  return true;
}

// Closing the window with something unsaved: the engine keeps running (setQuitGuard) and this asks first
void SceneDialogs::drawQuit(Engine &engine) {
  constexpr const char *kTitle = "Quit without saving?";
  if (!m_quitPrompt)
    return;
  if (!ImGui::IsPopupOpen(kTitle))
    ImGui::OpenPopup(kTitle);
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const std::vector<std::string> items = m_editor.unsavedChanges(engine);
  ImGui::TextUnformatted("These have changes that are not saved:");
  for (const std::string &item : items)
    ImGui::BulletText("%s", item.c_str());
  // The ragdoll and animator files are saved from their own panels, which know what to write
  const bool onlyScenesAndMaterials = std::none_of(items.begin(), items.end(), [](const std::string &item) {
    return item.rfind("Ragdoll ", 0) == 0 || item.rfind("Animator ", 0) == 0 || item.rfind("Shader graph ", 0) == 0;
  });
  const bool untitled = engine.editing().isSceneDirty("") && engine.activeScene().empty();
  auto quit = [&]() {
    m_quitPrompt = false;
    m_quitConfirmed = true;
    ImGui::CloseCurrentPopup();
    engine.quit();
  };
  ImGui::BeginDisabled(!onlyScenesAndMaterials || untitled);
  if (ImGui::Button("Save and quit")) {
    bool saved = saveDirty(engine);
    saved = m_editor.materials().saveDirty(engine) && saved;
    if (saved)
      quit();
    else
      m_editor.setStatus("Could not save everything: nothing was closed", true);
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && (!onlyScenesAndMaterials || untitled))
    ImGui::SetTooltip(
        untitled ? "The scene has no file yet: Cancel and use Save As"
                 : "Save the ragdoll, animator and shader graph files from their panels, or quit without saving");
  ImGui::SameLine();
  if (ImGui::Button("Quit without saving"))
    quit();
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_quitPrompt = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void SceneDialogs::drawSaveAs(Engine &engine) {
  constexpr const char *kTitle = "Save Scene As";
  if (m_saveAs.request) {
    m_saveAs.request = false;
    if (!engine.editing().isTesting()) {
      // Starts from the current name, so Save As on a saved scene makes a copy under another one
      const std::string stem =
          engine.activeScene().empty() ? std::string() : std::filesystem::path(engine.activeScene()).stem().string();
      setName(m_saveAs.name, sizeof(m_saveAs.name), stem);
      m_saveAs.overwrite.clear();
      m_saveAs.error.clear();
      ImGui::OpenPopup(kTitle);
    }
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  auto finish = [&](const std::string &name) {
    if (saveAs(engine, name, &m_saveAs.error)) {
      const Action after = m_afterSaveAs;
      m_afterSaveAs = Action();
      ImGui::CloseCurrentPopup();
      if (after.kind != Action::Kind::None) {
        saveDirty(engine);
        perform(engine, after);
      }
    }
  };

  if (!m_saveAs.overwrite.empty()) {
    ImGui::Text("%s already exists. Replace it?", m_saveAs.overwrite.c_str());
    if (ImGui::Button("Replace")) {
      const std::string name = m_saveAs.overwrite;
      m_saveAs.overwrite.clear();
      finish(name);
    }
    ImGui::SameLine();
    if (ImGui::Button("Back"))
      m_saveAs.overwrite.clear();
    ImGui::EndPopup();
    return;
  }

  ImGui::TextDisabled("Saved in %s", EngineConfig::SCENES_DIR);
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered =
      ImGui::InputText("Name", m_saveAs.name, sizeof(m_saveAs.name), ImGuiInputTextFlags_EnterReturnsTrue);
  std::string reason;
  const std::string file = sceneFiles::fileName(m_saveAs.name, &reason);
  const ImVec4 red(0.9f, 0.4f, 0.3f, 1.0f);
  if (file.empty() && m_saveAs.name[0] != '\0')
    ImGui::TextColored(red, "%s", reason.c_str());
  if (!m_saveAs.error.empty())
    ImGui::TextColored(red, "%s", m_saveAs.error.c_str());

  const auto scenes = engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR);
  ImGui::Text("Existing scenes");
  ImGui::BeginChild("##saveAsList", ImVec2(ImGui::GetFontSize() * 22.0f, ImGui::GetFontSize() * 8.0f), true);
  for (const std::string &scene : scenes) {
    const std::string label = sceneFiles::displayName(scene);
    if (ImGui::Selectable(label.c_str(), label == file))
      setName(m_saveAs.name, sizeof(m_saveAs.name), std::filesystem::path(label).stem().string());
  }
  if (scenes.empty())
    ImGui::TextDisabled("None yet");
  ImGui::EndChild();

  const bool exists = !file.empty() && std::any_of(scenes.begin(), scenes.end(), [&](const std::string &scene) {
    return sceneFiles::displayName(scene) == file;
  });
  ImGui::BeginDisabled(file.empty());
  const bool save = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((save || entered) && !file.empty()) {
    m_saveAs.error.clear();
    if (exists)
      m_saveAs.overwrite = file; // asked about first
    else
      finish(file);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_afterSaveAs = Action();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
