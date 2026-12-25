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
    if (!engine.editing().isTesting())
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
  const bool testing = engine.editing().isTesting();
  const std::string current = sceneFiles::normalized(engine.activeScene());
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
    const bool baking = engine.editing().lightingBakeProgress() >= 0.0f;
    if (ImGui::MenuItem("Bake All", nullptr, false, !testing && !baking)) {
      m_bakeCubemapsNext = engine.editing().startLightingBake(); // the cubemaps see the baked light: they come after
      if (!m_bakeCubemapsNext)
        engine.bakeCubemaps();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", testing ? SceneDialogs::kTestingTip : "Bakes the lighting, then the cubemaps");
    if (ImGui::MenuItem("Bake Lighting", nullptr, false, !testing && !baking))
      engine.editing().startLightingBake();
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
        engine.editing().setAllLightModes(LightMode::Realtime);
      if (ImGui::MenuItem("Mixed"))
        engine.editing().setAllLightModes(LightMode::Mixed);
      if (ImGui::MenuItem("Baked"))
        engine.editing().setAllLightModes(LightMode::Baked);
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

  drawBakeProgress(engine);

  if (ImGui::BeginMenu("View")) {
    bool profiler = engine.isToggled(Toggle::ShowProfiler);
    if (ImGui::MenuItem("Profiler", nullptr, &profiler))
      engine.setToggle(Toggle::ShowProfiler, profiler);
    if (ImGui::MenuItem("Terrain", nullptr, m_terrain.shown()))
      m_terrain.toggle();
    if (ImGui::MenuItem("Animator", nullptr, m_animator.shown()))
      toggleAnimator();
    if (ImGui::MenuItem("Shader Graph", nullptr, m_shaderGraph.shown()))
      m_shaderGraph.toggle(engine);
    if (ImGui::MenuItem("UI Editor", nullptr, m_ui.shown()))
      m_ui.toggle(engine);
    if (ImGui::MenuItem("Behavior Tree", nullptr, m_behavior.shown()))
      m_behavior.toggle(engine);
    ImGui::EndMenu();
  }

  // Title at the right: `lordran *` or `area_b (lordran)` when editing an area alone
  const bool dirty = engine.editing().isSceneDirty();
  const EntityManager &entities = engine.getEntityManager();
  const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
  std::string name = engine.activeScene().empty() ? "untitled" : sceneFiles::stem(engine.activeScene());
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
    const std::vector<std::string> dirtyList = engine.editing().dirtyScenes();
    if (!dirtyList.empty()) {
      ImGui::BeginTooltip();
      ImGui::TextDisabled("Unsaved changes:");
      for (const std::string &s : dirtyList)
        ImGui::Text("  %s", s.empty() ? "untitled" : sceneFiles::displayName(s).c_str());
      ImGui::EndTooltip();
    } else {
      ImGui::SetTooltip("%s", engine.activeScene().empty() ? "No file yet: Save asks for a name" : "Saved");
    }
  }
  ImGui::EndMainMenuBar();
}

// What is being baked, over everything until it ends, and then how it went in the menu bar. The cubemaps have no part
// in the window: they take a few milliseconds each.
void EditorUISystem::drawBakeProgress(Engine &engine) {
  const float lighting = engine.editing().lightingBakeProgress();
  const bool farModel = engine.editing().isBakingFarModel();
  auto report = engine.editing().takeBakeReport();
  if (m_bakeCubemapsNext && lighting < 0.0f) {
    m_bakeCubemapsNext = false;
    // Only after a bake that ended well: one that failed, or was stopped as another scene opened, is what to tell
    if (report && !report->failed) {
      const bool any = engine.bakeCubemaps() > 0;
      const auto cubemaps = engine.editing().takeBakeReport();
      if (cubemaps && cubemaps->failed)
        report = cubemaps;
      else if (any)
        report->message = "Lighting and cubemaps baked: save the scene to keep them";
    }
  }
  if (report)
    setStatus(report->message, report->failed);

  const double now = ImGui::GetTime();
  if (lighting < 0.0f)
    m_lightingBakeStart = now;
  if (!farModel)
    m_farModelBakeStart = now;
  if (lighting < 0.0f && !farModel)
    return;

  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  if (ImGui::Begin("Baking", nullptr,
                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) {
    const ImVec2 bar(320.0f, 0.0f);
    if (lighting >= 0.0f) {
      ImGui::Text("Lighting, %.0f s", now - m_lightingBakeStart);
      ImGui::ProgressBar(lighting, bar);
      if (ImGui::Button("Cancel")) {
        engine.editing().cancelLightingBake();
        m_bakeCubemapsNext = false;
        setStatus("The lighting bake was cancelled");
      }
    }
    if (farModel) {
      ImGui::Text("Far model, %.0f s", now - m_farModelBakeStart);
      ImGui::ProgressBar(-static_cast<float>(now), bar, ""); // how long it takes is not known: a bar that goes by
    }
  }
  ImGui::End();
}

void EditorUISystem::acceptSceneDrop(Engine &engine, ImVec2 min, ImVec2 max) {
  const ImGuiPayload *asset = ImGui::GetDragDropPayload();
  if (!asset || !asset->IsDataType(AssetBrowser::kPayload) || !asset->Data ||
      AssetBrowser::classify(static_cast<const char *>(asset->Data)) != AssetBrowser::Kind::Scene)
    return;
  if (ImGui::BeginDragDropTargetCustom(ImRect(min, max), ImGui::GetID("##sceneAddDrop"))) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      addSceneArea(engine, engine.getSystemManager(),
                   std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data));
    ImGui::EndDragDropTarget();
  }
}

bool EditorUISystem::saveChanges(Engine &engine) {
  bool saved = m_scenes.saveDirty(engine);
  saved = m_materials.saveDirty(engine) && saved;
  saved = (!m_behavior.document().dirty() || m_behavior.save(engine)) && saved;
  return (!m_ui.document().dirty() || m_ui.save()) && saved;
}

std::vector<std::string> EditorUISystem::unsavedChanges(Engine &engine) const {
  std::vector<std::string> items;
  for (const std::string &scene : engine.editing().dirtyScenes())
    items.push_back("Scene " + (scene.empty() ? std::string("(no file yet)") : sceneFiles::displayName(scene)));
  for (const std::string &file : m_materials.dirtyFiles())
    items.push_back("Material " + file);
  for (const std::string &key : m_ragdollDirty) {
    const std::string asset = key.substr(key.find('|') + 1);
    items.push_back("Ragdoll " + (asset.empty() ? std::string("of a model") : asset));
  }
  if (m_animator.document().isOpen() && m_animator.document().dirty())
    items.push_back("Animator " + m_animator.document().file());
  if (m_shaderGraph.view().dirty())
    items.push_back("Shader graph " + m_shaderGraph.view().asset);
  if (m_behavior.document().dirty())
    items.push_back("Behavior tree " + m_behavior.document().asset());
  for (const std::string &file : m_ui.document().dirtyFiles())
    items.push_back("UI " + file);
  std::sort(items.begin() + static_cast<long>(engine.editing().dirtyScenes().size()), items.end());
  return items;
}
