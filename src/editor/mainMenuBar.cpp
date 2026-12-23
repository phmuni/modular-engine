// The editor's menu bar (File, Lighting, View, and the scene's name at the right) and the File menu's shortcuts.

#include "editor/editorUISystem.h"
#include "editor/keepStyle.h"
#include "editor/sceneFiles.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/scene/sceneSerializer.h"
#include <algorithm>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // BeginDragDropTargetCustom

void EditorUISystem::handleSceneShortcuts(Engine &engine, SystemManager &systemManager) {
  // Like Ctrl+P: not while typing, and not while flying the camera (Ctrl is a key for going down there). Nor with a
  // dialog open: it has its own buttons.
  const ImGuiIO &io = ImGui::GetIO();
  if (!io.KeyCtrl || io.KeyAlt || io.WantTextInput || systemManager.getSystem<CameraSystem>().isNavigating() ||
      ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    return;
  if (ImGui::IsKeyPressed(ImGuiKey_N, false) && !io.KeyShift) {
    m_scenes.request(engine, SceneAction::Kind::New);
  } else if (ImGui::IsKeyPressed(ImGuiKey_O, false) && !io.KeyShift) {
    if (!engine.isTesting())
      m_scenes.askOpen();
  } else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
    if (!io.KeyShift)
      m_scenes.save(engine);
    else
      m_scenes.askSaveAsOrCopy(engine);
  }
}

void EditorUISystem::renderMainMenuBar(Engine &engine) {
  if (!ImGui::BeginMainMenuBar())
    return;
  const bool testing = engine.isTesting();
  const std::string current = sceneFiles::normalized(engine.getScenePath());
  auto tip = [&] {
    if (testing && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", SceneDialogs::kTestingTip);
  };

  KeepStyle::mark(ImGui::GetTextLineHeight());
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New Scene", "Ctrl+N", false, !testing))
      m_scenes.request(engine, SceneAction::Kind::New);
    tip();
    if (ImGui::MenuItem("Open Scene...", "Ctrl+O", false, !testing))
      m_scenes.askOpen();
    tip();
    if (ImGui::BeginMenu("Open Recent", !testing)) {
      bool any = false;
      for (const std::string &scene : m_scenes.recent()) {
        if (!sceneFiles::exists(scene) || SceneSerializer::readKind(scene) == "area")
          continue;
        any = true;
        if (ImGui::MenuItem(scene.c_str(), nullptr, scene == current))
          m_scenes.request(engine, SceneAction::Kind::Open, scene);
      }
      if (!any)
        ImGui::TextDisabled("No recent scenes");
      ImGui::EndMenu();
    }
    tip();
    ImGui::Separator();
    if (ImGui::MenuItem("Save", "Ctrl+S", false, !testing))
      m_scenes.save(engine);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing
                                  ? SceneDialogs::kTestingTip
                                  : "Saves everything that changed: the scene, its loaded areas and the Game layer");
    if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S", false, !testing))
      m_scenes.askSaveAsOrCopy(engine);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing
                                  ? SceneDialogs::kTestingTip
                                  : "The active scene under another name: a copy of it, which is then the one open");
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
      ImGui::SetTooltip("%s", testing ? SceneDialogs::kTestingTip : "Bakes the lighting, then the cubemaps");
    if (ImGui::MenuItem("Bake Lighting", nullptr, false, !testing && !baking))
      engine.startLightingBake();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? SceneDialogs::kTestingTip
                                      : "Works out the light of the mixed and baked lights and the sky for the open\n"
                                        "scenes' lightmaps and light probe volumes. Save the scenes to keep it.");
    if (ImGui::MenuItem("Clear Lighting", nullptr, false, !testing && !baking))
      engine.clearLighting();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? SceneDialogs::kTestingTip
                                      : "Forgets the baked lighting: everything is real time again");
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
      ImGui::SetTooltip("%s",
                        testing ? SceneDialogs::kTestingTip : "Changes the Mode of every light of the open scenes");
    ImGui::Separator();
    if (ImGui::MenuItem("Bake Cubemaps", nullptr, false, !testing))
      engine.bakeCubemaps();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? SceneDialogs::kTestingTip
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
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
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
    if (ImGui::MenuItem("Terrain", nullptr, m_terrain.shown()))
      m_terrain.toggle();
    if (ImGui::MenuItem("Animator", nullptr, m_animator.shown()))
      toggleAnimator();
    if (ImGui::MenuItem("Shader Graph", nullptr, m_showShaderGraph)) {
      if (!m_showShaderGraph)
        m_showShaderGraph = m_shaderGraphFocus = true;
      else if (m_shaderGraph.dirty())
        m_shaderGraph.ask = ShaderGraphView::Ask::Close;
      else
        closeShaderGraph(engine);
    }
    ImGui::EndMenu();
  }

  // Title at the right: `lordran *` or `area_b (lordran)` when editing an area alone
  const bool dirty = engine.isSceneDirty();
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
  std::string name = engine.getScenePath().empty() ? "untitled" : sceneFiles::stem(engine.getScenePath());
  if (const std::string parent = m_scenes.parentOfActive(activeScene); !parent.empty())
    name += " (" + parent + ")";
  m_status.draw();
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
        ImGui::Text("  %s", s.empty() ? "untitled" : sceneFiles::displayName(s).c_str());
      ImGui::EndTooltip();
    } else {
      ImGui::SetTooltip("%s", engine.getScenePath().empty() ? "No file yet: Save asks for a name" : "Saved");
    }
  }
  ImGui::EndMainMenuBar();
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

std::vector<std::string> EditorUISystem::unsavedChanges(Engine &engine) const {
  std::vector<std::string> items;
  for (const std::string &scene : engine.dirtyScenes())
    items.push_back("Scene " + (scene.empty() ? std::string("(no file yet)") : sceneFiles::displayName(scene)));
  for (const std::string &file : m_materialDirty)
    items.push_back("Material " + file);
  for (const std::string &key : m_ragdollDirty) {
    const std::string asset = key.substr(key.find('|') + 1);
    items.push_back("Ragdoll " + (asset.empty() ? std::string("of a model") : asset));
  }
  if (m_animator.document().isOpen() && m_animator.document().dirty())
    items.push_back("Animator " + m_animator.document().file());
  if (m_shaderGraph.dirty())
    items.push_back("Shader graph " + m_shaderGraph.asset);
  std::sort(items.begin() + static_cast<long>(engine.dirtyScenes().size()), items.end());
  return items;
}
