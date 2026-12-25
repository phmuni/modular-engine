// Editor UI implementation: the ImGui scene explorer, properties panel and settings panel (F2), apart from the game
// UI that games build with RmlUi (GameUISystem).

#include "editor/editorUISystem.h"

#include "components/animator.h"
#include "components/reverbZone.h"
#include "components/script.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "editor/editorShared.h"
#include "editor/keepStyle.h"
#include "editor/sceneFiles.h"
#include "engine/engine.h"
#include "foundation/ecs/componentManager.h"
#include "foundation/logger.h"
#include "rendering/renderer.h"
#include "scripting/scriptSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/render/resourceSystem.h"

#include <ImGuizmo.h> // after imgui.h, which it does not include itself
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_impl_sdl3.h>
#include <imgui/imgui_internal.h>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

using namespace EditorShared;

// Opens a file with the program the system uses for its type. A native path is not a URL (C:\x\y.lua on
// Windows), so it becomes file:///C:/x/y.lua first (AssetBrowser::fileUrl). When no program handles .lua files
// (common on Windows), it tries VS Code's `code` command, then shows the folder.
void openInEditor(const std::string &path) {
  std::error_code error;
  std::filesystem::path absolute = std::filesystem::absolute(path, error);
  if (error)
    absolute = path;
  if (SDL_OpenURL(AssetBrowser::fileUrl(absolute.generic_string()).c_str()))
    return;
  LOG_W("[Editor] No program opens %s (%s); trying VS Code", absolute.string().c_str(), SDL_GetError());
#ifdef _WIN32
  const std::string command = "start \"\" code \"" + absolute.string() + "\"";
#else
  const std::string command = "code \"" + absolute.string() + "\" &";
#endif
  if (std::system(command.c_str()) != 0)
    SDL_OpenURL(AssetBrowser::fileUrl(absolute.parent_path().generic_string()).c_str());
}

namespace {
// The style before any scaling: each scale starts from it, so scales do not compound
ImGuiStyle g_baseStyle;
constexpr float kBaseFontSize = 15.0f;
} // namespace

EditorUISystem::EditorUISystem(SDL_Window *window) : m_window(window) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable; // the panels dock around the Game view
  if (!Engine::developerTools())
    ImGui::GetIO().IniFilename = nullptr; // no editor, so no layout of its panels to leave on the player's disk
  KeepStyle::apply();
  g_baseStyle = ImGui::GetStyle();

  ImGui_ImplSDL3_InitForVulkan(window);
  m_imgui = std::make_unique<ImGuiRenderer>();
  registerSettings();
  applyUiScale();
}

void EditorUISystem::keepSettingsInMemory() {
  ImGui::GetIO().IniFilename = nullptr;
  if (ImGui::GetCurrentContext()->SettingsLoaded) {
    // Read already (it is read on the first frame): back to nothing, so the default layout is built again
    ImGui::ClearIniSettings();
    m_resetLayout = true;
  }
}

// This ImGui has no FontScaleMain: the font atlas is rebuilt at the scale (and at the framebuffer's density, drawn
// back at 1/density), and the style's sizes scaled with it. Before NewFrame, never inside a frame.
void EditorUISystem::applyUiScale() {
  const float density = std::max(SDL_GetWindowPixelDensity(m_window), 1.0f);
  const float displayScale = SDL_GetWindowDisplayScale(m_window);
  const float automatic = displayScale > 0.0f ? displayScale / density : 1.0f;
  m_uiScale = std::clamp(m_uiScaleUser > 0.0f ? m_uiScaleUser : automatic, kMinUiScale, kMaxUiScale);
  if (m_uiScale == m_appliedScale && density == m_appliedDensity)
    return;
  m_appliedScale = m_uiScale;
  m_appliedDensity = density;

  ImGuiIO &io = ImGui::GetIO();
  io.Fonts->Clear();
  KeepStyle::addFonts(kBaseFontSize * m_uiScale * density);
  io.FontGlobalScale = 1.0f / density;
  m_imgui->makeFonts();
  ImGuiStyle &style = ImGui::GetStyle();
  style = g_baseStyle;
  style.ScaleAllSizes(m_uiScale);
}

// "[KeepEditor][UI]" with the scale the user chose, next to the panels' places in imgui.ini
void EditorUISystem::registerSettings() {
  ImGuiSettingsHandler handler;
  handler.TypeName = "KeepEditor";
  handler.TypeHash = ImHashStr("KeepEditor");
  handler.UserData = this;
  handler.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, const char *name) -> void * {
    static int entry;
    if (std::strcmp(name, "UI") != 0)
      return nullptr;
    static_cast<EditorUISystem *>(handler->UserData)->m_scenes.recent().clear(); // the file's list replaces it
    return &entry;
  };
  handler.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, void *, const char *line) {
    float scale = 0.0f;
    int maximizeOnPlay = 0;
    CameraSystem::ViewSettings view;
    auto *editor = static_cast<EditorUISystem *>(handler->UserData);
    if (std::sscanf(line, "Scale=%f", &scale) == 1)
      editor->m_uiScaleUser = scale > 0.0f ? std::clamp(scale, kMinUiScale, kMaxUiScale) : 0.0f;
    else if (std::sscanf(line, "MaximizeOnPlay=%d", &maximizeOnPlay) == 1)
      editor->m_maximizeOnPlay = maximizeOnPlay != 0;
    else if (int markers = 1; std::sscanf(line, "Markers=%d", &markers) == 1)
      editor->m_showMarkers = markers != 0;
    else if (std::sscanf(line, "View=%f,%f,%f", &view.fov, &view.speed, &view.sensitivity) == 3) {
      editor->m_viewSettings = {view.speed > 0.0f ? std::clamp(view.speed, 0.5f, 50.0f) : 0.0f,
                                view.sensitivity > 0.0f ? std::clamp(view.sensitivity, 0.1f, 5.0f) : 0.0f,
                                view.fov > 0.0f ? std::clamp(view.fov, 20.0f, 120.0f) : 0.0f};
      editor->m_viewSettingsRead = true;
    } else if (float step = 0.0f, angle = 0.0f; std::sscanf(line, "Handles=%f,%f", &step, &angle) == 2) {
      editor->m_handles.setSteps(step, angle);
    } else if (std::strncmp(line, "Recent=", 7) == 0 && line[7] != '\0' &&
               editor->m_scenes.recent().size() < sceneFiles::kMaxRecent)
      editor->m_scenes.recent().emplace_back(line + 7); // written newest first
  };
  handler.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, ImGuiTextBuffer *out) {
    const auto *editor = static_cast<EditorUISystem *>(handler->UserData);
    out->appendf("[%s][UI]\nScale=%.3f\nMaximizeOnPlay=%d\n", handler->TypeName, editor->m_uiScaleUser,
                 editor->m_maximizeOnPlay ? 1 : 0);
    const CameraSystem::ViewSettings &view = editor->m_viewSettings;
    out->appendf("View=%.1f,%.2f,%.2f\n", view.fov, view.speed, view.sensitivity);
    out->appendf("Handles=%.3f,%.1f\n", editor->m_handles.step(), editor->m_handles.angle());
    out->appendf("Markers=%d\n", editor->m_showMarkers ? 1 : 0);
    for (const std::string &scene : editor->m_scenes.recent())
      out->appendf("Recent=%s\n", scene.c_str());
    out->append("\n");
  };
  ImGui::AddSettingsHandler(&handler);
}

float EditorUISystem::panelWidth(float base) const {
  // Never more than a bit over a quarter of the window, so the view keeps its middle
  return std::min(ui(base), ImGui::GetIO().DisplaySize.x * 0.27f);
}

void EditorUISystem::fileDialogCallback(void *userdata, const char *const *filelist, int /*filter*/) {
  std::unique_ptr<std::string> id(static_cast<std::string *>(userdata));
  if (!id || !filelist || !filelist[0])
    return;
  std::string path = filelist[0];
  std::replace(path.begin(), path.end(), '\\', '/');
  PickedFile &picked = pickedFile();
  std::lock_guard<std::mutex> lock(picked.mutex);
  picked.id = *id;
  picked.path = std::move(path);
  picked.age = 0;
}

void EditorUISystem::pickFileButton(const char *id, char *buf, int bufSize, SDL_Window *window,
                                    const SDL_DialogFileFilter *filters, int nfilters) {
  {
    PickedFile &picked = pickedFile();
    std::lock_guard<std::mutex> lock(picked.mutex);
    if (picked.age >= 0 && picked.id == id && bufSize > 0) {
      std::strncpy(buf, picked.path.c_str(), static_cast<size_t>(bufSize) - 1);
      buf[bufSize - 1] = '\0';
      picked.age = -1;
    }
  }
  ImGui::SameLine();
  std::string label = std::string("...") + "##" + id;
  if (ImGui::Button(label.c_str()))
    SDL_ShowOpenFileDialog(fileDialogCallback, new std::string(id), window, filters, nfilters, nullptr, true);
}

void EditorUISystem::beginFrame(Engine &engine) {
  { // A picked file whose button is no longer drawn (its panel closed) is dropped after a few frames
    PickedFile &picked = pickedFile();
    std::lock_guard<std::mutex> lock(picked.mutex);
    if (picked.age >= 0 && ++picked.age > 3)
      picked.age = -1;
  }
  applyUiScale();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
  beginDockSpace(engine);
}

namespace {
constexpr float kExplorerWidth = 260.0f, kPropertiesWidth = 340.0f; // the default layout's columns, at scale 1
// Fixed, so the layout kept in imgui.ini finds its dock space again
ImGuiID dockSpaceId() { return ImHashStr("KeepEditorDockSpace"); }
} // namespace

// The default layout, like the fixed panels it replaces: the Scene Explorer and Settings in a column at the left, the
// Properties at the right, the Assets along the bottom, and the Game in the middle
void EditorUISystem::buildDefaultLayout(ImGuiID dockSpace, float width, float height) {
  width = std::max(width, 1.0f);
  const float left = panelWidth(kExplorerWidth) / width, right = panelWidth(kPropertiesWidth) / width;
  ImGui::DockBuilderRemoveNode(dockSpace);
  ImGui::DockBuilderAddNode(dockSpace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockSpace, ImVec2(width, std::max(height, 1.0f)));
  ImGuiID center = dockSpace, leftColumn = 0, rightColumn = 0, bottom = 0, settings = 0;
  leftColumn = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, left, nullptr, &center);
  rightColumn = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, right / (1.0f - left), nullptr, &center);
  bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.28f, nullptr, &center);
  settings = ImGui::DockBuilderSplitNode(leftColumn, ImGuiDir_Down, 0.45f, nullptr, &leftColumn);
  ImGui::DockBuilderDockWindow("Scene Explorer", leftColumn);
  ImGui::DockBuilderDockWindow("Settings", settings);
  ImGui::DockBuilderDockWindow("Terrain", settings); // a tab beside Settings, until it is opened
  ImGui::DockBuilderDockWindow("Properties", rightColumn);
  ImGui::DockBuilderDockWindow("Assets", bottom);
  ImGui::DockBuilderDockWindow("Profiler", bottom); // a tab beside Assets, until it is opened
  ImGui::DockBuilderDockWindow("Animator", bottom); // likewise
  ImGui::DockBuilderDockWindow("Shader Graph", bottom);
  ImGui::DockBuilderDockWindow("Behavior Tree", bottom);
  ImGui::DockBuilderDockWindow(kGamePanel, center);
  ImGui::DockBuilderFinish(dockSpace);
}

// The dock space and the Game panel are submitted first in the frame, so the Game panel's rectangle (the game view)
// is known before the scene is drawn. While the editor is closed or maximized the dock space is only kept alive
// (never shown), so the layout is still there, as it was, when the panels come back.
void EditorUISystem::beginDockSpace(Engine &engine) {
  const ImGuiIO &io = ImGui::GetIO();
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  const ImGuiID dockSpace = dockSpaceId();
  const bool previousMouse = m_gameMouse;

  m_docked = false;
  m_gameMouse = m_gameFocused = m_gameHovered = false;
  m_viewRect = glm::vec4(0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y);
  m_viewPixels = ViewRect();

  if (!m_renderUI && !m_bakeCubemapsNext)
    engine.editing().takeBakeReport(); // the game's own, nobody asked here: not news when the editor opens

  if (!(m_renderUI && !m_panelsHidden)) {
    if (ImGui::DockBuilderGetNode(dockSpace))
      ImGui::DockSpaceOverViewport(dockSpace, viewport,
                                   ImGuiDockNodeFlags_KeepAliveOnly | ImGuiDockNodeFlags_PassthruCentralNode);
    return;
  }

  // The menu bar first: it takes the top of the work area, which the dock space then fills. Maximized, it is hidden
  // with the panels: the game gets the whole window (the shortcuts still work).
  renderMainMenuBar(engine);

  // No layout yet (first run, or an imgui.ini from before docking, which has only window positions): the default one
  if (m_resetLayout || !ImGui::DockBuilderGetNode(dockSpace))
    // The bar's height is taken off by hand: in the bar's first frame the work area does not have it yet
    buildDefaultLayout(dockSpace, viewport->Size.x, viewport->Size.y - ImGui::GetFrameHeight());
  m_resetLayout = false;
  // A passthru dock space leaves a hole in its background only while the central node is empty; with the Game panel
  // docked there it would paint WindowBg over the whole picture. The panels draw their own backgrounds, so the dock
  // space's is not needed at all.
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::DockSpaceOverViewport(dockSpace, viewport, ImGuiDockNodeFlags_PassthruCentralNode);
  ImGui::PopStyleColor();
  m_docked = true;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs;
  const bool visible = ImGui::Begin(kGamePanel, nullptr, kFlags);
  ImGui::PopStyleVar();
  if (visible) {
    const ImVec2 position = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
    m_gameHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem); // also mid drag and drop
    m_gameFocused = ImGui::IsWindowFocused();
    // The panel's own mouse state: over it, or still holding a press that began there
    m_gameMouse = ImGui::IsAnyMouseDown() ? previousMouse : m_gameHovered;
    if (size.x >= 8.0f && size.y >= 8.0f)
      m_lastGameRect = glm::vec4(position.x, position.y, size.x, size.y);
  }
  ImGui::End();

  if (m_lastGameRect.z > 0.0f) {
    // Whole framebuffer pixels, so the picture and the mouse agree; y from the top
    const ImVec2 scale = io.DisplayFramebufferScale;
    const float fx = scale.x > 0.0f ? scale.x : 1.0f, fy = scale.y > 0.0f ? scale.y : 1.0f;
    const int x0 = static_cast<int>(std::lround(m_lastGameRect.x * fx)),
              y0 = static_cast<int>(std::lround(m_lastGameRect.y * fy));
    const int x1 = static_cast<int>(std::lround((m_lastGameRect.x + m_lastGameRect.z) * fx));
    const int y1 = static_cast<int>(std::lround((m_lastGameRect.y + m_lastGameRect.w) * fy));
    m_viewPixels = ViewRect{x0, y0, std::max(x1 - x0, 1), std::max(y1 - y0, 1), true};
    m_viewRect = glm::vec4(x0 / fx, y0 / fy, m_viewPixels.width / fx, m_viewPixels.height / fy);
    // What is drawn over the view (selection boxes, the gizmo) stays out of the panels
    ImGui::GetBackgroundDrawList()->PushClipRect(
        ImVec2(m_viewRect.x, m_viewRect.y), ImVec2(m_viewRect.x + m_viewRect.z, m_viewRect.y + m_viewRect.w), false);
  }
}

EditorView EditorUISystem::toolView() const {
  EditorView view;
  view.rect = m_viewRect;
  view.forEditor = m_viewForEditor;
  view.toolsHaveClicks = m_viewForEditor && !m_altPicking;
  view.mouseOnPanels = mouseOnPanels();
  view.mouseOnGizmo = m_gizmo.takesPress();
  return view;
}

bool EditorUISystem::mouseOnPanels() const { return ImGui::GetIO().WantCaptureMouse && !m_gameMouse; }

void EditorUISystem::endFrame(Renderer &renderer) {
  ImGui::Render();
  if (ImGui::GetDrawData()->TotalIdxCount > 0)
    m_imgui->draw(renderer.screenTarget());
}

void EditorUISystem::update(SystemManager &systemManager) {
  auto &state = systemManager.getSystem<StateSystem>();
  auto &windowSystem = systemManager.getSystem<WindowSystem>();

  m_renderUI = state.isToggled(Toggle::ShowUI);
  m_showStats = state.isToggled(Toggle::ShowStats);
  m_showProfiler = state.isToggled(Toggle::ShowProfiler);

  // Opening the editor gives the cursor back (a game that locks it for aiming would leave the panels unreachable),
  // and closing it gives the game the lock it had
  if (m_renderUI && !m_wasShown) {
    m_lockBeforeShown = state.isToggled(Toggle::CursorLock);
    state.setToggle(Toggle::CursorLock, false);
  } else if (!m_renderUI && m_wasShown && !state.isToggled(Toggle::CursorLock)) {
    state.setToggle(Toggle::CursorLock, m_lockBeforeShown);
  }
  m_wasShown = m_renderUI;

  // Looking around with the right button holds the mouse like the lock does
  windowSystem.setCursor(state.isToggled(Toggle::CursorLock) ||
                         systemManager.getSystem<InputSystem>().isEditorFlying());
}

void EditorUISystem::render(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
                            ComponentManager &componentManager) {
  // The material previews the panels asked for last frame, drawn before the panels show them
  if (m_materialPreview)
    m_materialPreview->update(systemManager.getSystem<ResourceSystem>());
  m_ui.drawPreview(engine);
  // What the game destroyed (a script's destroy, an area streamed out) leaves the selection, so no panel adds a
  // component to, or drags, an entity that is gone
  const bool selectionDead = (selectedEntity != -1 && !entityManager.isAlive(selectedEntity)) ||
                             std::any_of(m_selection.begin(), m_selection.end(),
                                         [&](Entity entity) { return !entityManager.isAlive(entity); });
  if (selectionDead) {
    pruneSelection(entityManager);
    m_gizmo.letGoOfAll();
  }
  // Script errors show on screen, editor open or not, until the script loads and runs cleanly again; not to players
  // (they are in the log)
  const std::string &scriptError = engine.scripts().getLastError();
  if (!scriptError.empty() && Engine::developerTools()) {
    ImGui::SetNextWindowPos(ImVec2(m_viewRect.x + m_viewRect.z * 0.5f, m_viewRect.y + m_viewRect.w - 12.0f),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.9f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.45f, 0.08f, 0.08f, 1.0f));
    ImGui::Begin("##ScriptError", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoInputs);
    ImGui::TextUnformatted("Script error");
    ImGui::PushTextWrapPos(m_viewRect.z * 0.7f);
    ImGui::TextUnformatted(scriptError.c_str());
    ImGui::PopTextWrapPos();
    ImGui::End();
    ImGui::PopStyleColor();
  }

  // Closing the window asks first when something is not saved; the panels are brought back to ask
  if (!m_quitGuardSet) {
    m_quitGuardSet = true;
    engine.editing().setQuitGuard([this, &engine]() { return askBeforeQuit(engine); });
  }
  const bool panels = m_renderUI && !m_panelsHidden;
  if (m_showStats)
    renderStatsOverlay(engine, systemManager);

  if (!m_renderUI) {
    engine.editing().endCheckpoint(); // hiding the panels (F2) mid-edit ends the edit
    m_terrain.endStroke();
    return;
  }

  // Tab and Shift+Space maximize the game view (hide the panels) and bring them back (not while typing)
  const ImGuiIO &io = ImGui::GetIO();
  const bool quiet =
      !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !systemManager.getSystem<CameraSystem>().isNavigating();
  if (quiet && ((ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !io.KeyShift) ||
                (ImGui::IsKeyPressed(ImGuiKey_Space, false) && io.KeyShift)))
    toggleMaximized();
  followPlayMode(engine.editing().isTesting());
  const bool playing = !engine.editing().isFrozen() && !engine.time().isPaused();
  m_altPicking = playing && io.KeyAlt;
  m_viewForEditor = !playing || io.KeyAlt;

  CameraSystem::ViewSettings &view = systemManager.getSystem<CameraSystem>().viewSettings;
  if (std::exchange(m_viewSettingsRead, false))
    view = m_viewSettings;
  m_viewSettings = view; // for imgui.ini, which is written with no system at hand

  handleSceneShortcuts(engine, systemManager);
  handleHistoryShortcuts(engine, systemManager);
  handleEditShortcuts(engine, systemManager, componentManager);
  m_explorerFocused = false; // set again as it is drawn, below
  beginEditTracking(engine);
  if (panels)
    renderSettingsPanel(engine, entityManager, systemManager, componentManager);
  if (m_showNavigation) {
    drawNavigation(engine, systemManager);
    drawNavLinks(engine, systemManager, componentManager, -1);
  } else if (selectedEntity != -1 && componentManager.has<NavLink>(selectedEntity)) {
    drawNavLinks(engine, systemManager, componentManager, selectedEntity);
  }
  if (m_showAgents)
    drawAgents(engine, systemManager);
  if (m_showStreaming)
    drawStreaming(engine, systemManager);
  if (m_showHitboxes)
    drawHitboxes(systemManager, componentManager);
  if (m_showAudioOcclusion) {
    drawAudioOcclusion(systemManager);
    drawReverbZones(systemManager, componentManager, -1);
  } else if (selectedEntity != -1 && componentManager.has<ReverbZone>(selectedEntity)) {
    drawReverbZones(systemManager, componentManager, selectedEntity);
  }
  if (m_showSpringBones)
    drawSpringBones(systemManager, componentManager);
  if (m_showRagdolls)
    drawRagdolls(systemManager, componentManager);
  if (engine.editing().occlusionDebugView())
    drawOcclusionBuffer(systemManager);
  if (panels)
    renderSceneExplorer(engine, systemManager, componentManager);
  if (panels)
    renderAssetPanel(engine, systemManager);
  if (panels && m_showProfiler)
    m_profiler.draw(engine, m_uiScale);
  else
    m_profiler.hidden();
  updateAutoBounds(engine);
  if (panels && m_terrain.shown())
    m_terrain.draw(engine, componentManager, selectedEntity, m_window);
  if (panels)
    m_animator.draw(engine, systemManager, componentManager);
  else
    m_animator.releaseKeys();
  if (panels && m_shaderGraph.wantsDrawing())
    m_shaderGraph.draw(engine, systemManager, componentManager, m_uiScale);
  else
    m_shaderGraph.releaseKeys();
  if (panels && m_ui.wantsDrawing())
    m_ui.draw(engine, m_uiScale);
  else
    m_ui.releaseKeys();
  if (panels)
    m_behavior.draw(engine, m_uiScale);
  else
    m_behavior.releaseKeys();
  renderPlayToolbar(engine, systemManager);
  m_gizmo.newFrame();
  m_gizmo.updateBodyGrab(engine, m_viewForEditor);
  if (panels)
    renderPropertiesPanel(engine, systemManager, componentManager); // always there, so its dock slot is not empty
  if (m_selectedSceneArea >= 0) {
    renderWorldAreaGizmo(engine, systemManager, componentManager); // the selected area takes the gizmo's place
  } else if (jointEditActive(engine, componentManager)) {
    drawSelectionBoxes(systemManager, componentManager);
    renderJointGizmo(engine, systemManager, componentManager);
  } else if (navLinkEditActive(engine, componentManager)) {
    drawSelectionBoxes(systemManager, componentManager);
    renderNavLinkGizmo(systemManager, componentManager);
  } else if (const OffsetHandle handle = offsetHandle(engine);
             handle != OffsetHandle::None || hurtboxEditActive(engine)) {
    drawSelectionBoxes(systemManager, componentManager);
    renderOffsetGizmo(systemManager, componentManager, handle);
  } else if (m_terrain.sculpting()) {
    m_gizmo.hideHandles(); // the brush's turn: a gizmo would be in its way
  } else if (selectedEntity != -1) {
    drawSelectionBoxes(systemManager, componentManager);
    m_gizmo.draw(systemManager, componentManager, toolView());
  } else if (m_selectedSceneId != -1) {
    renderSceneGizmo(engine, systemManager, componentManager); // the selected scene: moves its roots
  }
  updateMarkers(engine, systemManager, componentManager);
  // The models of the Far Model whose count the Properties panel has under the mouse this frame
  for (Entity part : m_farModelHighlight)
    if (engine.entity(part).valid() && componentManager.has<Transform>(part))
      drawBox(systemManager, componentManager, part, IM_COL32(90, 210, 255, 200), 1.2f);
  m_farModelHighlight.clear();
  renderViewportHint(systemManager);
  handleAssetDrop(engine, systemManager, componentManager);
  handleDroppedFiles(engine, systemManager);
  m_scenes.draw(engine);
  m_materials.draw(engine);
  m_prefabs.drawSaveDialog(engine);
  m_scenes.deleteRequestedArea(engine);
  // With a brush out, the view's clicks are the brush's
  m_terrain.updateBrushes(engine, systemManager, componentManager, selectedEntity, toolView());
  handleClickSelection(engine, systemManager, componentManager);
  endEditTracking(engine);
  commitAssetEdit(engine);
  m_animator.syncGraph(engine);
}

void EditorUISystem::toggleMaximized() {
  m_panelsHidden = !m_panelsHidden;
  m_maximizedByPlay = false; // the user's own choice from here on
}

// Maximize on Play: Play hides the panels, Stop brings them back, unless the user changed that meanwhile
void EditorUISystem::followPlayMode(bool playing) {
  if (m_wasPlaying != playing) {
    if (playing && m_maximizeOnPlay && !m_panelsHidden) {
      m_panelsHidden = true;
      m_maximizedByPlay = true;
    } else if (!playing && m_maximizedByPlay) {
      m_panelsHidden = false;
      m_maximizedByPlay = false;
    }
  }
  m_wasPlaying = playing;
}

void EditorUISystem::handleHistoryShortcuts(Engine &engine, SystemManager &systemManager) {
  // Not while a text field has the keyboard: it undoes its own typing (and InputSystem keeps these keys from the game).
  // Nor while flying the camera: Ctrl is a key for going down there.
  const ImGuiIO &io = ImGui::GetIO();
  if (!io.KeyCtrl || io.KeyAlt || io.WantTextInput || systemManager.getSystem<CameraSystem>().isNavigating())
    return;
  if (ImGui::IsKeyPressed(ImGuiKey_Z))
    undoOrRedo(engine, io.KeyShift);
  else if (ImGui::IsKeyPressed(ImGuiKey_Y))
    undoOrRedo(engine, true);
}

// An edit is whatever happens between a click on the editor (a panel, the gizmo or a resize handle) and the moment
// the mouse is up and no widget is active. The scene is copied when the click lands, before the widget acts on it
// (a slider moves on the very click), and the copy is kept as an undo step only if the scene differs when the edit
// ends. A click on empty space (selecting) starts nothing.
void EditorUISystem::beginEditTracking(Engine &engine) {
  const bool onEditor = mouseOnPanels() || m_gizmo.hovered();
  if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !onEditor)
    return;
  // A click while an edit is still open (a text field keeps it open until something else is clicked) closes it first,
  // so what the click does is a step of its own
  engine.editing().endCheckpoint();
  engine.editing().beginCheckpoint();
}

void EditorUISystem::endEditTracking(Engine &engine) {
  const bool busy = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsAnyItemActive() || ImGuizmo::IsUsing();
  if (busy || m_gizmo.resizing())
    return;
  engine.editing().endCheckpoint();
}

void EditorUISystem::renderPlayToolbar(Engine &engine, SystemManager &systemManager) {
  const ImGuiIO &io = ImGui::GetIO();
  const EngineEditing::PlayMode mode = engine.editing().playMode();

  // Ctrl+P: Play from Editing, Stop while testing, and pause a running game. Ctrl+Shift+P: Pause and Resume a test.
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false) && !io.WantTextInput &&
      !systemManager.getSystem<CameraSystem>().isNavigating()) {
    if (io.KeyShift) {
      if (mode == EngineEditing::PlayMode::Testing || mode == EngineEditing::PlayMode::Running)
        engine.editing().pause();
      else if (mode == EngineEditing::PlayMode::Paused)
        engine.editing().resume();
    } else if (mode == EngineEditing::PlayMode::Editing)
      engine.editing().play();
    else if (mode == EngineEditing::PlayMode::Testing || mode == EngineEditing::PlayMode::Paused)
      engine.editing().stop();
    else
      engine.editing().pause();
  }

  // A small bar at the top right of the view
  const float right = m_viewRect.x + m_viewRect.z - ui(8.0f);
  ImGui::SetNextWindowPos(ImVec2(right, m_viewRect.y + ui(6.0f)), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowBgAlpha(0.85f);
  ImGui::Begin("##PlayToolbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
  auto historyButton = [&](const char *label, bool enabled, const char *tooltip, const std::function<void()> &action) {
    ImGui::BeginDisabled(!enabled);
    if (ImGui::Button(label))
      action();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", tooltip);
  };
  const bool assetUndo = !engine.editing().isTesting() && m_assetHistory.undoCount() > 0;
  const bool assetRedo = !engine.editing().isTesting() && m_assetHistory.redoCount() > 0;
  historyButton("Undo", engine.editing().canUndo() || assetUndo,
                "Undoes the last edit (Ctrl+Z); not available while testing", [&] { undoOrRedo(engine, false); });
  ImGui::SameLine();
  historyButton("Redo", engine.editing().canRedo() || assetRedo, "Does the undone edit again (Ctrl+Shift+Z or Ctrl+Y)",
                [&] { undoOrRedo(engine, true); });
  ImGui::SameLine();
  if (ImGui::Button(m_panelsHidden ? "Restore" : "Maximize"))
    toggleMaximized();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s the panels, keeping the editor going: click to select, the gizmo, the camera\n"
                      "(Shift+Space or Tab)",
                      m_panelsHidden ? "Shows" : "Hides");
  ImGui::SameLine();
  const bool editing = mode == EngineEditing::PlayMode::Editing;
  const bool gridHighlight = editing && m_showEditorGrid;
  ImGui::BeginDisabled(!editing);
  if (gridHighlight)
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  if (ImGui::Button("Grid"))
    m_showEditorGrid = !m_showEditorGrid;
  if (gridHighlight)
    ImGui::PopStyleColor();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Shows the horizontal XZ ground grid (y = 0) while editing");
  ImGui::SameLine();
  const bool markersShown = m_showMarkers && !engine.editing().isTesting();
  ImGui::BeginDisabled(engine.editing().isTesting());
  if (markersShown)
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  if (ImGui::Button("Markers")) {
    m_showMarkers = !m_showMarkers;
    ImGui::MarkIniSettingsDirty();
  }
  if (markersShown)
    ImGui::PopStyleColor();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Shows a marker on each light, camera, emitter, sound, zone and empty entity while editing:\n"
                      "click it to select, drag it to move. Dim: something is in front of it");
  ImGui::SameLine();
  ImGui::TextDisabled("|");
  ImGui::SameLine();
  const ImVec4 green(0.25f, 0.65f, 0.3f, 1.0f), red(0.75f, 0.2f, 0.2f, 1.0f), stone(0.36f, 0.39f, 0.44f, 1.0f);
  auto coloredButton = [this](const char *label, const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_Button, color);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x + 0.1f, color.y + 0.1f, color.z + 0.1f, 1.0f));
    const bool pressed = ImGui::Button(label, ImVec2(ui(70.0f), 0.0f));
    ImGui::PopStyleColor(2);
    return pressed;
  };
  if (mode == EngineEditing::PlayMode::Running) {
    if (coloredButton("Pause", stone))
      engine.editing().pause();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Freezes the game to edit the scene (Ctrl+P or Ctrl+Shift+P). Changes made here are kept:\n"
                        "there is no way back. Pause, then Play, tests the game with a way back (Stop)");
    ImGui::SameLine();
    ImGui::TextDisabled("Live: changes are kept");
  } else if (mode == EngineEditing::PlayMode::Editing) {
    if (coloredButton("Play", green))
      engine.editing().play();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Runs the game from the scene as it is now (Ctrl+P); Stop puts everything back");
    ImGui::SameLine();
    ImGui::TextDisabled("Editing");
  } else if (mode == EngineEditing::PlayMode::Testing) {
    if (coloredButton("Pause", stone))
      engine.editing().pause();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Freezes the test; the camera and the editor keep working (Ctrl+Shift+P)");
    ImGui::SameLine();
    if (coloredButton("Stop", red))
      engine.editing().stop();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Puts every entity back as it was at Play (Ctrl+P)");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1.0f), "Playing");
  } else {
    if (coloredButton("Resume", green))
      engine.editing().resume();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Continues the test (Ctrl+Shift+P), edits made while paused included");
    ImGui::SameLine();
    if (coloredButton("Stop", red))
      engine.editing().stop();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ends the test and puts every entity back as it was at Play, edits made while paused\n"
                        "included (Ctrl+P)");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.3f, 1.0f), "Paused (test)");
  }
  ImGui::End();
}
