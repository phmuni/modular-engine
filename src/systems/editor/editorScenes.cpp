// The editor's scene menu: File in the menu bar (New, Open, Recent, Save), its shortcuts, and the dialogs that
// ask about unsaved changes and about file names (Save As for a new scene, Rename, Duplicate).

#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "systems/cameraSystem.h"
#include "systems/editor/sceneFiles.h"
#include "systems/editorUISystem.h"
#include "systems/sceneSerializer.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // BeginDragDropTargetCustom
#include <nlohmann/json.hpp>

namespace {
// Scene paths come in several spellings; this is the one the lists and the recent scenes use
std::string normalized(const std::string &path) {
  return path.empty() ? path : EngineConfig::relativePath(EngineConfig::resolvePath(path));
}

bool fileExists(const std::string &path) {
  std::error_code error;
  return std::filesystem::exists(EngineConfig::resolvePath(path), error);
}

std::string displayName(const std::string &path) { return std::filesystem::path(path).filename().string(); }
std::string stemName(const std::string &path) { return std::filesystem::path(path).stem().string(); }

void setName(char *buffer, size_t size, const std::string &text) {
  std::strncpy(buffer, text.c_str(), size - 1);
  buffer[size - 1] = '\0';
}

constexpr const char *kTestingTip = "Not while a test is running: Stop first (the scene is restored then)";
} // namespace

std::string EditorUISystem::findParentSceneOfArea(const std::string &areaPath) const {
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

void EditorUISystem::rememberScene(const std::string &path) {
  if (path.empty())
    return;
  if (SceneSerializer::readKind(path) == "area")
    return; // Open Recent lists scenes only
  sceneFiles::pushRecent(m_recentScenes, normalized(path));
}

void EditorUISystem::requestScene(Engine &engine, SceneAction::Kind kind, const std::string &path) {
  if (engine.isTesting())
    return;
  if (kind == SceneAction::Kind::Open && !path.empty() && m_editingAreaParent.empty() &&
      SceneSerializer::readKind(path) == "area") {
    const std::string parent = findParentSceneOfArea(path);
    if (!parent.empty()) {
      m_openAreaPromptPath = path;
      m_openAreaPromptParent = parent;
      return;
    }
  }
  const SceneAction action{kind, path};
  // Adding loses nothing; replacing loses every scene's changes, unloading the one scene's
  const bool unsaved = kind == SceneAction::Kind::Add      ? false
                       : kind == SceneAction::Kind::Unload ? engine.isSceneDirty(path)
                                                           : engine.isSceneDirty();
  if (unsaved)
    m_pendingScene = action; // asked about first
  else
    performScene(engine, action);
}

bool EditorUISystem::saveDirtyScenes(Engine &engine) {
  bool ok = true;
  for (const std::string &scene : engine.dirtyScenes()) {
    if (scene.empty()) {
      ok = false; // no file yet: only Save As can name it
    } else if (engine.saveOpenScene(scene)) {
      rememberScene(scene);
    } else {
      ok = false;
    }
  }
  return ok;
}

void EditorUISystem::performScene(Engine &engine, const SceneAction &action) {
  // Like the engine's undo history, which the scene change clears: asset edits of the old scene are not undone now
  m_assetHistory.clear();
  if (action.kind == SceneAction::Kind::New) {
    engine.newScene();
  } else if (action.kind == SceneAction::Kind::Open) {
    engine.loadScene(action.path);
    if (fileExists(action.path))
      rememberScene(action.path);
  } else if (action.kind == SceneAction::Kind::Add) {
    engine.loadSceneAdditive(action.path);
    if (fileExists(action.path))
      rememberScene(action.path);
  } else if (action.kind == SceneAction::Kind::Unload) {
    if (!m_deletingArea.empty() && SceneSerializer::sceneKey(m_deletingArea) == SceneSerializer::sceneKey(action.path))
      removeArea(engine, m_deletingArea);
    m_deletingArea.clear();
    engine.unloadScene(action.path);
  }
}

void EditorUISystem::requestSave(Engine &engine) {
  if (engine.isTesting())
    return;
  const std::string active = engine.getScenePath();
  // The other scenes with changes first; the active one is always written
  for (const std::string &scene : engine.dirtyScenes())
    if (!scene.empty() && scene != active && engine.saveOpenScene(scene))
      rememberScene(scene);
  if (active.empty()) {
    openSaveAs();
    return;
  }
  if (engine.saveOpenScene(active))
    rememberScene(active);
}

bool EditorUISystem::saveSceneAs(Engine &engine, const std::string &name, std::string *error) {
  if (engine.isTesting()) {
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
  if (!engine.saveScene(path)) {
    if (error)
      *error = "Could not write " + path;
    return false;
  }
  rememberScene(path);
  return true;
}

bool EditorUISystem::duplicateScene(Engine &engine, const std::string &name, std::string *error) {
  auto fail = [&](const std::string &reason) {
    if (error)
      *error = reason;
    return false;
  };
  if (engine.isTesting())
    return fail(kTestingTip);
  const std::string file = sceneFiles::fileName(name, error);
  if (file.empty())
    return false;
  const std::string current = engine.getScenePath();
  const std::string path = current.substr(0, current.size() - displayName(current).size()) + file;
  if (std::error_code ignored; std::filesystem::exists(EngineConfig::resolveAsset(path), ignored))
    return fail(file + " already exists");
  // Beside the original, which may be in the examples' assets: the path alone would put it in assets/
  const std::filesystem::path folder = std::filesystem::path(EngineConfig::resolveAsset(current)).parent_path();
  if (!engine.saveScene(EngineConfig::relativePath((folder / file).string())))
    return fail("Could not write " + file);
  rememberScene(engine.getScenePath());
  m_assets.refresh();
  return true;
}

void EditorUISystem::renderNameDialog(Engine &engine) {
  NameDialog &dialog = m_nameDialog;
  if (dialog.path.empty())
    return;
  const char *title = dialog.duplicate ? "Duplicate Scene###sceneName" : "Rename###sceneName";
  if (dialog.request) {
    dialog.request = false;
    if (engine.isTesting()) {
      dialog = NameDialog();
      return;
    }
    setName(m_sceneName, sizeof(m_sceneName), stemName(dialog.path) + (dialog.duplicate ? "_copy" : ""));
    m_sceneNameError.clear();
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
  const bool entered = ImGui::InputText("Name", m_sceneName, sizeof(m_sceneName),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  std::string reason;
  const bool valid = !sceneFiles::fileName(m_sceneName, &reason).empty();
  const ImVec4 red(0.9f, 0.4f, 0.3f, 1.0f);
  if (!valid && m_sceneName[0] != '\0')
    ImGui::TextColored(red, "%s", reason.c_str());
  if (!m_sceneNameError.empty())
    ImGui::TextColored(red, "%s", m_sceneNameError.c_str());
  ImGui::BeginDisabled(!valid);
  const bool pressed = ImGui::Button(dialog.duplicate ? "Duplicate" : "Rename");
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    close();
  } else if ((pressed || entered) && valid) {
    m_sceneNameError.clear();
    if (dialog.duplicate) {
      if (duplicateScene(engine, m_sceneName, &m_sceneNameError))
        close();
    } else if (engine.renameScene(dialog.path, m_sceneName, &m_sceneNameError, &dialog.scripts)) {
      m_assets.refresh();
      // The recent list and the area's parent follow
      const std::string before = normalized(dialog.path);
      const std::string after = before.substr(0, before.size() - displayName(before).size()) +
                                sceneFiles::fileName(m_sceneName);
      std::replace(m_recentScenes.begin(), m_recentScenes.end(), before, after);
      if (m_editingAreaParent == stemName(before))
        m_editingAreaParent = stemName(after);
      if (dialog.scripts.empty())
        close();
    }
  }
  ImGui::EndPopup();
}

void EditorUISystem::removeArea(Engine &engine, const std::string &scene) {
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *active = entities.findScene(entities.activeScene());
  if (!active)
    return;
  SceneWorld edited = active->world;
  const std::string key = SceneSerializer::sceneKey(scene);
  edited.areas.erase(std::remove_if(edited.areas.begin(), edited.areas.end(),
                                    [&](const SceneArea &area) { return SceneSerializer::sceneKey(area.scene) == key; }),
                     edited.areas.end());
  m_selectedSceneArea = -1;
  setAreaPinned(engine, scene, false);
  engine.setSceneWorld(active->path, edited);
}

void EditorUISystem::deleteArea(Engine &engine, const std::string &scene) {
  if (engine.isTesting())
    return;
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *open = entities.findScene(entities.findSceneByKey(SceneSerializer::sceneKey(scene)));
  const std::string area = scene; // the caller's may be in the list this changes
  if (!open) {
    removeArea(engine, area);
    return;
  }
  m_deletingArea = area;
  requestScene(engine, SceneAction::Kind::Unload, open->path);
}

void EditorUISystem::handleSceneShortcuts(Engine &engine, SystemManager &systemManager) {
  // Like Ctrl+P: not while typing, and not while flying the camera (Ctrl is a key for going down there). Nor with a
  // dialog open: it has its own buttons.
  const ImGuiIO &io = ImGui::GetIO();
  if (!io.KeyCtrl || io.KeyAlt || io.WantTextInput || systemManager.getSystem<CameraSystem>().isNavigating() ||
      ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    return;
  if (ImGui::IsKeyPressed(ImGuiKey_N, false) && !io.KeyShift) {
    requestScene(engine, SceneAction::Kind::New);
  } else if (ImGui::IsKeyPressed(ImGuiKey_O, false) && !io.KeyShift) {
    if (!engine.isTesting())
      m_openSceneRequest = true;
  } else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
    if (!io.KeyShift)
      requestSave(engine);
    else if (!engine.isTesting()) {
      if (engine.getScenePath().empty())
        openSaveAs();
      else
        openDuplicateScene(engine.getScenePath());
    }
  }
}

void EditorUISystem::renderMainMenuBar(Engine &engine) {
  if (!ImGui::BeginMainMenuBar())
    return;
  const bool testing = engine.isTesting();
  const std::string current = normalized(engine.getScenePath());
  auto tip = [&] {
    if (testing && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", kTestingTip);
  };

  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New Scene", "Ctrl+N", false, !testing))
      requestScene(engine, SceneAction::Kind::New);
    tip();
    if (ImGui::MenuItem("Open Scene...", "Ctrl+O", false, !testing))
      m_openSceneRequest = true;
    tip();
    if (ImGui::BeginMenu("Open Recent", !testing)) {
      bool any = false;
      for (const std::string &scene : m_recentScenes) {
        if (!fileExists(scene) || SceneSerializer::readKind(scene) == "area")
          continue;
        any = true;
        if (ImGui::MenuItem(scene.c_str(), nullptr, scene == current))
          requestScene(engine, SceneAction::Kind::Open, scene);
      }
      if (!any)
        ImGui::TextDisabled("No recent scenes");
      ImGui::EndMenu();
    }
    tip();
    ImGui::Separator();
    if (ImGui::MenuItem("Save", "Ctrl+S", false, !testing))
      requestSave(engine);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip : "Saves everything that changed: the scene, its loaded areas and the Game layer");
    ImGui::Separator();
    if (ImGui::MenuItem("Exit"))
      engine.quit();
    ImGui::EndMenu();
  }

  if (ImGui::BeginMenu("Lighting")) {
    const bool baking = engine.lightingBakeProgress() >= 0.0f;
    if (ImGui::MenuItem("Bake All", nullptr, false, !testing && !baking)) {
      m_bakeCubemapsNext = engine.startLightingBake(); // the cubemaps see the baked light: they come after
      if (!m_bakeCubemapsNext)
        engine.bakeCubemaps();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip : "Bakes the lighting, then the cubemaps");
    if (ImGui::MenuItem("Bake Lighting", nullptr, false, !testing && !baking))
      engine.startLightingBake();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip
                                      : "Works out the light of the mixed and baked lights and the sky for the open\n"
                                        "scenes' lightmaps and light probe volumes. Save the scenes to keep it.");
    if (ImGui::MenuItem("Clear Lighting", nullptr, false, !testing && !baking))
      engine.clearLighting();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip : "Forgets the baked lighting: everything is real time again");
    if (ImGui::BeginMenu("Set All Lights to", !testing && !baking)) {
      if (ImGui::MenuItem("Realtime"))
        engine.setAllLightModes(LightMode::Realtime);
      if (ImGui::MenuItem("Mixed"))
        engine.setAllLightModes(LightMode::Mixed);
      if (ImGui::MenuItem("Baked"))
        engine.setAllLightModes(LightMode::Baked);
      ImGui::EndMenu();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip : "Changes the Mode of every light of the open scenes");
    ImGui::Separator();
    if (ImGui::MenuItem("Bake Cubemaps", nullptr, false, !testing))
      engine.bakeCubemaps();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip
                                      : "Captures every cubemap of the open scenes and writes their files under\n"
                                        "assets/probes/. Save the scenes to keep the paths.");
    ImGui::EndMenu();
  }

  // The bake's progress, over everything until it ends
  const float bakeProgress = engine.lightingBakeProgress();
  if (bakeProgress >= 0.0f) {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::Begin("Baking lighting", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoDocking)) {
      ImGui::ProgressBar(bakeProgress, ImVec2(320.0f, 0.0f));
      if (ImGui::Button("Cancel")) {
        engine.cancelLightingBake();
        m_bakeCubemapsNext = false;
      }
    }
    ImGui::End();
  } else if (m_bakeCubemapsNext) {
    m_bakeCubemapsNext = false;
    if (!testing) // else the game starting is what stopped the bake
      engine.bakeCubemaps();
  }

  if (ImGui::BeginMenu("View")) {
    bool profiler = engine.getState(Toggle::ShowProfiler);
    if (ImGui::MenuItem("Profiler", nullptr, &profiler))
      engine.setState(Toggle::ShowProfiler, profiler);
    if (ImGui::MenuItem("Terrain", nullptr, m_showTerrain)) {
      if (m_showTerrain)
        m_showTerrain = false;
      else
        showTerrainWindow(m_terrainTab);
    }
    if (ImGui::MenuItem("Animator", nullptr, m_showAnimator))
      toggleAnimator();
    ImGui::EndMenu();
  }

  // Title at the right: `lordran *` or `area_b (lordran)` when editing an area alone
  const bool dirty = engine.isSceneDirty();
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
  std::string name = engine.getScenePath().empty() ? "untitled" : stemName(engine.getScenePath());
  if (activeScene && activeScene->kind == "area") {
    std::string parentStem = m_editingAreaParent;
    if (parentStem.empty()) {
      const std::string parent = findParentSceneOfArea(activeScene->path);
      if (!parent.empty())
        parentStem = stemName(parent);
    }
    if (!parentStem.empty())
      name += " (" + parentStem + ")";
  } else {
    m_editingAreaParent.clear();
  }
  const std::string label = name + (dirty ? " *" : "");
  const ImGuiStyle &style = ImGui::GetStyle();
  const float width = ImGui::CalcTextSize(label.c_str()).x;
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + style.ItemSpacing.x,
                                ImGui::GetWindowWidth() - width - style.WindowPadding.x * 2.0f));
  ImGui::TextUnformatted(label.c_str());
  if (ImGui::IsItemHovered()) {
    const std::vector<std::string> dirtyList = engine.dirtyScenes();
    if (!dirtyList.empty()) {
      ImGui::BeginTooltip();
      ImGui::TextDisabled("Unsaved changes:");
      for (const std::string &s : dirtyList)
        ImGui::Text("  %s", s.empty() ? "untitled" : displayName(s).c_str());
      ImGui::EndTooltip();
    } else {
      ImGui::SetTooltip("%s", engine.getScenePath().empty() ? "No file yet: Save asks for a name" : "Saved");
    }
  }
  ImGui::EndMainMenuBar();
}

bool EditorUISystem::renderSceneHeader(Engine &engine, const EntityManager::Scene &scene, bool dirty) {
  const bool testing = engine.isTesting();
  const bool active = engine.getEntityManager().activeScene() == scene.id;
  const std::string name = scene.path.empty() ? "untitled" : displayName(scene.path);
  std::string streamed; // the state of a scene streaming manages
  for (const StreamingArea &area : engine.streamingAreas())
    if (SceneSerializer::sceneKey(area.scene) == scene.key)
      streamed = std::string("  [streamed: ") + streamingStateName(area.state) + "]";
  const std::string label =
      name + (dirty ? " *" : "") + (active ? "  (active)" : "") + streamed + "##scene" + std::to_string(scene.id);
  const ImVec4 accent(1.0f, 0.82f, 0.4f, 1.0f);
  if (active)
    ImGui::PushStyleColor(ImGuiCol_Text, accent);
  const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                                         ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Framed |
                                                         (m_selectedSceneId == scene.id ? ImGuiTreeNodeFlags_Selected : 0));
  // An open scene can be dragged onto the World group to become one of its areas (the source is the header just drawn)
  if (!scene.path.empty() && ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload(kSceneRowPayload, scene.path.c_str(), scene.path.size() + 1);
    ImGui::TextUnformatted(name.c_str());
    ImGui::EndDragDropSource();
  }
  if (active)
    ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s%s\nDouble-click makes it the active scene (new entities go there). Right-click for more.\n"
                      "Drop an entity here to move it (and what is below it) to this scene.",
                      scene.path.empty() ? "No file yet" : scene.path.c_str(), dirty ? "  (unsaved changes)" : "");
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
      engine.getEntityManager().setActiveScene(scene.id);
  }

  // A click on the header selects the scene (the entity selection goes): its section and gizmo are in the Properties panel.
  // The open/close arrow only opens and closes it.
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
    selectScene(scene.id);

  if (ImGui::BeginPopupContextItem("##sceneMenu")) {
    if (renderAreaMenu(engine, scene.path))
      ImGui::Separator();
    if (ImGui::MenuItem("Set Active", nullptr, false, !active))
      engine.getEntityManager().setActiveScene(scene.id);
    if (scene.path.empty()) {
      if (ImGui::MenuItem("Save As...", nullptr, false, !testing)) {
        engine.getEntityManager().setActiveScene(scene.id); // Save As names the active scene
        openSaveAs();
      }
    } else if (ImGui::MenuItem("Save", nullptr, false, !testing)) {
      if (engine.saveOpenScene(scene.path))
        rememberScene(scene.path);
    }
    const bool onlyOne = engine.getEntityManager().scenes().size() <= 1;
    if (ImGui::MenuItem("Unload", nullptr, false, !testing && !onlyOne))
      requestScene(engine, SceneAction::Kind::Unload, scene.path);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? kTestingTip : onlyOne ? "The only open scene stays (Open Scene replaces it)"
                                                               : "Removes the scene's entities from the editor");
    const std::string prefix(EngineConfig::ASSETS_PREFIX);
    const bool inAssets = scene.path.compare(0, prefix.size(), prefix) == 0;
    if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
      m_assets.reveal(scene.path.substr(prefix.size()));
      m_assetsOpenRequest = true;
    }
    ImGui::EndPopup();
  }

  // An entity dropped on the header moves, with its children, into this scene
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
      if (!testing)
        engine.moveToScene(*static_cast<const Entity *>(payload->Data), scene.path);
    ImGui::EndDragDropTarget();
  }
  return open;
}

void EditorUISystem::acceptSceneDrop(Engine &engine, ImVec2 min, ImVec2 max) {
  const ImGuiPayload *asset = ImGui::GetDragDropPayload();
  if (!asset || !asset->IsDataType(AssetBrowser::kPayload) || !asset->Data ||
      AssetBrowser::classify(static_cast<const char *>(asset->Data)) != AssetBrowser::Kind::Scene)
    return;
  if (ImGui::BeginDragDropTargetCustom(ImRect(min, max), ImGui::GetID("##sceneAddDrop"))) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      addSceneArea(engine, engine.getSystemManager(), engine.getComponentManager(),
                   std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data));
    ImGui::EndDragDropTarget();
  }
}

void EditorUISystem::renderOpenSceneDialog(Engine &engine) {
  constexpr const char *kTitle = "Open Scene";
  if (m_openSceneRequest) {
    m_openSceneRequest = false;
    if (!engine.isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const std::string current = normalized(engine.getScenePath());
  const auto all = engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR);
  ImGui::TextDisabled("Scenes in %s (area files hidden)", EngineConfig::SCENES_DIR);
  ImGui::BeginChild("##openSceneList", ImVec2(ImGui::GetFontSize() * 24.0f, ImGui::GetFontSize() * 12.0f), true);
  bool any = false;
  for (const std::string &scene : all) {
    if (SceneSerializer::readKind(scene) == "area")
      continue;
    any = true;
    if (ImGui::Selectable(displayName(scene).c_str(), scene == current)) {
      ImGui::CloseCurrentPopup();
      requestScene(engine, SceneAction::Kind::Open, scene);
    }
  }
  if (!any)
    ImGui::TextDisabled("No scenes found");
  ImGui::EndChild();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void EditorUISystem::renderOpenAreaPrompt(Engine &engine) {
  if (m_openAreaPromptPath.empty())
    return;
  constexpr const char *kTitle = "Open Area";
  if (!ImGui::IsPopupOpen(kTitle))
    ImGui::OpenPopup(kTitle);
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const std::string parentName = stemName(m_openAreaPromptParent);
  ImGui::Text("This is an area of scene %s. Open the scene?", parentName.c_str());
  if (ImGui::Button(("Open " + parentName).c_str())) {
    const std::string parent = m_openAreaPromptParent;
    m_openAreaPromptPath.clear();
    m_openAreaPromptParent.clear();
    m_editingAreaParent.clear();
    ImGui::CloseCurrentPopup();
    requestScene(engine, SceneAction::Kind::Open, parent);
  }
  ImGui::SameLine();
  if (ImGui::Button("Edit Area Alone")) {
    const std::string area = m_openAreaPromptPath;
    m_editingAreaParent = parentName;
    m_openAreaPromptPath.clear();
    m_openAreaPromptParent.clear();
    ImGui::CloseCurrentPopup();
    requestScene(engine, SceneAction::Kind::Open, area);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_openAreaPromptPath.clear();
    m_openAreaPromptParent.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void EditorUISystem::renderSceneLoadDialog(Engine &engine) {
  if (!hasPendingSceneAction())
    return;
  if (engine.isTesting()) { // Play was pressed with the question open
    m_pendingScene = SceneAction();
    m_deletingArea.clear();
    return;
  }
  constexpr const char *kTitle = "Unsaved changes";
  if (!ImGui::IsPopupOpen(kTitle))
    ImGui::OpenPopup(kTitle);
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;
  const bool isNew = m_pendingScene.kind == SceneAction::Kind::New;
  const bool isUnload = m_pendingScene.kind == SceneAction::Kind::Unload;
  const size_t open = engine.loadedScenes().size();
  if (isUnload)
    ImGui::Text("%s has changes that are not saved.", displayName(m_pendingScene.path).c_str());
  else
    ImGui::Text(open > 1 ? "The scenes have changes that are not saved." : "The scene has changes that are not saved.");
  if (isNew)
    ImGui::TextDisabled("Start a new scene anyway?");
  else if (isUnload)
    ImGui::TextDisabled("Unload it anyway?");
  else
    ImGui::TextDisabled("Open %s anyway?", m_pendingScene.path.c_str());
  // The active scene with no file yet is named by Save As; an unload of one has no file to save to
  const bool activeUntitled = !isUnload && engine.getScenePath().empty() && engine.isSceneDirty("");
  const char *saveLabel = isNew ? "Save and start new" : isUnload ? "Save and unload" : "Save and open";
  ImGui::BeginDisabled(isUnload && m_pendingScene.path.empty());
  if (ImGui::Button(saveLabel)) {
    const SceneAction action = m_pendingScene;
    m_pendingScene = SceneAction();
    ImGui::CloseCurrentPopup();
    if (isUnload) {
      if (engine.saveOpenScene(action.path))
        performScene(engine, action);
      m_deletingArea.clear(); // not saved: not deleted either
    } else if (activeUntitled) {
      saveDirtyScenes(engine); // the others; Save As names the active one, then goes on
      m_afterSaveAs = action;
      openSaveAs();
    } else if (saveDirtyScenes(engine)) {
      performScene(engine, action);
    }
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    if (isUnload && m_pendingScene.path.empty())
      ImGui::SetTooltip("This scene has no file yet: make it the active one and use Save As");
    else if (activeUntitled)
      ImGui::SetTooltip("The active scene has no file yet: Save As asks for a name first");
  }
  ImGui::SameLine();
  if (ImGui::Button(isNew ? "Start new without saving" : isUnload ? "Unload without saving" : "Open without saving")) {
    const SceneAction action = m_pendingScene;
    m_pendingScene = SceneAction();
    ImGui::CloseCurrentPopup();
    performScene(engine, action);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    m_pendingScene = SceneAction();
    m_deletingArea.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void EditorUISystem::renderSaveAsDialog(Engine &engine) {
  constexpr const char *kTitle = "Save Scene As";
  if (m_saveAsRequest) {
    m_saveAsRequest = false;
    if (!engine.isTesting()) {
      // Starts from the current name, so Save As on a saved scene makes a copy under another one
      const std::string stem =
          engine.getScenePath().empty() ? std::string() : std::filesystem::path(engine.getScenePath()).stem().string();
      setName(m_saveAsName, sizeof(m_saveAsName), stem);
      m_saveAsOverwrite.clear();
      m_saveAsError.clear();
      ImGui::OpenPopup(kTitle);
    }
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  auto finish = [&](const std::string &name) {
    if (saveSceneAs(engine, name, &m_saveAsError)) {
      const SceneAction after = m_afterSaveAs;
      m_afterSaveAs = SceneAction();
      ImGui::CloseCurrentPopup();
      if (after.kind != SceneAction::Kind::None) {
        saveDirtyScenes(engine);
        performScene(engine, after);
      }
    }
  };

  if (!m_saveAsOverwrite.empty()) {
    ImGui::Text("%s already exists. Replace it?", m_saveAsOverwrite.c_str());
    if (ImGui::Button("Replace")) {
      const std::string name = m_saveAsOverwrite;
      m_saveAsOverwrite.clear();
      finish(name);
    }
    ImGui::SameLine();
    if (ImGui::Button("Back"))
      m_saveAsOverwrite.clear();
    ImGui::EndPopup();
    return;
  }

  ImGui::TextDisabled("Saved in %s", EngineConfig::SCENES_DIR);
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered =
      ImGui::InputText("Name", m_saveAsName, sizeof(m_saveAsName), ImGuiInputTextFlags_EnterReturnsTrue);
  std::string reason;
  const std::string file = sceneFiles::fileName(m_saveAsName, &reason);
  const ImVec4 red(0.9f, 0.4f, 0.3f, 1.0f);
  if (file.empty() && m_saveAsName[0] != '\0')
    ImGui::TextColored(red, "%s", reason.c_str());
  if (!m_saveAsError.empty())
    ImGui::TextColored(red, "%s", m_saveAsError.c_str());

  const auto scenes = engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR);
  ImGui::Text("Existing scenes");
  ImGui::BeginChild("##saveAsList", ImVec2(ImGui::GetFontSize() * 22.0f, ImGui::GetFontSize() * 8.0f), true);
  for (const std::string &scene : scenes) {
    const std::string label = displayName(scene);
    if (ImGui::Selectable(label.c_str(), label == file))
      setName(m_saveAsName, sizeof(m_saveAsName), std::filesystem::path(label).stem().string());
  }
  if (scenes.empty())
    ImGui::TextDisabled("None yet");
  ImGui::EndChild();

  const bool exists = !file.empty() && std::any_of(scenes.begin(), scenes.end(), [&](const std::string &scene) {
                        return displayName(scene) == file;
                      });
  ImGui::BeginDisabled(file.empty());
  const bool save = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((save || entered) && !file.empty()) {
    m_saveAsError.clear();
    if (exists)
      m_saveAsOverwrite = file; // asked about first
    else
      finish(file);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_afterSaveAs = SceneAction();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}
