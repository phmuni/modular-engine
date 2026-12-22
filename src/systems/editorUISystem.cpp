// Editor UI implementation: the ImGui scene explorer, properties panel and settings panel (F2), apart from the game
// UI that games build with RmlUi (GameUISystem).

#include "systems/editorUISystem.h"
#include "components/trail.h"
#include "components/farModel.h"
#include "components/terrain.h"
#include "components/ragdoll.h"
#include "systems/ragdollSystem.h"
#include <RmlUi/Core/Context.h>
#include "components/animationStateMachine.h"
#include "components/animator.h"
#include "components/audioSource.h"
#include "components/reverbZone.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/hitbox.h"
#include "components/joint.h"
#include "components/light.h"
#include "components/model.h"
#include "components/name.h"
#include "components/saveId.h"
#include "components/parent.h"
#include "components/prefabInstance.h"
#include "components/particleEmitter.h"
#include "components/cubemap.h"
#include "components/lightProbeVolume.h"
#include "components/lightmap.h"
#include "components/skybox.h"
#include "components/characterController.h"
#include "components/rigidBody.h"
#include "components/script.h"
#include "components/tags.h"
#include "components/transform.h"
#include "foundation/core/engine.h"
#include "rendering/resources/modelExtract.h"
#include "systems/editor/sharedClips.h"
#include "foundation/core/logger.h"
#include "systems/animationGraph.h"
#include "systems/animationSystem.h"
#include "systems/editor/jointHandles.h"
#include "systems/editor/sceneFiles.h"
#include "systems/editor/sceneFilter.h"
#include "systems/editor/surfacePlacement.h"
#include "systems/materialFile.h"
#include "systems/modelQueries.h"
#include "systems/navigationSystem.h"
#include "systems/scriptSystem.h"
#include "rendering/resources/material.h"
#include "rendering/resources/mesh.h"
#include "rendering/resources/textureUploader.h"
#include "systems/audioSystem.h"
#include "systems/sceneSerializer.h"
#include "systems/cameraSystem.h"
#include "systems/inputSystem.h"
#include "systems/lightSystem.h"
#include "systems/sceneSky.h"
#include "systems/renderSystem.h"
#include "systems/resourceSystem.h"
#include "systems/sceneSystem.h"
#include "systems/stateSystem.h"
#include "systems/timeSystem.h"
#include "systems/transformSystem.h"
#include "systems/windowSystem.h"

#include <SDL3/SDL_clipboard.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <array>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // the settings handler that keeps the interface scale in imgui.ini
#include <imgui/imgui_impl_opengl3.h>
#include <imgui/imgui_impl_sdl3.h>
#include <ImGuizmo.h> // after imgui.h, which it does not include itself
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
constexpr float kBaseFontSize = 13.0f; // ImGui's built-in font
} // namespace

EditorUISystem::EditorUISystem(SDL_Window *window, SDL_GLContext glContext) : m_window(window) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable; // the panels dock around the Game view
  ImGui::StyleColorsDark();
  g_baseStyle = ImGui::GetStyle();

  ImGui_ImplSDL3_InitForOpenGL(window, glContext);
  ImGui_ImplOpenGL3_Init("#version 330");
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
  ImFontConfig font;
  font.SizePixels = kBaseFontSize * m_uiScale * density;
  io.Fonts->AddFontDefault(&font);
  io.FontGlobalScale = 1.0f / density;
  ImGui_ImplOpenGL3_DestroyFontsTexture(); // NewFrame builds it again
  ImGuiStyle &style = ImGui::GetStyle();
  style = g_baseStyle;
  style.ScaleAllSizes(m_uiScale);
}

// "[ModularEditor][UI]" with the scale the user chose, next to the panels' places in imgui.ini
void EditorUISystem::registerSettings() {
  ImGuiSettingsHandler handler;
  handler.TypeName = "ModularEditor";
  handler.TypeHash = ImHashStr("ModularEditor");
  handler.UserData = this;
  handler.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, const char *name) -> void * {
    static int entry;
    if (std::strcmp(name, "UI") != 0)
      return nullptr;
    static_cast<EditorUISystem *>(handler->UserData)->m_recentScenes.clear(); // the file's list replaces it
    return &entry;
  };
  handler.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, void *, const char *line) {
    float scale = 0.0f;
    int maximizeOnPlay = 0;
    auto *editor = static_cast<EditorUISystem *>(handler->UserData);
    if (std::sscanf(line, "Scale=%f", &scale) == 1)
      editor->m_uiScaleUser = scale > 0.0f ? std::clamp(scale, kMinUiScale, kMaxUiScale) : 0.0f;
    else if (std::sscanf(line, "MaximizeOnPlay=%d", &maximizeOnPlay) == 1)
      editor->m_maximizeOnPlay = maximizeOnPlay != 0;
    else if (std::strncmp(line, "Recent=", 7) == 0 && line[7] != '\0' && editor->m_recentScenes.size() < sceneFiles::kMaxRecent)
      editor->m_recentScenes.emplace_back(line + 7); // written newest first
  };
  handler.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, ImGuiTextBuffer *out) {
    const auto *editor = static_cast<EditorUISystem *>(handler->UserData);
    out->appendf("[%s][UI]\nScale=%.3f\nMaximizeOnPlay=%d\n", handler->TypeName, editor->m_uiScaleUser,
                 editor->m_maximizeOnPlay ? 1 : 0);
    for (const std::string &scene : editor->m_recentScenes)
      out->appendf("Recent=%s\n", scene.c_str());
    out->append("\n");
  };
  ImGui::AddSettingsHandler(&handler);
}

float EditorUISystem::panelWidth(float base) const {
  // Never more than a bit over a quarter of the window, so the view keeps its middle
  return std::min(ui(base), ImGui::GetIO().DisplaySize.x * 0.27f);
}

namespace {
// The file a dialog picked, for the "..." button that opened it (by its id). SDL calls back later, maybe on another
// thread, and the text field the button fills may be gone by then (another entity selected): the path waits here and
// the button copies it into its field the next time it is drawn, a frame or two at most
struct PickedFile {
  std::mutex mutex;
  std::string id;
  std::string path;
  int age = -1; // frames since it came; -1: none waiting
};
PickedFile &pickedFile() {
  static PickedFile picked;
  return picked;
}
} // namespace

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
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
  beginDockSpace(engine);
}

namespace {
constexpr const char *kGamePanel = "Game";
constexpr float kExplorerWidth = 260.0f, kPropertiesWidth = 340.0f; // the default layout's columns, at scale 1
// Fixed, so the layout kept in imgui.ini finds its dock space again
ImGuiID dockSpaceId() { return ImHashStr("ModularEditorDockSpace"); }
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
    const int x0 = static_cast<int>(std::lround(m_lastGameRect.x * fx)), y0 = static_cast<int>(std::lround(m_lastGameRect.y * fy));
    const int x1 = static_cast<int>(std::lround((m_lastGameRect.x + m_lastGameRect.z) * fx));
    const int y1 = static_cast<int>(std::lround((m_lastGameRect.y + m_lastGameRect.w) * fy));
    m_viewPixels = ViewRect{x0, y0, std::max(x1 - x0, 1), std::max(y1 - y0, 1), true};
    m_viewRect = glm::vec4(x0 / fx, y0 / fy, m_viewPixels.width / fx, m_viewPixels.height / fy);
    // What is drawn over the view (selection boxes, the gizmo) stays out of the panels
    ImGui::GetBackgroundDrawList()->PushClipRect(ImVec2(m_viewRect.x, m_viewRect.y),
                                                 ImVec2(m_viewRect.x + m_viewRect.z, m_viewRect.y + m_viewRect.w), false);
  }
}

bool EditorUISystem::mouseOnPanels() const { return ImGui::GetIO().WantCaptureMouse && !m_gameMouse; }

void EditorUISystem::endFrame() {
  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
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

namespace {
const ImVec4 kPrefabLinkColor(0.45f, 0.7f, 1.0f, 1.0f); // linked prefab instances in the lists

// Name of the key bound to a toggle in the default keybinds, or nullptr
const char *toggleKeyName(Toggle toggle) {
  for (const auto &[scancode, bound] : EngineConfig::DEFAULT_TOGGLE_KEYBINDS)
    if (bound == toggle)
      return SDL_GetScancodeName(scancode);
  return nullptr;
}
} // namespace

void EditorUISystem::recordFrame(float frameSeconds, float workSeconds) {
  m_statsElapsed += frameSeconds;
  m_statsWork += workSeconds;
  m_statsMaxFrame = std::max(m_statsMaxFrame, frameSeconds);
  ++m_statsFrames;

  if (m_statsElapsed < kStatsWindow)
    return;

  m_shownFps = static_cast<float>(m_statsFrames) / m_statsElapsed;
  m_shownFrameMs = m_statsElapsed * 1000.0f / static_cast<float>(m_statsFrames);
  m_shownWorkMs = m_statsWork * 1000.0f / static_cast<float>(m_statsFrames);
  m_shownMaxMs = m_statsMaxFrame * 1000.0f;

  m_statsElapsed = m_statsWork = m_statsMaxFrame = 0.0f;
  m_statsFrames = 0;
}

void EditorUISystem::renderViewportHint(SystemManager &systemManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  if (!cameraSystem.canNavigate(systemManager.getSystem<StateSystem>()))
    return;
  ImGui::SetNextWindowPos(ImVec2(m_viewRect.x + m_viewRect.z * 0.5f, m_viewRect.y + m_viewRect.w - ui(10.0f)),
                          ImGuiCond_Always, ImVec2(0.5f, 1.0f));
  ImGui::SetNextWindowBgAlpha(0.45f);
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("##viewportHint", nullptr, kFlags)) {
    if (cameraSystem.isNavigating()) {
      ImGui::Text("Flying   speed x%.2f   Shift: faster   Q/E: up/down", cameraSystem.getFlySpeedScale());
    } else {
      ImGui::TextDisabled("Right-drag: look  |  WASD: fly  |  Wheel: speed  |  Drag an object: move it (Align on: onto surfaces)");
    }
  }
  ImGui::End();
}

void EditorUISystem::renderStatsOverlay(Engine &engine, SystemManager &systemManager) {
  constexpr float kMargin = 10.0f;
  ImGui::SetNextWindowPos(ImVec2(m_viewRect.x + m_viewRect.z - kMargin, m_viewRect.y + kMargin), ImGuiCond_Always,
                          ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowBgAlpha(0.6f);

  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("##stats", nullptr, kFlags)) {
    ImGui::Text("%.0f FPS", m_shownFps);
    ImGui::Text("frame  %6.2f ms", m_shownFrameMs);
    ImGui::Text("work   %6.2f ms", m_shownWorkMs);
    ImGui::Text("max    %6.2f ms", m_shownMaxMs);
    const int triangles = systemManager.getSystem<RenderSystem>().getRenderer().getStats().triangles;
    ImGui::Text("tris   %6.2f M", static_cast<double>(triangles) * 1e-6);
    const RenderSystem::OcclusionStats &occlusion = systemManager.getSystem<RenderSystem>().occlusionStats();
    if (occlusion.active)
      ImGui::Text("occl   %6d hidden (%.2f ms)", occlusion.culled, occlusion.milliseconds);
    // The profiler records while this overlay is up: the frame's CPU work, the GPU's span, and the dearest passes
    const std::vector<ProfileEntry> profile = engine.profile();
    if (const ProfileEntry *frame = Profiler::find(profile, "frame")) {
      const ProfileEntry *swap = Profiler::find(profile, "swap");
      ImGui::Separator();
      ImGui::Text("cpu    %6.2f ms", frame->cpuMs - (swap ? swap->cpuMs : 0.0));
      const ProfileEntry *render = Profiler::find(profile, "frame/render");
      if (render && render->hasGpu())
        ImGui::Text("gpu    %6.2f ms", render->gpuMs);
      else
        ImGui::TextDisabled("gpu         n/a");
      // The passes with nothing timed inside them, dearest first
      std::vector<const ProfileEntry *> passes;
      for (size_t i = 0; i < profile.size(); ++i) {
        const bool inner = i + 1 < profile.size() && profile[i + 1].depth > profile[i].depth && profile[i + 1].hasGpu();
        if (profile[i].hasGpu() && !inner && profile[i].depth >= 2)
          passes.push_back(&profile[i]);
      }
      std::sort(passes.begin(), passes.end(), [](const ProfileEntry *a, const ProfileEntry *b) { return a->gpuMs > b->gpuMs; });
      for (size_t i = 0; i < passes.size() && i < 3; ++i)
        ImGui::Text("%-12.12s %5.2f", passes[i]->name.c_str(), passes[i]->gpuMs);
    }
    if (engine.isStreaming()) {
      int loaded = 0, loading = 0, total = 0;
      for (const StreamingArea &area : engine.streamingAreas()) {
        ++total;
        loaded += area.state == StreamingState::Loaded || area.state == StreamingState::Unloading;
        loading += area.state == StreamingState::Loading;
      }
      ImGui::Text("areas  %d/%d%s", loaded, total, loading ? " (loading)" : "");
    }
  }
  ImGui::End();
}

namespace {
// A dropdown of the collision layers; true when another was picked. A name no layer has (a scene made for other
// layers) is shown as it is, and counts as "default" until changed.
bool layerCombo(const char *label, std::string &layer, const CollisionLayers &layers) {
  bool changed = false;
  const std::string shown = layers.indexOf(layer) < 0 ? layer + " (no such layer)" : layer;
  if (ImGui::BeginCombo(label, shown.c_str())) {
    for (const std::string &name : layers.names())
      if (ImGui::Selectable(name.c_str(), name == layer)) {
        layer = name;
        changed = true;
      }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Which layers it collides with is set in Settings, Collision layers");
  return changed;
}
} // namespace

void EditorUISystem::renderSettingsPanel(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  auto &state = systemManager.getSystem<StateSystem>();
  auto &timeSystem = systemManager.getSystem<TimeSystem>();
  auto &renderSystem = systemManager.getSystem<RenderSystem>();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();

  // Docked under the Scene Explorer in the default layout
  if (!ImGui::Begin("Settings")) {
    ImGui::End();
    return;
  }
  // Leave room for slider labels
  ImGui::PushItemWidth(-ImGui::GetFontSize() * 6.0f);

  auto toggleCheckbox = [&](const char *label, Toggle toggle, const char *tooltip = nullptr) {
    bool value = state.isToggled(toggle);
    if (ImGui::Checkbox(label, &value))
      state.setToggle(toggle, value);
    if (tooltip && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", tooltip);
    if (const char *key = toggleKeyName(toggle)) {
      ImGui::SameLine();
      ImGui::TextDisabled("[%s]", key);
    }
  };

  if (ImGui::CollapsingHeader("Performance")) {
    const RenderStats &stats = renderSystem.getRenderer().getStats();
    ImGui::Text("%.0f FPS  |  %.2f ms frame", m_shownFps, m_shownFrameMs);
    ImGui::Text("Work before swap: %.2f ms", m_shownWorkMs);
    ImGui::Text("Draw calls: %d", stats.drawCalls);
    ImGui::Text("Meshes drawn: %d  (culled: %d, occluded: %d)", stats.meshesDrawn, renderSystem.getCulledCount(),
                stats.occlusionCulled);
    ImGui::Text("Triangles: %d  (shadow passes: %d)", stats.triangles, renderSystem.getShadowTriangles());
    if (int pointShadows = renderSystem.getPointShadowCount())
      ImGui::Text("Point shadows: %d  (re-rendered this frame: %d)", pointShadows,
                  renderSystem.getPointShadowUpdates());
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Includes the shadow pass; culled meshes were outside the camera, occluded ones behind others");
    {
      const RenderSystem::OcclusionStats &occlusion = renderSystem.occlusionStats();
      if (occlusion.active)
        ImGui::Text("Occlusion: %d occluders (%d triangles, %.0f%% of the view), %d tested, %d hidden (%.2f ms)",
                    occlusion.occluders, occlusion.occluderTriangles, occlusion.coverage * 100.0f, occlusion.tested,
                    occlusion.culled, occlusion.milliseconds);
      else
        ImGui::TextDisabled("Occlusion: off");
    }
    {
      const ClusteredLights::Stats &lights = renderSystem.lightStats();
      ImGui::Text("Lights: %d point/spot, %d directional (cluster build %.2f ms)", lights.lights, lights.directional,
                  lights.buildMs);
    }
    ImGui::Text("Particles: %d", stats.particles);
    ImGui::Text("Entities: %zu", entityManager.count());
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    ImGui::Text("Materials: %zu  |  Cached textures: %zu", resourceSystem.getMaterialCount(),
                resourceSystem.getTextureCount());
    if (size_t streaming = TextureUploader::pendingCount())
      ImGui::Text("Textures still uploading: %zu", streaming);
    toggleCheckbox("Performance overlay", Toggle::ShowStats);
    toggleCheckbox("Profiler panel", Toggle::ShowProfiler,
                   "CPU time per engine stage and GPU time per render pass (it records while it is open)");
    toggleCheckbox("VSync", Toggle::VSync, "Off shows how fast the engine can actually run");
  }

  // What the scene looks like and what it costs: resolution, antialiasing, detail and lighting
  if (ImGui::CollapsingHeader("Rendering")) {
    // The 3D scene only: these panels stay at the screen's own resolution
    int renderPercent = static_cast<int>(std::lround(engine.renderScale() * 100.0f));
    if (ImGui::SliderInt("Render scale", &renderPercent, static_cast<int>(Renderer::kMinRenderScale * 100.0f),
                         static_cast<int>(Renderer::kMaxRenderScale * 100.0f), "%d%%"))
      engine.setRenderScale(static_cast<float>(renderPercent) / 100.0f);
    if (ImGui::IsItemHovered()) {
      const glm::ivec2 scene = engine.renderResolution();
      ImGui::SetTooltip("Resolution the scene is drawn at, as a share of the screen's pixels (now %d x %d): below "
                        "100%% is faster, above sharper. The panels are not affected.",
                        scene.x, scene.y);
    }
    DynamicResolutionSettings dynamic = engine.dynamicResolution();
    bool dynamicChanged = ImGui::Checkbox("Dynamic resolution", &dynamic.enabled);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Draws the scene below Render scale while the GPU cannot keep up with the target, and goes back "
                        "up when it can");
    if (dynamic.enabled) {
      dynamicChanged |= ImGui::SliderFloat("Target FPS", &dynamic.targetFps, 20.0f, 240.0f, "%.0f");
      int lowest = static_cast<int>(std::lround(dynamic.minScale * 100.0f));
      if (ImGui::SliderInt("Lowest scale", &lowest, 50, 100, "%d%%")) {
        dynamic.minScale = static_cast<float>(lowest) / 100.0f;
        dynamicChanged = true;
      }
      ImGui::TextDisabled("Drawn at %.0f%% now", engine.currentRenderScale() * 100.0f);
    }
    if (dynamicChanged)
      engine.setDynamicResolution(dynamic);
    // Antialiasing and upscaling (graphicsSettings.h)
    {
      static const char *const kMsaaNames[] = {"Off", "2x", "4x", "8x"};
      const int samples = engine.msaa();
      int msaaIndex = samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0;
      if (ImGui::Combo("MSAA", &msaaIndex, kMsaaNames, 4))
        engine.setMsaa(msaaIndex == 0 ? 0 : 1 << msaaIndex);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Multisampling of the 3D scene (the GPU's maximum caps it). Also smooths the edges of "
                          "cut-out materials.");
      bool fxaa = engine.fxaa();
      if (ImGui::Checkbox("FXAA", &fxaa))
        engine.setFxaa(fxaa);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Post filter on the tone mapped image; softens remaining jagged edges");
      bool taa = engine.taa();
      if (ImGui::Checkbox("TAA", &taa))
        engine.setTaa(taa);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Temporal antialiasing: smooths over several frames, so it also calms what shimmers, at the "
                          "cost of a little sharpness. Works with or without MSAA.");
      ImGui::BeginDisabled(!taa);
      float taaSharpness = engine.taaSharpness();
      if (ImGui::SliderFloat("TAA sharpness", &taaSharpness, 0.0f, 1.0f, "%.2f"))
        engine.setTaaSharpness(taaSharpness);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("How much what TAA softens is sharpened back. Also sharpens what TAAU upscales.");
      // With TAA on, TAAU does the upscaling and FSR is skipped (see PostProcess), so its controls do nothing
      ImGui::BeginDisabled(taa);
      bool fsr = engine.fsr();
      if (ImGui::Checkbox("FSR 1.0", &fsr))
        engine.setFsr(fsr);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(taa ? "Not used while TAA is on: TAAU upscales the scene instead"
                              : "AMD FidelityFX Super Resolution 1.0: upscales the scene when Render scale is below 100%%");
      ImGui::BeginDisabled(taa || !fsr);
      float sharpness = engine.fsrSharpness();
      if (ImGui::SliderFloat("FSR 1.0 sharpness", &sharpness, kMinFsrSharpness, kMaxFsrSharpness, "%.2f stops"))
        engine.setFsrSharpness(sharpness);
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("RCAS sharpening: 0 is the sharpest, each stop halves it (AMD's default is 0.2)");
    }
    // Levels of detail (Model > Level of detail): how soon far models take their simplified versions
    float lodBias = engine.lodBias();
    if (ImGui::SliderFloat("LOD bias", &lodBias, 0.0f, 4.0f, lodBias <= 0.0f ? "off" : "%.2f"))
      engine.setLodBias(lodBias);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Models far enough that a simplified version differs by under a pixel times this are drawn "
                        "with it. 1 is about a pixel; higher takes coarser versions sooner, 0 turns them off.");
    bool impostors = engine.impostors();
    if (ImGui::Checkbox("Impostors", &impostors))
      engine.setImpostors(impostors);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Detailed models far away are drawn as flat pictures of themselves. See Model > Impostor.\n"
                        "%d drawn this way now, %d kinds of model with pictures.",
                        renderSystem.impostorCount(), renderSystem.impostorAtlases());
    bool occlusion = engine.occlusionCulling();
    if (ImGui::Checkbox("Occlusion culling", &occlusion))
      engine.setOcclusionCulling(occlusion);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Models fully hidden behind large opaque ones (walls, floors) are not drawn. The picture is "
                        "the same; shadows are not affected. See Model > Occluder / Occludable.");
    toggleCheckbox("Shadows", Toggle::Shadows);
    toggleCheckbox("Gamma-correct lighting", Toggle::GammaCorrect, "Lights in linear space; off is the old look");
    toggleCheckbox("Bloom", Toggle::Bloom, "Glow around light brighter than white (emission, highlights)");
    // Ambient occlusion (the scene's radius and intensity are the Skybox's: this edits those when there is one)
    bool ssaoOn = engine.ssao();
    if (ImGui::Checkbox("Ambient occlusion", &ssaoOn))
      engine.setSsao(ssaoOn);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Contact shadows in the ambient light, where objects meet and in creases. Direct lights and "
                        "emission are not affected.");
    if (ssaoOn) {
      SsaoSettings ssao = engine.ssaoSettings();
      bool changed = false;
      int quality = static_cast<int>(ssao.quality);
      if (ImGui::Combo("Quality##ssao", &quality, "Low\0Medium\0High\0")) {
        ssao.quality = static_cast<SsaoQuality>(quality);
        changed = true;
      }
      int method = static_cast<int>(ssao.method);
      if (ImGui::Combo("Method##ssao", &method, "SSAO\0GTAO\0")) {
        ssao.method = static_cast<AoMethod>(method);
        changed = true;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("GTAO is closer to how light really gets into corners, with no dark halos around things");
      changed |= ImGui::Checkbox("Half resolution##ssao", &ssao.halfResolution);
      changed |= ImGui::DragFloat("Radius##ssao", &ssao.radius, 0.01f, SsaoSettings::kMinRadius,
                                  SsaoSettings::kMaxRadius, "%.2f");
      changed |= ImGui::DragFloat("Intensity##ssao", &ssao.intensity, 0.01f, 0.0f, SsaoSettings::kMaxIntensity, "%.2f");
      if (changed)
        engine.setSsaoSettings(ssao);
    }
    bool ssrOn = engine.ssr();
    if (ImGui::Checkbox("Screen-space reflections", &ssrOn))
      engine.setSsr(ssrOn);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Reflects what is on the screen in glossy opaque surfaces (wet floors, polished metal) instead "
                        "of only the sky and baked probes.");
    if (ssrOn) {
      SsrSettings ssr = engine.ssrSettings();
      bool changed = false;
      int quality = static_cast<int>(ssr.quality);
      if (ImGui::Combo("Quality##ssr", &quality, "Low\0Medium\0High\0")) {
        ssr.quality = static_cast<SsrQuality>(quality);
        changed = true;
      }
      changed |= ImGui::Checkbox("Half resolution##ssr", &ssr.halfResolution);
      changed |= ImGui::DragFloat("Max distance##ssr", &ssr.maxDistance, 0.5f, SsrSettings::kMinMaxDistance,
                                  SsrSettings::kMaxMaxDistance, "%.1f");
      changed |= ImGui::DragFloat("Thickness##ssr", &ssr.thickness, 0.01f, SsrSettings::kMinThickness,
                                  SsrSettings::kMaxThickness, "%.2f");
      changed |= ImGui::DragFloat("Max roughness##ssr", &ssr.maxRoughness, 0.01f, SsrSettings::kMinMaxRoughness,
                                  SsrSettings::kMaxMaxRoughness, "%.2f");
      changed |= ImGui::DragFloat("Intensity##ssr", &ssr.intensity, 0.01f, 0.0f, SsrSettings::kMaxIntensity, "%.2f");
      if (changed)
        engine.setSsrSettings(ssr);
    }
    int fogQuality = static_cast<int>(engine.volumetricFogQuality());
    if (ImGui::Combo("Volumetric fog", &fogQuality, "Off\0Low\0Medium\0High\0"))
      engine.setVolumetricFogQuality(static_cast<VolumetricFogQuality>(fogQuality));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How finely fog that the lights show in is drawn, in scenes that have it (Skybox > Volumetric fog)");
  }

  // Views for finding problems: they change what is drawn, not the game
  if (ImGui::CollapsingHeader("Debug views")) {
    toggleCheckbox("Wireframe", Toggle::Wireframe);
    ImGui::Checkbox("Show navigation", &m_showNavigation);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The walkable cells of the navigation map (nav.build) and the last path found");
    ImGui::Checkbox("Show agents", &m_showAgents);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Each NavAgent's next path corners, target (a cross) and velocity (an arrow), by state; and the\n"
                        "vision cone of what asked canSee lately: green when it saw the target, red when not");
    ImGui::Checkbox("Show hitboxes", &m_showHitboxes);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Each Hitbox's capsule (the selected one brighter); while a swing is sweeping, the volume the\n"
                        "blade covered since the last frame, in red; and the hurtboxes on characters' bones, in yellow");
    ImGui::Checkbox("Show audio occlusion", &m_showAudioOcclusion);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A line from the listener to each spatial sound within range (green clear, yellow to red\n"
                        "occluded), a dot at each wall hit, and every reverb zone's sphere");
    ImGui::Checkbox("Show spring bones", &m_showSpringBones);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Each SpringBones component's simulated bone chains (magenta) and sphere/capsule colliders (violet)");
    ImGui::Checkbox("Show ragdolls", &m_showRagdolls);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Each ragdoll's capsules: the selected model's bones in its pose (the selected bone brighter), and\n"
                        "the bodies of every model that is limp now");
    ImGui::Checkbox("Show streaming areas", &m_showStreaming);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The box of each area of the world being streamed (streaming.start), by state: grey unloaded, "
                        "yellow loading, green loaded, orange unloading");
    if (engine.ssao()) {
      bool debugView = engine.ssaoDebugView();
      if (ImGui::Checkbox("Show AO only##ssao", &debugView))
        engine.setSsaoDebugView(debugView);
    }
    if (engine.ssr()) {
      bool ssrDebug = engine.ssrDebugView();
      if (ImGui::Checkbox("Show SSR##ssr", &ssrDebug))
        engine.setSsrDebugView(ssrDebug);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Shows the screen-space reflection result alone (reflected color times confidence)");
    }
    {
      bool heatMap = engine.lightHeatMap();
      if (ImGui::Checkbox("Light heat map", &heatMap))
        engine.setLightHeatMap(heatMap);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Colors the scene by how many lights reach each pixel (blue: 1, red: 16 or more)");
    }
    {
      bool occlusionView = engine.occlusionDebugView();
      if (ImGui::Checkbox("Show occlusion buffer", &occlusionView))
        engine.setOcclusionDebugView(occlusionView);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The depth image the occlusion culling tests against, in the Game view's corner: brighter is "
                          "nearer, blue is where no occluder covers");
    }
    toggleCheckbox("Game UI debugger", Toggle::UIDebugger, "RmlUi's element inspector and log for the game UI");
  }

  if (ImGui::CollapsingHeader("Simulation")) {
    toggleCheckbox("Paused", Toggle::Paused, "Freezes particles and game logic; the camera keeps moving");
    float timeScale = timeSystem.getTimeScale();
    if (ImGui::SliderFloat("Time scale", &timeScale, 0.0f, 4.0f, "%.2fx"))
      timeSystem.setTimeScale(timeScale);
    if (ImGui::SmallButton("Reset to 1x"))
      timeSystem.setTimeScale(1.0f);
  }

  // The editor itself: the size of its panels and how they are laid out
  if (ImGui::CollapsingHeader("Interface", ImGuiTreeNodeFlags_DefaultOpen)) {
    int percent = static_cast<int>(std::lround(m_uiScale * 100.0f));
    if (ImGui::SliderInt("UI scale", &percent, static_cast<int>(kMinUiScale * 100.0f),
                         static_cast<int>(kMaxUiScale * 100.0f), "%d%%")) {
      m_uiScaleUser = static_cast<float>(percent) / 100.0f;
      ImGui::MarkIniSettingsDirty();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Size of the panels and text. Starts from the display's scale (%.0f%% here); kept between runs",
                        systemManager.getSystem<WindowSystem>().getAutoUiScale() * 100.0f);
    if (ImGui::SmallButton("Reset scale")) {
      m_uiScaleUser = 0.0f;
      ImGui::MarkIniSettingsDirty();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset layout"))
      m_resetLayout = true;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Puts every panel back where it starts");
    if (ImGui::Button("Maximize view"))
      toggleMaximized();
    ImGui::SameLine();
    ImGui::TextDisabled("[Shift+Space, Tab]");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Hides every panel and keeps the editor going: click to select, the gizmo, flying the camera");
    ImGui::Checkbox("Maximize on Play", &m_maximizeOnPlay);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The game view fills the window while the game plays, and the panels come back at Stop");
    if (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsItemEdited())
      ImGui::MarkIniSettingsDirty();
  }

  if (ImGui::CollapsingHeader("Collision layers")) {
    CollisionLayers &layers = engine.layers();
    ImGui::TextDisabled("Checked pairs collide. An entity picks its layer in its own panel.");
    std::string removed;
    if (ImGui::BeginTable("##layerMatrix", layers.count() + 1,
                          ImGuiTableFlags_ScrollX | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit |
                              ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupScrollFreeze(1, 0);
      ImGui::TableSetupColumn("");
      for (int j = 0; j < layers.count(); ++j)
        ImGui::TableSetupColumn(layers.name(j).c_str());
      ImGui::TableHeadersRow();
      for (int i = 0; i < layers.count(); ++i) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(i);
        ImGui::TextUnformatted(layers.name(i).c_str());
        if (i >= CollisionLayers::kBuiltInLayers) {
          ImGui::SameLine();
          if (ImGui::SmallButton("x") )
            removed = layers.name(i);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Remove this layer; what is on it goes back to \"default\"");
        }
        // The matrix is symmetric: one checkbox per pair, on and below the diagonal
        for (int j = 0; j <= i; ++j) {
          ImGui::TableSetColumnIndex(j + 1);
          ImGui::PushID(j);
          bool collide = layers.collide(i, j);
          if (ImGui::Checkbox("##pair", &collide))
            layers.setCollide(layers.name(i), layers.name(j), collide);
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (!removed.empty())
      layers.remove(removed);
    static char newLayer[32] = "";
    ImGui::SetNextItemWidth(140.0f);
    const bool enter = ImGui::InputText("##newLayer", newLayer, sizeof(newLayer), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Add layer") || enter) && newLayer[0] != '\0') {
      layers.add(newLayer);
      newLayer[0] = '\0';
    }
    // Lua projects keep their layers in project.json
    const std::string projectPath = EngineConfig::resolvePath("../project.json");
    if (std::filesystem::exists(projectPath)) {
      if (ImGui::Button("Save to project.json") && !layers.saveToProjectFile(projectPath))
        LOG_W("[Editor] Could not write the layers to %s", projectPath.c_str());
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Layers are not part of the scene: they load with the project");
    } else {
      ImGui::TextDisabled("Not saved: a C++ game sets its layers in code (engine.layers())");
    }
  }

  if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
    toggleCheckbox("Free camera", Toggle::FreeCamera,
                   "Fly the camera yourself in any mode, instead of the game or its CameraRig: hold the right mouse\n"
                   "button in the view and use W A S D, or lock the cursor. Off by default; a game drives its camera.\n"
                   "While frozen (editing or paused), the right button flies the camera without this.");
    if (engine.isFrozen())
      ImGui::TextDisabled("  Frozen: right-drag in the view to fly");
    else if (!state.isToggled(Toggle::FreeCamera))
      ImGui::TextDisabled("  The game drives the camera");
    else if (!state.isToggled(Toggle::CursorLock))
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  Right-drag in the view to fly (or lock: %s)",
                         toggleKeyName(Toggle::CursorLock) ? toggleKeyName(Toggle::CursorLock) : "Cursor lock");
    // Only a setting of the free camera: greyed out while it is off, so a ticked box does not read as flying being on
    ImGui::BeginDisabled(!state.isToggled(Toggle::FreeCamera));
    ImGui::Indent();
    toggleCheckbox("Up / down", Toggle::FreeCameraVertical,
                   "The free camera also moves up and down: Q / E (or Ctrl while right-dragging).\n"
                   "Off: it moves on the ground plane, at its height. Key: F4");
    ImGui::Unindent();
    ImGui::EndDisabled();
    toggleCheckbox("Cursor lock", Toggle::CursorLock, "Holds the mouse for looking around (with the free camera on or while editing)");

    Entity cameraEntity = cameraSystem.getActiveCamera();
    if (auto *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr) {
      ImGui::SliderFloat("FOV", &camera->fov, 20.0f, 120.0f, "%.0f deg");
      ImGui::SliderFloat("Move speed", &camera->moveSpeed, 0.5f, 50.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
      ImGui::SliderFloat("Sensitivity", &camera->mouseSensitivity, 0.1f, 5.0f, "%.2f");
    } else {
      ImGui::TextDisabled("No active camera");
    }
  }

  if (ImGui::CollapsingHeader("Audio")) {
    auto &audio = systemManager.getSystem<AudioSystem>();
    if (!audio.isAvailable()) {
      ImGui::TextDisabled("No audio device");
    } else {
      float master = audio.getMasterVolume();
      if (ImGui::SliderFloat("Master", &master, 0.0f, 1.0f, "%.2f"))
        audio.setMasterVolume(master);
      float effects = audio.getBusVolume(AudioSystem::Bus::Effects);
      if (ImGui::SliderFloat("Effects", &effects, 0.0f, 1.0f, "%.2f"))
        audio.setBusVolume(AudioSystem::Bus::Effects, effects);
      float music = audio.getBusVolume(AudioSystem::Bus::Music);
      if (ImGui::SliderFloat("Music", &music, 0.0f, 1.0f, "%.2f"))
        audio.setBusVolume(AudioSystem::Bus::Music, music);
      ImGui::Text("Voices: %zu", audio.getVoiceCount());
    }
  }

  if (ImGui::CollapsingHeader("Capture")) {
    if (ImGui::Button("Take screenshot"))
      engine.captureScreenshot(EngineConfig::resolvePath(EngineConfig::SCREENSHOT_PATH));
    ImGui::SameLine();
    ImGui::TextDisabled("[%s]", SDL_GetScancodeName(EngineConfig::SCREENSHOT_KEY));
    ImGui::TextDisabled("Saved to bin/%s", EngineConfig::SCREENSHOT_PATH);
  }

  ImGui::Separator();
  toggleCheckbox("Show debug UI", Toggle::ShowUI, "Hides these panels");

  ImGui::PopItemWidth();
  ImGui::End();
}

void EditorUISystem::render(Engine &engine, EntityManager &entityManager, SystemManager &systemManager,
                            ComponentManager &componentManager) {
  // The material previews the panels asked for last frame, drawn before the panels show them
  if (m_materialPreview)
    m_materialPreview->update(systemManager.getSystem<ResourceSystem>());
  // What the game destroyed (a script's destroyEntity, an area streamed out) leaves the selection, so no panel adds a
  // component to, or drags, an entity that is gone
  const bool selectionDead =
      (selectedEntity != -1 && !entityManager.isAlive(selectedEntity)) ||
      std::any_of(m_selection.begin(), m_selection.end(), [&](Entity entity) { return !entityManager.isAlive(entity); });
  if (selectionDead) {
    pruneSelection(entityManager);
    m_bodyGrab = {};
    m_resize.axis = -1;
    m_resizeHovered = false;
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
    engine.setQuitGuard([this, &engine]() { return askBeforeQuit(engine); });
  }
  const bool panels = m_renderUI && !m_panelsHidden;
  if (m_showStats)
    renderStatsOverlay(engine, systemManager);

  if (!m_renderUI) {
    engine.endCheckpoint(); // hiding the panels (F2) mid-edit ends the edit
    endTerrainStroke();
    return;
  }

  // Tab and Shift+Space maximize the game view (hide the panels) and bring them back (not while typing)
  const ImGuiIO &io = ImGui::GetIO();
  const bool quiet = !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !systemManager.getSystem<CameraSystem>().isNavigating();
  if (quiet && ((ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !io.KeyShift) ||
                (ImGui::IsKeyPressed(ImGuiKey_Space, false) && io.KeyShift)))
    toggleMaximized();
  followPlayMode(engine.isTesting());
  const bool playing = !engine.isFrozen() && !engine.time().isPaused();
  m_altPicking = playing && io.KeyAlt;
  m_viewForEditor = !playing || io.KeyAlt;

  handleSceneShortcuts(engine, systemManager);
  handleHistoryShortcuts(engine, systemManager);
  handleEditShortcuts(engine, systemManager, componentManager);
  m_explorerFocused = false; // set again as it is drawn, below
  beginEditTracking(engine);
  if (panels)
    renderSettingsPanel(engine, entityManager, systemManager, componentManager);
  if (m_showNavigation) {
    drawNavigation(engine, systemManager, componentManager);
    drawNavLinks(engine, systemManager, componentManager, -1);
  } else if (selectedEntity != -1 && componentManager.has<NavLink>(selectedEntity)) {
    drawNavLinks(engine, systemManager, componentManager, selectedEntity);
  }
  if (m_showAgents)
    drawAgents(engine, systemManager, componentManager);
  if (m_showStreaming)
    drawStreaming(engine, systemManager, componentManager);
  if (m_showHitboxes)
    drawHitboxes(systemManager, componentManager);
  if (m_showAudioOcclusion) {
    drawAudioOcclusion(systemManager, componentManager);
    drawReverbZones(systemManager, componentManager, -1);
  } else if (selectedEntity != -1 && componentManager.has<ReverbZone>(selectedEntity)) {
    drawReverbZones(systemManager, componentManager, selectedEntity);
  }
  if (m_showSpringBones)
    drawSpringBones(systemManager, componentManager);
  if (m_showRagdolls)
    drawRagdolls(systemManager, componentManager);
  if (engine.occlusionDebugView())
    drawOcclusionBuffer(systemManager);
  if (panels)
    renderSceneExplorer(engine, systemManager, componentManager);
  if (panels)
    renderAssetPanel(engine, systemManager, componentManager);
  if (panels && m_showProfiler)
    renderProfilerPanel(engine);
  else
    m_profilerWasOpen = false;
  updateAutoBounds(engine);
  if (panels && m_showTerrain)
    renderTerrainWindow(engine, componentManager);
  if (panels && m_showAnimator) {
    // The Animator reads a JSON file that may have been edited by hand: a value of a type it does not expect throws.
    // The window is then closed (its document dropped) and the stack ImGui keeps rewound, the editor going on
    ImGuiErrorRecoveryState recovery;
    ImGui::ErrorRecoveryStoreState(&recovery);
    try {
      renderAnimatorWindow(engine, systemManager, componentManager);
    } catch (const std::exception &error) {
      ImGuiIO &imguiIo = ImGui::GetIO();
      const bool asserts = imguiIo.ConfigErrorRecoveryEnableAssert;
      imguiIo.ConfigErrorRecoveryEnableAssert = false;
      ImGui::ErrorRecoveryTryToRecoverState(&recovery);
      imguiIo.ConfigErrorRecoveryEnableAssert = asserts;
      LOG_E("[Editor] The Animator could not show %s: %s", m_animator.file().c_str(), error.what());
      m_animatorError = "could not show " + m_animator.file() + ": " + error.what();
      m_animator.close();
      m_animatorKeys = false;
    }
  } else
    m_animatorKeys = false;
  if (panels && (m_showShaderGraph || m_shaderGraph.ask != ShaderGraphView::Ask::None))
    renderShaderGraphWindow(engine, systemManager, componentManager);
  else
    m_shaderGraphKeys = false;
  renderPlayToolbar(engine, systemManager);
  m_gizmoShown = false;
  updateBodyGrab(engine);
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
  } else if (m_terrainActive) {
    m_resizeHovered = false; // the brush's turn: a gizmo would be in its way
  } else if (selectedEntity != -1) {
    drawSelectionBoxes(systemManager, componentManager);
    renderGizmo(systemManager, componentManager);
  } else if (m_selectedSceneId != -1) {
    renderSceneGizmo(engine, systemManager, componentManager); // the selected scene: moves its roots
  }
  // The models of the Far Model whose count the Properties panel has under the mouse this frame
  for (Entity part : m_farModelHighlight)
    if (engine.isAlive(part) && componentManager.has<Transform>(part))
      drawBox(systemManager, componentManager, part, IM_COL32(90, 210, 255, 200), 1.2f);
  m_farModelHighlight.clear();
  renderViewportHint(systemManager);
  handleAssetDrop(engine, systemManager, componentManager);
  handleDroppedFiles(engine, systemManager, componentManager);
  renderSceneLoadDialog(engine);
  renderQuitDialog(engine);
  renderOpenSceneDialog(engine);
  renderOpenAreaPrompt(engine);
  renderSaveAsDialog(engine);
  renderNameDialog(engine);
  renderSaveMaterialDialog(engine);
  renderSavePrefabDialog(engine);
  renderTextureSetPicker(engine);
  if (!m_areaToDelete.empty()) {
    deleteArea(engine, m_areaToDelete);
    m_areaToDelete.clear();
  }
  updateTerrainBrush(engine, systemManager, componentManager);
  updateScatterBrush(engine, systemManager, componentManager); // with Paint on, the view's clicks are the brush's
  handleClickSelection(engine, systemManager, componentManager);
  endEditTracking(engine);
  commitAssetEdit(engine);
  syncAnimatorGraph(engine);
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

void EditorUISystem::handleEditShortcuts(Engine &engine, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  const ImGuiIO &io = ImGui::GetIO();
  if (m_deleteRequested) {
    m_deleteRequested = false;
    deleteSelected(engine, systemManager, componentManager);
  }
  if (io.WantTextInput || io.KeyAlt || systemManager.getSystem<CameraSystem>().isNavigating())
    return;
  if (m_animatorKeys || m_shaderGraphKeys)
    return; // the Animator and Shader Graph canvases take Delete (and Ctrl+C/V/D) for their own selection
  if (io.KeyCtrl && !io.KeyShift) {
    if (ImGui::IsKeyPressed(ImGuiKey_D, false))
      duplicateSelected(engine, systemManager, componentManager);
    else if (ImGui::IsKeyPressed(ImGuiKey_C, false))
      copySelected(systemManager, componentManager);
    else if (ImGui::IsKeyPressed(ImGuiKey_V, false))
      pasteClipboard(engine, systemManager, componentManager);
  } else if (!io.KeyCtrl && !io.KeyShift) {
    // A scene or an area, selected in the Scene Explorer
    const EntityManager &entities = engine.getEntityManager();
    const EntityManager::Scene *active = entities.findScene(entities.activeScene());
    const bool areaSelected = active && m_selectedSceneArea >= 0 &&
                              m_selectedSceneArea < static_cast<int>(active->world.areas.size());
    const EntityManager::Scene *scene = m_selectedSceneId != -1 ? entities.findScene(m_selectedSceneId) : nullptr;
    const std::string selectedFile = areaSelected ? active->world.areas[m_selectedSceneArea].scene
                                     : scene      ? scene->path
                                                  : std::string();
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
      if (areaSelected && m_selection.empty()) {
        if (m_explorerFocused && !popup)
          m_areaToDelete = selectedFile;
      } else {
        deleteSelected(engine, systemManager, componentManager);
      }
    } else if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
               m_explorerFocused && m_selection.empty() && !selectedFile.empty() && !engine.isTesting() && !popup)
      openRenameScene(selectedFile);
    else if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
             m_explorerFocused && m_renamingEntity == -1 && selectedEntity != -1 && !engine.isTesting() &&
             !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
      beginRename(componentManager, selectedEntity);
    else if (ImGui::IsKeyPressed(ImGuiKey_F, false) && selectedEntity != -1)
      focusEntity(engine, systemManager, componentManager, selectedEntity);
  }
}

void EditorUISystem::beginRename(ComponentManager &componentManager, Entity entity) {
  m_renamingEntity = entity;
  m_renameFocus = true;
  const Name *name = componentManager.tryGet<Name>(entity);
  const std::string current = name ? name->name : "";
  std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", current.c_str());
}

void EditorUISystem::focusEntity(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                 Entity entity) {
  if (!engine.isFrozen()) // while the game runs, the camera is the game's
    return;
  Camera *cam = engine.getActiveCamera();
  if (!cam || entity == -1 || !engine.getEntityManager().isAlive(entity))
    return;
  glm::vec3 target(0.0f);
  float radius = 1.5f;
  if (const Transform *t = componentManager.tryGet<Transform>(entity)) {
    glm::vec3 bmin(0.0f), bmax(0.0f);
    if (hierarchyBounds(systemManager, componentManager, entity, bmin, bmax, true)) {
      const glm::mat4 m = systemManager.getSystem<TransformSystem>().calculateModelMatrix(*t);
      target = glm::vec3(m * glm::vec4((bmin + bmax) * 0.5f, 1.0f));
      const glm::vec3 halfExtents = (bmax - bmin) * 0.5f * glm::abs(t->scale);
      radius = std::max(glm::length(halfExtents), 0.5f);
    } else {
      target = t->position;
    }
  } else if (const Camera *otherCam = componentManager.tryGet<Camera>(entity)) {
    target = otherCam->position;
  } else {
    return;
  }
  const float dist = std::clamp(radius * 2.8f, 3.0f, 60.0f);
  glm::vec3 dir = glm::length(cam->front) > 1e-4f ? glm::normalize(cam->front) : glm::normalize(glm::vec3(0.4f, -0.35f, -0.85f));
  systemManager.getSystem<CameraSystem>().editorTookCamera(); // or a CameraRig would put it back
  cam->lookAt(target - dir * dist, target);
}

bool EditorUISystem::isSelected(Entity entity) const {
  return std::find(m_selection.begin(), m_selection.end(), entity) != m_selection.end();
}

void EditorUISystem::setSelection(std::vector<Entity> entities) {
  m_selectedSceneArea = -1;
  m_environmentSelected = false;
  m_selectedSceneId = -1; // an entity (or none) takes the selection from the scene; a click on an entity takes the gizmo back from the selected streaming area
  m_selection.clear();
  for (Entity entity : entities)
    if (entity != -1 && !isSelected(entity))
      m_selection.push_back(entity);
  const Entity previous = selectedEntity;
  selectedEntity = m_selection.empty() ? -1 : m_selection.back();
  if (selectedEntity != previous) {
    m_navLinkEdit = false;
    m_jointEdit = false; // the joint handles are for the entity they were turned on for, not the next one with a Joint
    // A face being resized belongs to the entity that was selected: let go, or the edit's undo step never closes
    m_resize.axis = -1;
    m_resizeHovered = false;
  }
}

void EditorUISystem::selectOnly(Entity entity) {
  setSelection(entity == -1 ? std::vector<Entity>{} : std::vector<Entity>{entity});
  m_selectionAnchor = entity;
}

void EditorUISystem::toggleSelected(Entity entity) {
  std::vector<Entity> entities = m_selection;
  auto it = std::find(entities.begin(), entities.end(), entity);
  if (it != entities.end())
    entities.erase(it);
  else
    entities.push_back(entity); // the one just added is the primary
  setSelection(std::move(entities));
  m_selectionAnchor = entity;
}

// Pasted and duplicated entities are scene entities (saved), even when the editor opened over a running game
std::vector<Entity> EditorUISystem::pasteIntoScene(Engine &engine, SceneSerializer &serializer, const std::string &text) {
  EntityManager &entities = engine.getEntityManager();
  const bool wasRuntime = entities.creatingRuntime();
  entities.setCreatingRuntime(false);
  std::vector<Entity> created = serializer.pasteFromJson(text);
  entities.setCreatingRuntime(wasRuntime);
  return created;
}

void EditorUISystem::pruneSelection(const EntityManager &entityManager) {
  m_selection.erase(std::remove_if(m_selection.begin(), m_selection.end(),
                                   [&](Entity entity) { return !entityManager.isAlive(entity); }),
                    m_selection.end());
  selectedEntity = m_selection.empty() ? -1 : m_selection.back();
  if (m_selectionAnchor != -1 && !entityManager.isAlive(m_selectionAnchor))
    m_selectionAnchor = -1;
  // Other remembered entities: a rename left open on a row that is gone would block the Explorer's shortcuts
  if (m_renamingEntity != -1 && !entityManager.isAlive(m_renamingEntity))
    m_renamingEntity = -1;
  if (m_overrideRoot != -1 && !entityManager.isAlive(m_overrideRoot))
    m_overrideRoot = -1;
}

std::vector<Entity> EditorUISystem::selectionRoots(ComponentManager &componentManager) const {
  std::vector<Entity> roots;
  for (Entity entity : m_selection) {
    bool covered = false;
    Entity at = entity;
    for (int guard = 0; guard < 256 && !covered; ++guard) {
      const Parent *parent = componentManager.tryGet<Parent>(at);
      if (!parent)
        break;
      at = parent->entity;
      covered = isSelected(at);
    }
    if (!covered)
      roots.push_back(entity);
  }
  return roots;
}

void EditorUISystem::clickInList(Entity entity, const std::vector<Entity> &order, bool toggleOff) {
  const ImGuiIO &io = ImGui::GetIO();
  if (io.KeyCtrl) {
    toggleSelected(entity);
    return;
  }
  if (io.KeyShift && m_selectionAnchor != -1) {
    const auto from = std::find(order.begin(), order.end(), m_selectionAnchor);
    const auto to = std::find(order.begin(), order.end(), entity);
    if (from != order.end() && to != order.end()) {
      std::vector<Entity> range = from <= to ? std::vector<Entity>(from, to + 1)
                                             : std::vector<Entity>(std::make_reverse_iterator(from + 1),
                                                                   std::make_reverse_iterator(to));
      // the one clicked is the primary, the last
      range.erase(std::remove(range.begin(), range.end(), entity), range.end());
      range.push_back(entity);
      setSelection(std::move(range)); // the anchor stays, so the range can be changed
      return;
    }
  }
  if (toggleOff && m_selection.size() == 1 && m_selection.front() == entity)
    selectOnly(-1);
  else
    selectOnly(entity);
}

// The scene is not edited while testing: the snapshot taken at Play brings it back on Stop, and no undo step is kept
void EditorUISystem::duplicateSelected(Engine &engine, SystemManager &systemManager,
                                       ComponentManager &componentManager) {
  if (engine.isTesting())
    return;
  const std::vector<Entity> roots = selectionRoots(componentManager);
  if (roots.empty())
    return;
  auto &serializer = systemManager.getSystem<SceneSerializer>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const std::string text = serializer.copyToJson(roots);
  if (text.empty())
    return;
  std::vector<Entity> parents;
  for (Entity root : roots)
    parents.push_back(transformSystem.getParent(componentManager, root));
  std::vector<int> scenes;
  for (Entity root : roots)
    scenes.push_back(engine.getEntityManager().sceneOf(root));
  engine.beginCheckpoint();
  const std::vector<Entity> created = pasteIntoScene(engine, serializer, text);
  // The copies of the roots are the created entities with no parent, in the order of the roots
  std::vector<Entity> copies;
  for (Entity entity : created)
    if (!componentManager.has<Parent>(entity))
      copies.push_back(entity);
  EntityManager &entities = engine.getEntityManager();
  for (size_t i = 0; i < copies.size() && i < roots.size(); ++i) {
    // A copy lives where its original does: a Game prop stays in the Game, an area's in the area (a copy of a running
    // entity, which has no scene, goes to the active one)
    entities.setSceneOf(copies[i], scenes[i]);
    for (Entity descendant : transformSystem.getDescendants(componentManager, copies[i]))
      entities.setSceneOf(descendant, scenes[i]);
    if (parents[i] != -1)
      transformSystem.setParent(componentManager, copies[i], parents[i]);
    if (Name *name = componentManager.tryGet<Name>(copies[i]))
      name->name += " (1)";
  }
  if (!copies.empty()) {
    setSelection(copies);
    m_scrollToSelection = true;
  }
  engine.endCheckpoint();
}

void EditorUISystem::copySelected(SystemManager &systemManager, ComponentManager &componentManager) {
  const std::vector<Entity> roots = selectionRoots(componentManager);
  if (roots.empty())
    return;
  const std::string text = systemManager.getSystem<SceneSerializer>().copyToJson(roots);
  if (!text.empty() && !SDL_SetClipboardText(text.c_str()))
    LOG_W("[Editor] Could not copy to the clipboard: %s", SDL_GetError());
}

void EditorUISystem::pasteClipboard(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (engine.isTesting() || !SDL_HasClipboardText())
    return;
  char *clipboard = SDL_GetClipboardText();
  if (!clipboard)
    return;
  const std::string text = clipboard;
  SDL_free(clipboard);
  // Anything else on the clipboard is not for the editor
  if (text.find("modular-engine-scene") == std::string::npos)
    return;
  engine.beginCheckpoint();
  const std::vector<Entity> created = pasteIntoScene(engine, systemManager.getSystem<SceneSerializer>(), text);
  if (created.empty()) {
    LOG_W("[Editor] The clipboard does not hold entities to paste");
  } else {
    std::vector<Entity> pasted;
    for (Entity entity : created)
      if (!componentManager.has<Parent>(entity))
        pasted.push_back(entity);
    setSelection(pasted);
    m_scrollToSelection = true;
  }
  engine.endCheckpoint();
}

void EditorUISystem::deleteSelected(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (m_selection.empty() || engine.isTesting())
    return;
  const std::vector<Entity> roots = selectionRoots(componentManager); // their descendants go with them
  engine.beginCheckpoint();
  for (Entity root : roots)
    systemManager.getSystem<SceneSystem>().destroyEntity(root);
  selectOnly(-1);
  engine.endCheckpoint();
}

void EditorUISystem::entityContextMenu(Engine &engine, SystemManager &systemManager,
                                       ComponentManager &componentManager, Entity entity) {
  if (!ImGui::BeginPopupContextItem())
    return;
  if (!isSelected(entity)) // right-clicking one of several keeps them all
    selectOnly(entity);
  const bool testing = engine.isTesting();
  if (ImGui::BeginMenu("Add Child", !testing)) {
    renderCreateEntityMenuItems(engine, systemManager, componentManager, entity);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem("Create Far Model for This Group", nullptr, false,
                      !testing && farModelGroupAllowed(engine, entity) &&
                          !systemManager.getSystem<TransformSystem>().getChildren(componentManager, entity).empty()))
    createFarModel(engine, systemManager, entity, std::string());
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("A Far Model inside this entity, standing for the models under it\n"
                      "(needs children; not in a Far Model or an entity the running game made)");
  if (ImGui::MenuItem("Focus", "F", false, engine.isFrozen()))
    focusEntity(engine, systemManager, componentManager, entity);
  if (ImGui::MenuItem("Rename", "Enter", false, !testing))
    beginRename(componentManager, entity);
  if (ImGui::MenuItem("Save as Prefab...", nullptr, false, !testing))
    openSavePrefab(engine, entity);
  ImGui::Separator();
  if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !testing))
    duplicateSelected(engine, systemManager, componentManager);
  if (ImGui::MenuItem("Copy", "Ctrl+C"))
    copySelected(systemManager, componentManager);
  if (ImGui::MenuItem("Paste", "Ctrl+V", false, !testing))
    pasteClipboard(engine, systemManager, componentManager);
  ImGui::Separator();
  if (ImGui::MenuItem("Delete", "Del", false, !testing))
    m_deleteRequested = true;
  ImGui::EndPopup();
}

// An edit is whatever happens between a click on the editor (a panel, the gizmo or a resize handle) and the moment
// the mouse is up and no widget is active. The scene is copied when the click lands, before the widget acts on it
// (a slider moves on the very click), and the copy is kept as an undo step only if the scene differs when the edit
// ends. A click on empty space (selecting) starts nothing.
void EditorUISystem::beginEditTracking(Engine &engine) {
  const ImGuiIO &io = ImGui::GetIO();
  const bool onEditor = mouseOnPanels() || (m_gizmoShown && ImGuizmo::IsOver()) || m_resizeHovered;
  if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || !onEditor)
    return;
  // A click while an edit is still open (a text field keeps it open until something else is clicked) closes it first,
  // so what the click does is a step of its own
  engine.endCheckpoint();
  engine.beginCheckpoint();
}

void EditorUISystem::endEditTracking(Engine &engine) {
  const bool busy = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsAnyItemActive() || ImGuizmo::IsUsing();
  if (busy || m_resize.axis >= 0)
    return;
  engine.endCheckpoint();
}

void EditorUISystem::handleClickSelection(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  const ImGuiIO &io = ImGui::GetIO();
  if (!m_viewForEditor) { // the game is playing: its clicks are its own
    m_marquee.active = false;
    return;
  }
  if (m_scatterActive || m_terrainActive) { // a brush has the view's clicks
    m_marquee.active = false;
    return;
  }
  updateMarquee(engine, systemManager, componentManager);
  if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) || mouseOnPanels() ||
      systemManager.getSystem<StateSystem>().isToggled(Toggle::CursorLock))
    return;
  if (m_gizmoShown && (ImGuizmo::IsOver() || ImGuizmo::IsUsing()))
    return; // the click grabs the gizmo
  if (m_resizeHovered || m_resize.axis >= 0)
    return; // the click grabs a resize handle
  if (const Rml::Context *gameUI = engine.getUIContext(); gameUI && gameUI->IsMouseInteracting())
    return; // a button of the game's UI (a pause menu over the scene) is not a pick of what is behind it
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);
  auto hit = engine.pickModel(viewMouse());
  if (hit) {
    // A decal is where its picture is: a click on the surface inside its box picks it (the smallest, of several)
    float smallest = std::numeric_limits<float>::max();
    componentManager.forEachComponent<Decal>([&](Entity entity, Decal &decal) {
      const Transform *transform = componentManager.tryGet<Transform>(entity);
      if (!transform || componentManager.has<Hidden>(entity))
        return;
      const glm::mat4 box = TransformSystem::calculateModelMatrix(*transform) *
                            glm::scale(glm::mat4(1.0f), glm::vec3(decal.size.x, decal.depth, decal.size.y));
      const float volume = std::abs(glm::determinant(glm::mat3(box)));
      if (!(volume > 1e-12f) || volume >= smallest)
        return;
      const glm::vec3 inside = glm::vec3(glm::inverse(box) * glm::vec4(hit->point, 1.0f));
      if (glm::all(glm::lessThanEqual(glm::abs(inside), glm::vec3(0.5f)))) {
        smallest = volume;
        hit->entity = entity;
      }
    });
    m_marquee.active = false;
    // As in Unity: the first click picks the whole object (the root of the hierarchy of the model hit, e.g. the
    // character and not its mesh); a click on an object already selected goes one level down, towards the model hit.
    // The step down happens when the button is up without a drag, so a press on a selected object still drags it.
    // With Move, a press on a model may be the start of a drag by its body (see updateBodyGrab). Pressing
    // one of several selected models keeps the selection until the button is up without a drag, so the drag moves all.
    const ClickPick pick = clickPick(engine, hit->entity);
    const bool grabbing = m_gizmoOperation == GizmoOperation::Move;
    Entity collapseTo = -1;
    if (io.KeyCtrl)
      toggleSelected(pick.selected != -1 ? pick.next : pick.root); // Ctrl/Cmd adds or removes
    else if (pick.selected != -1) {
      if (grabbing)
        collapseTo = pick.next;
      else
        selectOnly(pick.next);
    } else
      selectOnly(pick.root);
    const Entity target = isSelected(pick.next) ? pick.next : pick.selected != -1 ? pick.selected : pick.root;
    m_scrollToSelection = isSelected(target);
    if (grabbing && isSelected(target))
      m_bodyGrab = {true, false, false, collapseTo, mouse, hit->point, glm::vec3(0.0f)};
  } else {
    // Empty space: clears (unless adding), and may start a box
    if (!io.KeyCtrl)
      selectOnly(-1);
    m_marquee = {true, false, mouse};
  }
}

// What a click on a model picks: the root of its hierarchy, and, when the model or one of its parents is selected
// already, the deepest selected one and the next level under it towards the model (the model itself at the bottom)
EditorUISystem::ClickPick EditorUISystem::clickPick(Engine &engine, Entity hit) const {
  std::vector<Entity> path{hit}; // the model, then its parents up to the root
  for (Entity up = engine.getParent(hit); up != -1 && path.size() < 256; up = engine.getParent(up))
    path.push_back(up);
  ClickPick pick;
  pick.root = path.back();
  pick.next = pick.root;
  for (size_t i = 0; i < path.size(); ++i)
    if (isSelected(path[i])) {
      pick.selected = path[i];
      pick.next = i > 0 ? path[i - 1] : path[i];
      break;
    }
  return pick;
}

// Dragging by the body (Move): a press on a model followed by a drag of a few pixels grabs the model at the spot
// pressed and moves it like the gizmo's center does (alignToSurface), the grabbed spot under the cursor. Without the
// drag it is the plain click it was (the press already selected). One undo step for the drag.
void EditorUISystem::updateBodyGrab(Engine &engine) {
  if (!m_bodyGrab.pending)
    return;
  const ImGuiIO &io = ImGui::GetIO();
  const bool allowed = m_viewForEditor && m_gizmoOperation == GizmoOperation::Move;
  if (!allowed || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (allowed && !m_bodyGrab.active && m_bodyGrab.collapseTo != -1 && engine.isAlive(m_bodyGrab.collapseTo))
      selectOnly(m_bodyGrab.collapseTo);
    m_bodyGrab = {};
    return;
  }
  if (!m_bodyGrab.active && glm::distance(glm::vec2(io.MousePos.x, io.MousePos.y), m_bodyGrab.start) > 6.0f) {
    m_bodyGrab.active = m_bodyGrab.fresh = true;
    m_bodyGrab.collapseTo = -1;
    engine.endCheckpoint(); // the scene as it is before the drag is the undo step's start
    engine.beginCheckpoint();
  }
}

// A drag that began on empty space draws a box and, when released, selects the models whose center is inside it
void EditorUISystem::updateMarquee(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  if (!m_marquee.active)
    return;
  const ImGuiIO &io = ImGui::GetIO();
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);
  const glm::vec2 low = glm::min(m_marquee.start, mouse), high = glm::max(m_marquee.start, mouse);
  if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (!m_marquee.dragging && glm::distance(mouse, m_marquee.start) > 6.0f)
      m_marquee.dragging = true;
    if (m_marquee.dragging) {
      ImDrawList *drawList = ImGui::GetForegroundDrawList();
      drawList->AddRectFilled(ImVec2(low.x, low.y), ImVec2(high.x, high.y), IM_COL32(255, 200, 60, 40));
      drawList->AddRect(ImVec2(low.x, low.y), ImVec2(high.x, high.y), IM_COL32(255, 200, 60, 200));
    }
    return;
  }
  const bool dragged = m_marquee.dragging;
  m_marquee.active = m_marquee.dragging = false;
  if (!dragged)
    return;

  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera || m_viewRect.z <= 0.0f || m_viewRect.w <= 0.0f)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  std::vector<Entity> inside;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || componentManager.has<Hidden>(entity))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const glm::vec3 center = (mesh.getBoundsMin() + mesh.getBoundsMax()) * 0.5f;
    const glm::vec4 clip = toClip * transformSystem.calculateModelMatrix(*transform) * glm::vec4(center, 1.0f);
    if (clip.w <= 0.01f)
      return; // behind the camera
    const ImVec2 point = fromClip(clip);
    const glm::vec2 screen(point.x, point.y);
    if (screen.x >= low.x && screen.x <= high.x && screen.y >= low.y && screen.y <= high.y)
      inside.push_back(entity);
  });
  std::sort(inside.begin(), inside.end());
  if (io.KeyCtrl)
    for (Entity entity : m_selection)
      if (std::find(inside.begin(), inside.end(), entity) == inside.end())
        inside.insert(inside.begin(), entity); // what was selected stays
  setSelection(inside);
  m_selectionAnchor = selectedEntity;
}

void EditorUISystem::setSelectedLightModes(ComponentManager &componentManager, LightMode mode) {
  for (Entity entity : m_selection)
    if (Light *light = componentManager.tryGet<Light>(entity))
      light->mode = mode;
}

void EditorUISystem::drawSelectionBoxes(SystemManager &systemManager, ComponentManager &componentManager) {
  for (Entity entity : m_selection) {
    const bool primary = entity == selectedEntity;
    drawBox(systemManager, componentManager, entity, primary ? IM_COL32(255, 200, 60, 230) : IM_COL32(255, 140, 40, 170),
            primary ? 1.8f : 1.2f);
    drawProbeBox(systemManager, componentManager, entity);
    drawDecalBox(systemManager, componentManager, entity);
    drawLightProbeGizmo(systemManager, componentManager, entity);
    drawJointGizmo(systemManager, componentManager, entity);
    drawLightGizmo(systemManager, componentManager, entity);
  }
}

void EditorUISystem::drawLightGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *light = componentManager.tryGet<Light>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!light || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &from, const glm::vec3 &to, unsigned color, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from, 1.0f), b = toClip * glm::vec4(to, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), color, thickness);
  };
  const unsigned color = IM_COL32(255, 235, 90, 240);
  const glm::vec3 origin = LightSystem::worldPosition(*light, transform);
  const glm::vec4 clip = toClip * glm::vec4(origin, 1.0f);
  if (clip.w > 0.01f)
    drawList->AddCircleFilled(fromClip(clip), 5.0f, color);
  if (light->type == LightType::Point)
    return;
  glm::vec3 direction = LightSystem::worldDirection(*light, transform);
  if (glm::length(direction) < 1e-6f)
    return;
  direction = glm::normalize(direction);
  const float length = light->type == LightType::Spot ? std::clamp(light->range * 0.25f, 1.5f, 6.0f) : 3.0f;
  const glm::vec3 tip = origin + direction * length;
  line(origin, tip, color, 2.0f);
  // The arrow head
  const glm::vec3 helper = std::abs(direction.y) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
  const glm::vec3 side = glm::normalize(glm::cross(direction, helper));
  const glm::vec3 up = glm::cross(side, direction);
  for (const glm::vec3 &offset : {side, -side, up, -up})
    line(tip, tip - direction * 0.3f + offset * 0.12f, color, 2.0f);
  if (light->type == LightType::Spot) {
    // The cone where the light ends (outerCutOff is its cosine)
    const float outerCos = std::clamp(light->outerCutOff, 0.05f, 0.9999f);
    const float radius = length * std::sqrt(1.0f - outerCos * outerCos) / outerCos;
    glm::vec3 previous = tip + side * radius;
    for (int i = 1; i <= 24; ++i) {
      const float angle = glm::two_pi<float>() * static_cast<float>(i) / 24.0f;
      const glm::vec3 point = tip + (side * std::cos(angle) + up * std::sin(angle)) * radius;
      line(previous, point, IM_COL32(255, 235, 90, 150), 1.2f);
      previous = point;
    }
    for (const glm::vec3 &offset : {side, -side, up, -up})
      line(origin, tip + offset * radius, IM_COL32(255, 235, 90, 150), 1.2f);
  }
}

// A selected cubemap's influence box (the world-aligned one the lit shader uses) in cyan, and inside it the
// box where the probe is at full strength (the blend distance in from each face) in a dimmer one
void EditorUISystem::drawProbeBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *probe = componentManager.tryGet<Cubemap>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!probe || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawWire = [&](const glm::vec3 &half, unsigned color, float thickness) {
    glm::vec4 corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] = toClip * glm::vec4(transform->position + glm::vec3(i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y,
                                                                      i & 4 ? half.z : -half.z),
                                      1.0f);
    for (int a = 0; a < 8; ++a)
      for (int bit = 1; bit < 8; bit <<= 1) {
        const int b = a | bit;
        if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f)
          continue;
        drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), color, thickness);
      }
  };
  const glm::vec3 half = glm::max(probe->size, glm::vec3(0.0f)) * 0.5f;
  drawWire(half, IM_COL32(80, 220, 255, 230), 1.6f);
  const glm::vec3 inner = glm::max(half - glm::vec3(std::max(probe->blendDistance, 0.0f)), glm::vec3(0.0f));
  if (probe->blendDistance > 0.0f && inner != half)
    drawWire(inner, IM_COL32(80, 220, 255, 110), 1.0f);
}

// A selected decal's box, and an arrow the way it goes
void EditorUISystem::drawDecalBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *decal = componentManager.tryGet<Decal>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!decal || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera) *
                           TransformSystem::calculateModelMatrix(*transform);
  const glm::vec3 half = glm::vec3(decal->size.x, decal->depth, decal->size.y) * 0.5f;
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const auto line = [&](const glm::vec3 &from, const glm::vec3 &to, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from * half, 1.0f), b = toClip * glm::vec4(to * half, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), IM_COL32(255, 120, 200, 230), thickness);
  };
  for (int a = 0; a < 8; ++a)
    for (int axis = 0; axis < 3; ++axis)
      if (!(a & (1 << axis))) {
        glm::vec3 from(a & 1 ? 1.0f : -1.0f, a & 2 ? 1.0f : -1.0f, a & 4 ? 1.0f : -1.0f), to = from;
        to[axis] = 1.0f;
        line(from, to, 1.4f);
      }
  const glm::vec3 tip(0.0f, -1.0f, 0.0f);
  line(glm::vec3(0.0f, 1.0f, 0.0f), tip, 2.0f);
  for (const glm::vec3 &offset : {glm::vec3(0.15f, 0.3f, 0.0f), glm::vec3(-0.15f, 0.3f, 0.0f)})
    line(tip, tip + offset, 2.0f);
}

// The Decal section of the Properties panel
void EditorUISystem::drawDecal(Engine &engine, Decal &decal) {
  const auto tip = [](const char *text) {
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", text);
  };
  const auto image = [&](const char *label, std::string &path) {
    char text[512];
    std::strncpy(text, path.c_str(), sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() * 1.5f);
    ImGui::InputText((std::string("##decal") + label).c_str(), text, sizeof(text));
    if (ImGui::IsItemDeactivatedAfterEdit())
      path = text;
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
        path = static_cast<const char *>(payload->Data);
      ImGui::EndDragDropTarget();
    }
    char picked[512] = "";
    pickFileButton((std::string("decal_") + label).c_str(), picked, sizeof(picked), m_window);
    if (picked[0]) {
      engine.endCheckpoint();
      engine.beginCheckpoint();
      path = EngineConfig::relativePath(picked);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
  };
  ImGui::TextDisabled("Paints the ground and the models\ninside its box, down its Y");
  image("Texture", decal.texture);
  image("Normal map", decal.normalMap);
  ImGui::ColorEdit3("Color##decal", &decal.color.x);
  ImGui::SliderFloat("Opacity##decal", &decal.opacity, 0.0f, 1.0f, "%.2f");
  ImGui::DragFloat2("Size##decal", &decal.size.x, 0.02f, 0.01f, 100.0f, "%.2f");
  ImGui::DragFloat("Depth##decal", &decal.depth, 0.02f, 0.01f, 100.0f, "%.2f");
  tip("How tall its box is: surfaces inside it are painted");
  ImGui::SliderFloat("Max angle##decal", &decal.maxAngle, 0.0f, 89.0f, "%.0f");
  tip("How much a surface can be turned away (degrees) and still be painted");
  int blend = static_cast<int>(decal.blend);
  if (ImGui::Combo("Blend##decal", &blend, "Lit\0Multiply\0"))
    decal.blend = static_cast<DecalBlend>(blend);
  tip("Lit covers the surface. Multiply darkens it and keeps its look: stains, soot, blood");
  if (decal.blend == DecalBlend::Lit) {
    ImGui::SliderFloat("Roughness##decal", &decal.roughness, 0.05f, 1.0f, "%.2f");
    ImGui::SliderFloat("Metallic##decal", &decal.metallic, 0.0f, 1.0f, "%.2f");
  }
}

// The Cubemap section of the Properties panel
void EditorUISystem::drawCubemap(Engine &engine, Entity entity, Cubemap &probe) {
  const bool testing = engine.isTesting();
  ImGui::DragFloat3("Size##probe", &probe.size.x, 0.1f, 0.1f, 1000.0f, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The influence box, centered on the entity and aligned to the world axes. Things inside it are lit\n"
                      "by this probe instead of the sky: make it reach a little past the walls of the room.");
  ImGui::DragFloat("Blend distance##probe", &probe.blendDistance, 0.05f, 0.0f, 100.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far in from the box's faces the probe fades from nothing to full strength (into the sky or\n"
                      "the next probe)");
  ImGui::DragFloat("Intensity##probe", &probe.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  ImGui::Checkbox("Box projection##probe", &probe.boxProjection);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Reflections are corrected for the box, so a wall appears where it is. Right for a room that\n"
                      "fills its box; off for open spaces.");
  int choice = probe.resolution <= 64 ? 0 : (probe.resolution >= 256 ? 2 : 1);
  if (ImGui::Combo("Resolution##probe", &choice, "64\0" "128\0" "256\0"))
    probe.resolution = 64 << choice;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Size of a face of the capture; the stored reflections are 128 across whatever this is");

  ImGui::Separator();
  const bool stale = engine.isCubemapStale(entity);
  if (probe.bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: captured when the scene loads");
  else if (stale)
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: moved or resized since it was baked");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked");
  if (!probe.bakedPath.empty())
    ImGui::TextDisabled("%s", probe.bakedPath.c_str());
  if (testing)
    ImGui::BeginDisabled();
  if (ImGui::Button("Bake##probe"))
    engine.bakeCubemap(entity);
  if (testing)
    ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", testing ? "Stop the game to bake"
                                    : "Captures the room from here and writes assets/probes/<scene>/<name>.probe; "
                                      "save the scene to keep the path");
  ImGui::SameLine();
  if (ImGui::Button("Capture (no file)##probe"))
    engine.refreshCubemap(entity);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Captures it again into memory only, to preview; the baked file is not touched");
}

// The Light Probe Volume section of the Properties panel
void EditorUISystem::drawLightProbeVolume(Engine &engine, Entity entity, LightProbeVolume &volume) {
  ImGui::DragFloat3("Size##lightvolume", &volume.size.x, 0.1f, 0.1f, 1000.0f, "%.1f");
  ImGui::DragFloat("Spacing##lightvolume", &volume.spacing, 0.05f, 0.25f, 50.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Distance between the points that remember the light. Closer follows the light better and takes "
                      "longer to bake.");
  ImGui::DragFloat("Blend distance##lightvolume", &volume.blendDistance, 0.05f, 0.0f, 100.0f, "%.2f");
  ImGui::DragFloat("Intensity##lightvolume", &volume.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  const glm::ivec3 counts = volume.pointCounts();
  ImGui::TextDisabled("%d x %d x %d points", counts.x, counts.y, counts.z);
  drawBakedStatus(engine, entity, volume.bakedPath);
}

void EditorUISystem::drawBakedStatus(Engine &engine, Entity entity, const std::string &bakedPath) {
  ImGui::Separator();
  ImGui::PushID("baked");
  if (bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: does nothing yet");
  else if (engine.isLightingStale(entity))
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: something static or a light changed");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked");
  const bool testing = engine.isTesting();
  ImGui::BeginDisabled(testing || engine.lightingBakeProgress() >= 0.0f);
  if (ImGui::Button("Bake Lighting"))
    engine.startLightingBake();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", testing ? "Stop the game to bake"
                                    : "Bakes every lightmap and light probe volume of the open scenes; save the scenes to keep it");
  ImGui::PopID();
}

void EditorUISystem::materialPreviewImage(uint32_t materialHandle, float side) {
  if (!m_materialPreview)
    m_materialPreview = std::make_unique<MaterialPreview>();
  const GLuint texture = m_materialPreview->request(materialHandle);
  if (!texture) {
    ImGui::Dummy(ImVec2(side, side));
    return;
  }
  // Drawn by GL bottom row first
  ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(side, side), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
  if (ImGui::IsItemHovered() && side < ui(128.0f)) {
    ImGui::BeginTooltip();
    ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(ui(160.0f), ui(160.0f)), ImVec2(0.0f, 1.0f),
                 ImVec2(1.0f, 0.0f));
    ImGui::EndTooltip();
  }
}

// The Far Model section of the Properties panel
void EditorUISystem::drawFarModel(Engine &engine, Entity entity, FarModel &far) {
  ImGui::DragFloat("Distance##far", &far.distance, 1.0f, 1.0f, 20000.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far from the camera it takes the place of the models");
  ImGui::SliderFloat("Detail##far", &far.detail, 0.01f, 1.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How much of the models' triangles it keeps");
  if (ImGui::BeginCombo("Texture##far", std::to_string(far.textureSize).c_str())) {
    for (int size : {256, 512, 1024, 2048, 4096})
      if (ImGui::Selectable(std::to_string(size).c_str(), far.textureSize == size))
        far.textureSize = size;
    ImGui::EndCombo();
  }
  // Which models
  const std::vector<StreamingArea> areas = engine.streamingAreas();
  if (!areas.empty() || !far.area.empty()) {
    if (ImGui::BeginCombo("Area##far", far.area.empty() ? "(none)" : far.area.c_str())) {
      if (ImGui::Selectable("(none)", far.area.empty()))
        far.area.clear();
      for (const StreamingArea &area : areas)
        if (ImGui::Selectable(area.scene.c_str(), far.area == area.scene))
          far.area = area.scene;
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The streaming area whose models it stands for, seen also while that is not loaded.\n"
                        "None: the models under this entity's parent, or of all its scene if it has none.");
  }
  // What it stands for, and the setups that are seldom what is meant
  const std::vector<Entity> parts = engine.farModelStandsFor(entity);
  const bool inGroup = engine.has<Parent>(entity);
  if (!far.area.empty() && parts.empty())
    ImGui::TextDisabled("Stands for the models of %s (not loaded now)", far.area.c_str());
  else {
    ImGui::Text("Stands for %zu model%s", parts.size(), parts.size() == 1 ? "" : "s");
    if (ImGui::IsItemHovered()) {
      m_farModelHighlight = parts;
      ImGui::SetTooltip("Outlined in the Game view");
    }
  }
  if (far.area.empty() && !inGroup) {
    const EntityManager &entities = engine.getEntityManager();
    const EntityManager::Scene *scene = entities.findScene(entities.sceneOf(entity));
    if (scene && scene->kind == "area")
      ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f),
                         "In an area scene it unloads with the area, so it is never\n"
                         "seen in its place. Put it in the main scene and pick this\n"
                         "area under Area.");
    else
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f),
                         "Outside any group: stands for all the static models of\n"
                         "the scene. Drag it into a group, or pick an Area.");
  }
  ImGui::Separator();
  if (far.bakedPath.empty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not baked: does nothing yet");
  else if (engine.isFarModelStale(entity))
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Stale: the models changed");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "Baked%s", far.shown ? " (shown now)" : "");
  ImGui::BeginDisabled(engine.isTesting() || engine.isBakingFarModel());
  if (ImGui::Button(engine.isBakingFarModel() ? "Baking...###bakefar" : "Bake Far Model###bakefar"))
    engine.startFarModelBake(entity);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Makes one simple model out of all of them; again when they change. Save the scene to keep it.");
}

// The Lightmap section of the Properties panel
void EditorUISystem::drawLightmap(Engine &engine, Entity entity, Lightmap &lightmap) {
  ImGui::DragFloat("Texels per unit", &lightmap.texelsPerUnit, 0.05f, 0.1f, 64.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Resolution. Twice as much shows shadows twice as fine, and takes 4 times the memory and the time.");
  ImGui::DragInt("Samples", &lightmap.samples, 2.0f, 16, 4096);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Light paths per texel: more is smoother and takes longer");
  ImGui::DragInt("Bounces", &lightmap.bounces, 0.05f, 1, 8);
  ImGui::DragFloat("Intensity##lightmap", &lightmap.intensity, 0.01f, 0.0f, 10.0f, "%.2f");
  drawBakedStatus(engine, entity, lightmap.bakedPath);
}

void EditorUISystem::drawLightProbeGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *volume = componentManager.tryGet<LightProbeVolume>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!volume || !transform || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const glm::vec3 half = glm::max(volume->size, glm::vec3(0.0f)) * 0.5f;
  const glm::ivec3 counts = volume->pointCounts();
  auto clipAt = [&](const glm::vec3 &share) {
    return toClip * glm::vec4(transform->position - half + 2.0f * half * share, 1.0f);
  };
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      const glm::vec4 from = clipAt(glm::vec3(a & 1, (a >> 1) & 1, (a >> 2) & 1));
      const glm::vec4 to = clipAt(glm::vec3(b & 1, (b >> 1) & 1, (b >> 2) & 1));
      if (b != a && from.w > 0.01f && to.w > 0.01f)
        drawList->AddLine(fromClip(from), fromClip(to), IM_COL32(255, 220, 110, 230), 1.6f);
    }
  for (int z = 0; z < counts.z; ++z)
    for (int y = 0; y < counts.y; ++y)
      for (int x = 0; x < counts.x; ++x) {
        const glm::vec4 at = clipAt(glm::vec3(x, y, z) / glm::vec3(counts - 1));
        if (at.w > 0.01f)
          drawList->AddCircleFilled(fromClip(at), 2.0f, IM_COL32(255, 220, 110, 150), 6);
      }
}

// A selected joint: the anchor as a dot, the axis through it, the limits (an arc around a hinge's axis, a segment along
// a slider's) and a line to the other end (the target's origin, or the distance joint's far point). Where the limits
// are drawn assumes the joint was built where the bodies are now, which is so in the editor (moving a body builds it again).
void EditorUISystem::drawJointGizmo(SystemManager &systemManager, ComponentManager &componentManager, Entity entity) {
  const auto *joint = componentManager.tryGet<Joint>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!joint || !transform || !camera)
    return;
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &from, const glm::vec3 &to, unsigned color, float thickness) {
    const glm::vec4 a = toClip * glm::vec4(from, 1.0f), b = toClip * glm::vec4(to, 1.0f);
    if (a.w > 0.01f && b.w > 0.01f)
      drawList->AddLine(fromClip(a), fromClip(b), color, thickness);
  };
  const glm::mat4 model = transformSystem.calculateModelMatrix(*transform);
  const glm::mat3 rotation = jointRotation(model); // what the physics turns the axes by (a parent's scale left out too)
  const glm::vec3 anchor = glm::vec3(model * glm::vec4(joint->anchor, 1.0f));
  glm::vec3 axis = rotation * joint->axis;
  axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec3(0, 1, 0);

  // The dot
  const glm::vec4 clip = toClip * glm::vec4(anchor, 1.0f);
  if (clip.w > 0.01f)
    drawList->AddCircleFilled(fromClip(clip), 5.0f, IM_COL32(255, 160, 40, 240));

  // What it holds on to
  glm::vec3 other = anchor; // the world
  bool hasOther = false;
  if (!joint->target.empty()) {
    Entity found = -1;
    componentManager.forEachComponent<Name>([&](Entity candidate, Name &name) {
      if (name.name == joint->target && (found == -1 || candidate < found) && componentManager.has<Transform>(candidate))
        found = candidate;
    });
    if (found != -1) {
      const Transform &target = componentManager.get<Transform>(found);
      other = joint->type == JointType::Distance
                  ? glm::vec3(transformSystem.calculateModelMatrix(target) * glm::vec4(joint->targetAnchor, 1.0f))
                  : target.position;
      hasOther = true;
    }
  } else if (joint->type == JointType::Distance) {
    other = joint->targetAnchor;
    hasOther = true;
  }
  if (hasOther)
    line(anchor, other, IM_COL32(255, 160, 40, 200), 1.5f);

  if (joint->type == JointType::Configurable) {
    // The frame: X (the twist axis) cyan, Y magenta, as the physics makes Y perpendicular to X
    glm::vec3 second = rotation * joint->secondaryAxis;
    second -= axis * glm::dot(second, axis);
    line(anchor, anchor + axis * 0.8f, IM_COL32(80, 220, 255, 230), 2.0f);
    if (glm::length(second) > 1e-6f)
      line(anchor, anchor + glm::normalize(second) * 0.6f, IM_COL32(235, 90, 235, 230), 2.0f);
    return;
  }
  if (joint->type != JointType::Hinge && joint->type != JointType::Slider)
    return;
  const float length = 0.8f;
  line(anchor - axis * length, anchor + axis * length, IM_COL32(80, 220, 255, 230), 2.0f);
  if (!joint->limits)
    return;
  if (joint->type == JointType::Slider) {
    line(anchor + axis * std::min(joint->min, 0.0f), anchor + axis * std::max(joint->max, 0.0f),
         IM_COL32(120, 255, 120, 230), 3.0f);
    return;
  }
  // The same normal axis as the physics uses, so the arc starts where the hinge's 0 is
  const glm::vec3 zero = std::fabs(axis.x) > std::fabs(axis.y) ? glm::normalize(glm::vec3(-axis.z, 0.0f, axis.x))
                                                               : glm::normalize(glm::vec3(0.0f, axis.z, -axis.y));
  const float low = glm::radians(std::clamp(joint->min, -180.0f, 0.0f));
  const float high = glm::radians(std::clamp(joint->max, 0.0f, 180.0f));
  const int segments = 24;
  glm::vec3 previous = anchor + glm::angleAxis(low, axis) * zero * length;
  line(anchor, previous, IM_COL32(120, 255, 120, 200), 1.2f);
  for (int i = 1; i <= segments; ++i) {
    const float angle = low + (high - low) * static_cast<float>(i) / segments;
    const glm::vec3 point = anchor + glm::angleAxis(angle, axis) * zero * length;
    line(previous, point, IM_COL32(120, 255, 120, 230), 2.0f);
    previous = point;
  }
  line(anchor, previous, IM_COL32(120, 255, 120, 200), 1.2f);
  line(anchor, anchor + zero * length, IM_COL32(120, 255, 120, 90), 1.0f); // where it was built: 0
}

// The Joint section of the Properties panel
void EditorUISystem::drawJoint(Engine &engine, Entity entity, Joint &joint) {
  auto &componentManager = engine.getComponentManager();
  int type = static_cast<int>(joint.type);
  ImGui::Combo("Type##joint", &type, "Hinge\0Fixed\0Distance\0Slider\0Configurable\0");
  joint.type = static_cast<JointType>(type);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Hinge: turns about an axis (door, wheel). Slider: moves along an axis (drawer, elevator).\n"
                      "Fixed: welded in the current pose. Distance: keeps two points apart (rod, rope, bungee).\n"
                      "Configurable: each of the six degrees of freedom locked, limited or free (a ball joint, a shoulder).");

  // The target: the world, or an entity with a body, picked by name
  const std::string shown = joint.target.empty() ? "World" : joint.target;
  if (ImGui::BeginCombo("Target##joint", shown.c_str())) {
    if (ImGui::Selectable("World", joint.target.empty()))
      joint.target.clear();
    componentManager.forEachComponent<RigidBody>([&](Entity candidate, RigidBody &) {
      const Name *name = componentManager.tryGet<Name>(candidate);
      if (candidate != entity && name && !name->name.empty() &&
          ImGui::Selectable((name->name + "##" + std::to_string(candidate)).c_str(), name->name == joint.target))
        joint.target = name->name;
    });
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("What it is joined to: the world (a fixed point) or another entity with a Rigid Body, by name.\n"
                      "The joint holds this entity's body, so it is normally a dynamic one.");

  ImGui::DragFloat3("Anchor##joint", &joint.anchor.x, 0.02f, -100.0f, 100.0f, "%.2f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The pivot (or attach point), in this entity's own space: a unit box has its faces at +-0.5.\n"
                      "Scaled with the entity.");
  // Edit in viewport: handles over the scene replace the entity's gizmo (editor/jointEditor.cpp); not while playing
  ImGui::BeginDisabled(engine.isTesting());
  ImGui::Checkbox("Edit in viewport##joint", &m_jointEdit);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(engine.isTesting() ? "Works while editing: stop the game first"
                                         : "Replaces the entity's gizmo with handles on the joint: a move handle on the\n"
                                           "anchor (or the target anchor, see the picker below) and a rotate handle that\n"
                                           "sets a hinge's or slider's axis, or turns a configurable joint's frame.\n"
                                           "Each drag is one undo step.");
  if (m_jointEdit && !engine.isTesting()) {
    const bool configurable = joint.type == JointType::Configurable;
    const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider || configurable;
    if ((m_jointHandle == JointHandle::TargetAnchor && joint.type != JointType::Distance) ||
        (m_jointHandle == JointHandle::Axis && !moves))
      m_jointHandle = JointHandle::Anchor;
    int handle = static_cast<int>(m_jointHandle);
    ImGui::RadioButton("Anchor##jointHandle", &handle, 0);
    if (joint.type == JointType::Distance) {
      ImGui::SameLine();
      ImGui::RadioButton("Target anchor##jointHandle", &handle, 1);
    }
    if (moves) {
      ImGui::SameLine();
      ImGui::RadioButton(configurable ? "Frame##jointHandle" : "Axis##jointHandle", &handle, 2);
    }
    m_jointHandle = static_cast<JointHandle>(handle);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Which handle the viewport shows: Anchor (move the pivot), Target anchor (the other end of a\n"
                        "distance joint, or the world point when the target is World), Axis (rotate the hinge or slider)\n"
                        "or Frame (turn a configurable joint's X, cyan, and Y, magenta, together)");
  }
  if (joint.type == JointType::Distance) {
    ImGui::DragFloat3("Target anchor##joint", &joint.targetAnchor.x, 0.02f, -1000.0f, 1000.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The other end: in the target's own space, or a point in the world when the target is World");
    ImGui::DragFloat("Min distance##joint", &joint.minDistance, 0.02f, 0.0f, 1000.0f, "%.2f");
    ImGui::DragFloat("Max distance##joint", &joint.maxDistance, 0.02f, 0.0f, 1000.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Both 0: the distance the points are at when the joint is built. Equal: a rod; min 0: a rope.");
  }
  const bool moves = joint.type == JointType::Hinge || joint.type == JointType::Slider;
  if (moves) {
    ImGui::DragFloat3("Axis##joint", &joint.axis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The hinge's turning axis or the slider's direction, in this entity's own space");
    const bool hinge = joint.type == JointType::Hinge;
    ImGui::Checkbox("Limits##joint", &joint.limits);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Stops at min and max, measured from the pose the joint is built in (when the scene loads or\n"
                        "the joint changes)");
    if (joint.limits) {
      ImGui::DragFloat("Min##joint", &joint.min, hinge ? 1.0f : 0.02f, hinge ? -180.0f : -1000.0f, 0.0f,
                       hinge ? "%.0f deg" : "%.2f");
      ImGui::DragFloat("Max##joint", &joint.max, hinge ? 1.0f : 0.02f, 0.0f, hinge ? 180.0f : 1000.0f,
                       hinge ? "%.0f deg" : "%.2f");
    }
    int motor = static_cast<int>(joint.motor);
    ImGui::Combo("Motor##joint", &motor, "Off\0Velocity\0Position\0");
    joint.motor = static_cast<JointMotor>(motor);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Velocity: keeps a speed up. Position: goes to a target and holds it like a spring\n"
                        "(a door that swings back shut: Position, target 0, a low frequency).");
    if (joint.motor == JointMotor::Velocity)
      ImGui::DragFloat("Speed##joint", &joint.motorSpeed, hinge ? 1.0f : 0.05f, -10000.0f, 10000.0f,
                       hinge ? "%.1f deg/s" : "%.2f /s");
    if (joint.motor == JointMotor::Position)
      ImGui::DragFloat("Target pose##joint", &joint.motorTarget, hinge ? 1.0f : 0.02f, -10000.0f, 10000.0f,
                       hinge ? "%.1f deg" : "%.2f");
    if (joint.motor != JointMotor::Off) {
      ImGui::DragFloat("Max force##joint", &joint.maxMotorForce, 100.0f, 0.0f, 1.0e9f, hinge ? "%.0f N*m" : "%.0f N");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The most the motor pushes. Finite so that a motor blocked by something stalls instead of\n"
                          "forcing its way through (a wall turned into a pillar stops there).");
    }
  }
  if ((moves && joint.motor == JointMotor::Position) || joint.type == JointType::Distance) {
    ImGui::DragFloat("Spring frequency##joint", &joint.springFrequency, 0.05f, 0.0f, 30.0f,
                     joint.springFrequency > 0.0f ? "%.2f Hz" : (moves ? "stiff (10 Hz)" : "hard"));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(moves ? "How stiffly the position motor pulls to its target; low values make a soft door that\n"
                                "gives way to pushes"
                              : "0: hard limits. Above 0 the limits are a spring: a rope that stretches, a bungee.");
    ImGui::DragFloat("Spring damping##joint", &joint.springDamping, 0.01f, 0.0f, 2.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("0 keeps oscillating, 1 settles without overshoot");
  }
  if (joint.type == JointType::Configurable) {
    ImGui::DragFloat3("Axis (X)##joint", &joint.axis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    ImGui::DragFloat3("Secondary axis (Y)##joint", &joint.secondaryAxis.x, 0.01f, -1.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The joint's frame, in this entity's own space: X along Axis, Y along this (made perpendicular),\n"
                        "Z their cross. Turning about X is a twist, about Y and Z a swing.");
    const char *const modes = "Locked\0Limited\0Free\0";
    const char *const names[3] = {"X", "Y", "Z"};
    JointAxis *linear[3] = {&joint.linearX, &joint.linearY, &joint.linearZ};
    JointAxis *angular[3] = {&joint.angularX, &joint.angularY, &joint.angularZ};
    ImGui::SeparatorText("Position");
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i);
      int mode = static_cast<int>(*linear[i]);
      ImGui::SetNextItemWidth(ui(90.0f));
      ImGui::Combo((std::string("Move ") + names[i] + "##joint").c_str(), &mode, modes);
      *linear[i] = static_cast<JointAxis>(mode);
      if (*linear[i] == JointAxis::Limited) {
        ImGui::SameLine();
        float range[2] = {joint.linearMin[i], joint.linearMax[i]};
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::DragFloat2("##linearRange", range, 0.02f, -1000.0f, 1000.0f, "%.2f")) {
          joint.linearMin[i] = std::min(range[0], 0.0f);
          joint.linearMax[i] = std::max(range[1], 0.0f);
        }
      }
      ImGui::PopID();
    }
    ImGui::SeparatorText("Rotation");
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i + 3);
      int mode = static_cast<int>(*angular[i]);
      ImGui::SetNextItemWidth(ui(90.0f));
      ImGui::Combo((std::string(i == 0 ? "Twist " : "Swing ") + names[i] + "##joint").c_str(), &mode, modes);
      *angular[i] = static_cast<JointAxis>(mode);
      if (*angular[i] == JointAxis::Limited) {
        ImGui::SameLine();
        float range[2] = {joint.angularMin[i], joint.angularMax[i]};
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::DragFloat2("##angularRange", range, 1.0f, -180.0f, 180.0f, "%.0f deg")) {
          joint.angularMin[i] = std::clamp(range[0], -180.0f, 0.0f);
          joint.angularMax[i] = std::clamp(range[1], 0.0f, 180.0f);
        }
      }
      ImGui::PopID();
    }
    ImGui::DragFloat("Spring frequency##joint", &joint.springFrequency, 0.05f, 0.0f, 30.0f,
                     joint.springFrequency > 0.0f ? "%.2f Hz" : "hard");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("0: hard position limits. Above 0 they are a spring (rotation limits stay hard).");
    if (joint.springFrequency > 0.0f)
      ImGui::DragFloat("Spring damping##joint", &joint.springDamping, 0.01f, 0.0f, 2.0f, "%.2f");
  }
  ImGui::Checkbox("Collide connected##joint", &joint.collideConnected);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Whether the two joined bodies collide with each other (off: a door and its frame ignore each other)");
  ImGui::DragFloat("Break force##joint", &joint.breakForce, 50.0f, 0.0f, 1.0e9f,
                   joint.breakForce > 0.0f ? "%.0f N" : "never");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Past this force in one physics step the joint breaks for good (the script hears onJointBroken).\n"
                      "0: never. A body of 1 kg resting on a joint pulls about 10 N; a hard hit pulls far more for a step.");
  ImGui::DragFloat("Break torque##joint", &joint.breakTorque, 50.0f, 0.0f, 1.0e9f,
                   joint.breakTorque > 0.0f ? "%.0f N*m" : "never");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Past this force or torque in one physics step the joint breaks for good (the script hears\n"
                      "onJointBroken). 0: never. A body of 1 kg resting on a joint pulls about 10 N.");

  ImGui::Separator();
  if (!componentManager.has<RigidBody>(entity)) {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Needs a Rigid Body on this entity");
  } else if (engine.physics().isJointBroken(entity)) {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f), "Broken");
    ImGui::SameLine();
    if (ImGui::SmallButton("Rebuild##joint"))
      engine.physics().forgetJointBreak(entity);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Joins the bodies again where they are now (so does a change to the joint's type, target,\n"
                        "anchor, axes or limits, or setJoint from a script)");
  } else if (engine.physics().isJointBuilt(entity)) {
    if (joint.type == JointType::Hinge)
      ImGui::TextDisabled("Angle: %.1f deg", engine.physics().getJointAngle(entity));
    else if (joint.type == JointType::Slider)
      ImGui::TextDisabled("Position: %.2f", engine.physics().getJointPosition(entity));
    else
      ImGui::TextDisabled("Built");
  } else {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "Not built: %s",
                       joint.target.empty() ? "waiting for the bodies" : "the target needs to exist and have a Rigid Body");
  }
}

void EditorUISystem::drawBox(SystemManager &systemManager, ComponentManager &componentManager, Entity entity,
                             unsigned color, float thickness) {
  const auto *model = componentManager.tryGet<Model>(entity);
  const auto *transform = componentManager.tryGet<Transform>(entity);
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!model || !transform || !camera)
    return;

  const Mesh &mesh = systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle);
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera) *
                           systemManager.getSystem<TransformSystem>().calculateModelMatrix(*transform);
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  glm::vec4 corners[8];
  for (int i = 0; i < 8; ++i)
    corners[i] = toClip * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1.0f);

  auto toScreen = [&](const glm::vec4 &clip) { return fromClip(clip); };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  // The 12 edges: corners that differ in one bit
  for (int a = 0; a < 8; ++a)
    for (int bit = 1; bit < 8; bit <<= 1) {
      const int b = a | bit;
      if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f) // skip edges behind the camera
        continue;
      drawList->AddLine(toScreen(corners[a]), toScreen(corners[b]), color, thickness);
    }
}

void EditorUISystem::drawNavigation(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  const NavigationSystem &navigation = engine.navigation();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!navigation.isBuilt() || !camera)
    return;

  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  // False for a point behind the camera
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };

  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  constexpr float kDrawDistance = 40.0f; // far polygons are small and many: leave them out to keep this cheap
  const glm::vec3 lift(0.0f, 0.03f, 0.0f);
  navigation.forEachPolygon(camera->position, kDrawDistance, [&](const glm::vec3 *corners, int count) {
    ImVec2 screen[6];
    for (int i = 0; i < count; ++i)
      if (!project(corners[i] + lift, screen[i]))
        return;
    drawList->AddConvexPolyFilled(screen, count, IM_COL32(60, 200, 120, 70));
    drawList->AddPolyline(screen, count, IM_COL32(60, 220, 130, 160), ImDrawFlags_Closed, 1.0f);
  });

  const std::vector<glm::vec3> &path = navigation.getLastPath();
  for (size_t i = 0; i < path.size(); ++i) {
    ImVec2 point;
    if (!project(path[i] + glm::vec3(0.0f, 0.08f, 0.0f), point))
      continue;
    ImVec2 previous;
    if (i > 0 && project(path[i - 1] + glm::vec3(0.0f, 0.08f, 0.0f), previous))
      drawList->AddLine(previous, point, IM_COL32(255, 220, 60, 255), 2.5f);
    drawList->AddCircleFilled(point, 4.0f, IM_COL32(255, 120, 40, 255));
  }
}

void EditorUISystem::drawAgents(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  const NavigationSystem &navigation = engine.navigation();
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const glm::vec3 lift(0.0f, 0.1f, 0.0f);
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };

  navigation.forEachAgent([&](const NavigationSystem::AgentView &agent) {
    unsigned color = IM_COL32(150, 160, 180, 255); // idle
    switch (agent.state) {
    case AgentState::Moving:
      color = IM_COL32(255, 220, 60, 255);
      break;
    case AgentState::Arrived:
      color = IM_COL32(80, 230, 120, 255);
      break;
    case AgentState::Unreachable:
      color = IM_COL32(255, 90, 70, 255);
      break;
    case AgentState::Idle:
      break;
    }
    // The way: from the agent through its next corners to the target
    glm::vec3 previous = agent.position + lift;
    for (const glm::vec3 &corner : agent.corners) {
      line(previous, corner + lift, color, 2.0f);
      previous = corner + lift;
      ImVec2 screen;
      if (project(previous, screen))
        drawList->AddCircleFilled(screen, 3.0f, color);
    }
    if (agent.hasTarget && agent.state != AgentState::Idle) {
      line(previous, agent.target + lift, color, 1.0f);
      const glm::vec3 t = agent.target + lift;
      line(t - glm::vec3(0.2f, 0.0f, 0.0f), t + glm::vec3(0.2f, 0.0f, 0.0f), color, 2.0f);
      line(t - glm::vec3(0.0f, 0.0f, 0.2f), t + glm::vec3(0.0f, 0.0f, 0.2f), color, 2.0f);
    }
    // Its velocity, one second ahead
    if (glm::length(agent.velocity) > 0.05f)
      line(agent.position + lift, agent.position + lift + agent.velocity, IM_COL32(80, 200, 255, 255), 3.0f);
  });

  // The cones: the range along the field of view's edges and an arc between them, on the ground below the eye
  navigation.forEachSight([&](const NavigationSystem::SightView &sight) {
    const unsigned color = sight.seen ? IM_COL32(80, 230, 120, 200) : IM_COL32(255, 90, 70, 160);
    const float half = glm::radians(glm::clamp(sight.angle, 0.0f, 360.0f) * 0.5f);
    const float heading = std::atan2(-sight.forward.x, -sight.forward.z);
    auto edge = [&](float offset) {
      const float yaw = heading + offset;
      return sight.eye + glm::vec3(-std::sin(yaw), 0.0f, -std::cos(yaw)) * sight.range;
    };
    constexpr int kArcSteps = 16;
    glm::vec3 last = edge(-half);
    line(sight.eye, last, color, 1.5f);
    for (int i = 1; i <= kArcSteps; ++i) {
      const glm::vec3 next = edge(-half + 2.0f * half * static_cast<float>(i) / kArcSteps);
      line(last, next, color, 1.5f);
      last = next;
    }
    line(sight.eye, last, color, 1.5f);
  });
}

// Each Hitbox's capsule over the scene, and the volume its last sweep covered (Debug views > Show hitboxes)
void EditorUISystem::drawHitboxes(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };
  // A capsule as a wireframe that reads its shape from afar: rings along it (one per radius of length, the two ends
  // included), eight lines along it, and round caps of four half circles over each end with two rings of latitude. A
  // capsule as short as it is thick, a ball, shows as one.
  auto capsule = [&](const glm::vec3 &start, const glm::vec3 &tip, float radius, unsigned color, float thickness) {
    glm::vec3 axis = tip - start;
    const float length = glm::length(axis);
    axis = length > 1e-6f ? axis / length : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 u = glm::normalize(glm::cross(axis, helper)), v = glm::cross(axis, u);
    constexpr int kSegments = 16;
    constexpr float kTau = 6.2831853f;
    const auto around = [&](float angle) { return u * std::cos(angle) + v * std::sin(angle); };
    const auto ring = [&](const glm::vec3 &center, float ringRadius) {
      glm::vec3 last = center + around(0.0f) * ringRadius;
      for (int i = 1; i <= kSegments; ++i) {
        const glm::vec3 next = center + around(kTau * static_cast<float>(i) / kSegments) * ringRadius;
        line(last, next, color, thickness);
        last = next;
      }
    };
    const int rings = std::clamp(static_cast<int>(length / std::max(radius, 1e-4f)), 0, 8) + 2;
    for (int i = 0; i < rings; ++i)
      ring(start + axis * (length * static_cast<float>(i) / static_cast<float>(rings - 1)), radius);
    for (int k = 0; k < 8; ++k) {
      const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f) * radius;
      line(start + side, tip + side, color, thickness);
    }
    for (const auto &[end, outward] : {std::pair{start, -axis}, std::pair{tip, axis}}) {
      for (int k = 0; k < 4; ++k) { // half circles over the end, from one side to the opposite one
        const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f);
        glm::vec3 last = end + side * radius;
        for (int i = 1; i <= kSegments / 2; ++i) {
          const float angle = kTau * 0.5f * static_cast<float>(i) / (static_cast<float>(kSegments) * 0.5f);
          const glm::vec3 next = end + (side * std::cos(angle) + outward * std::sin(angle)) * radius;
          line(last, next, color, thickness);
          last = next;
        }
      }
      for (const float latitude : {0.5235988f, 1.0471976f}) // 30 and 60 degrees up from the end's ring
        ring(end + outward * (std::sin(latitude) * radius), std::cos(latitude) * radius);
    }
  };

  componentManager.forEachComponent<Hitbox>([&](Entity entity, Hitbox &hitbox) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform)
      return;
    const glm::mat4 world = TransformSystem::calculateModelMatrix(*transform);
    const glm::vec3 start = glm::vec3(world * glm::vec4(hitbox.start, 1.0f));
    const glm::vec3 tip = glm::vec3(world * glm::vec4(hitbox.tip, 1.0f));
    const float scale = std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                                  glm::length(glm::vec3(world[2]))});
    const float radius = std::max(hitbox.radius * scale, 0.001f);
    const bool selected = isSelected(entity);
    if (hitbox.active) {
      // The blade's previous pose and where it is now, joined at both ends: what the sweep covered
      const unsigned fill = IM_COL32(255, 80, 60, 70), edge = IM_COL32(255, 90, 60, 255);
      ImVec2 quad[4];
      if (project(hitbox.sweptFromStart, quad[0]) && project(hitbox.sweptFromTip, quad[1]) &&
          project(hitbox.sweptToTip, quad[2]) && project(hitbox.sweptToStart, quad[3])) {
        drawList->AddConvexPolyFilled(quad, 4, fill);
        drawList->AddPolyline(quad, 4, edge, ImDrawFlags_Closed, 1.5f);
      }
      capsule(hitbox.sweptFromStart, hitbox.sweptFromTip, hitbox.sweptRadius, IM_COL32(255, 150, 60, 200), 1.0f);
      capsule(start, tip, radius, edge, 2.0f);
    } else {
      capsule(start, tip, radius, selected ? IM_COL32(90, 230, 255, 255) : IM_COL32(60, 170, 210, 170),
              selected ? 2.0f : 1.0f);
    }
  });

  // Hurtboxes (RagdollSettings::hurtboxes), in yellow: the capsules on the bones that weapons hit
  auto &ragdolls = systemManager.getSystem<RagdollSystem>();
  std::vector<RagdollSystem::HurtCapsule> capsules;
  componentManager.forEachComponent<RagdollSettings>([&](Entity entity, RagdollSettings &settings) {
    if (!settings.hurtboxes || !ragdolls.hurtCapsules(entity, capsules))
      return;
    for (const RagdollSystem::HurtCapsule &hurt : capsules)
      capsule(hurt.a, hurt.b, hurt.radius, IM_COL32(255, 220, 60, 170), 1.0f);
  });
}

// Three rings per zone at its radius (bright) and where its blend starts (dim). The position is the Transform's, as
// the audio system reads it.
void EditorUISystem::drawReverbZones(SystemManager &systemManager, ComponentManager &componentManager, Entity only) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  constexpr float kNearW = 0.05f;
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawSegment = [&](const glm::vec3 &a, const glm::vec3 &b, ImU32 color) {
    glm::vec4 ca = toClip * glm::vec4(a, 1.0f);
    glm::vec4 cb = toClip * glm::vec4(b, 1.0f);
    if (ca.w <= kNearW && cb.w <= kNearW)
      return;
    if (ca.w <= kNearW)
      ca = ca + (cb - ca) * ((kNearW - ca.w) / (cb.w - ca.w));
    else if (cb.w <= kNearW)
      cb = cb + (ca - cb) * ((kNearW - cb.w) / (ca.w - cb.w));
    drawList->AddLine(fromClip(ca), fromClip(cb), color, 1.5f);
  };
  auto drawSphere = [&](const glm::vec3 &center, float radius, ImU32 color) {
    constexpr int kSegments = 48;
    for (int axis = 0; axis < 3; ++axis) {
      glm::vec3 previous{};
      for (int i = 0; i <= kSegments; ++i) {
        const float angle = glm::two_pi<float>() * static_cast<float>(i) / kSegments;
        const float u = std::cos(angle) * radius, v = std::sin(angle) * radius;
        const glm::vec3 point = center + (axis == 0 ? glm::vec3(u, v, 0.0f)
                                          : axis == 1 ? glm::vec3(u, 0.0f, v)
                                                      : glm::vec3(0.0f, u, v));
        if (i > 0)
          drawSegment(previous, point, color);
        previous = point;
      }
    }
  };
  componentManager.forEachComponent<ReverbZone>([&](Entity entity, ReverbZone &zone) {
    if (only != -1 && entity != only)
      return;
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!transform || !(zone.radius > 0.0f))
      return;
    drawSphere(transform->position, zone.radius, IM_COL32(120, 170, 255, 200));
    const float inner = zone.radius - std::max(zone.blendDistance, 0.0f);
    if (inner > 0.0f)
      drawSphere(transform->position, inner, IM_COL32(120, 170, 255, 90));
  });
}

// Listener-to-voice rays and wall hit dots for spatial sounds within range (Debug views > Show audio occlusion)
void EditorUISystem::drawAudioOcclusion(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  constexpr float kNearW = 0.05f;
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= kNearW)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto drawSegment = [&](const glm::vec3 &a, const glm::vec3 &b, ImU32 color, float thickness) {
    glm::vec4 ca = toClip * glm::vec4(a, 1.0f);
    glm::vec4 cb = toClip * glm::vec4(b, 1.0f);
    if (ca.w <= kNearW && cb.w <= kNearW)
      return;
    if (ca.w <= kNearW) {
      const float t = (kNearW - ca.w) / (cb.w - ca.w);
      ca = ca + (cb - ca) * t;
    } else if (cb.w <= kNearW) {
      const float t = (kNearW - cb.w) / (ca.w - cb.w);
      cb = cb + (ca - cb) * t;
    }
    drawList->AddLine(fromClip(ca), fromClip(cb), color, thickness);
  };
  auto occlusionColor = [](float occlusion) -> ImU32 {
    if (occlusion <= 0.01f)
      return IM_COL32(70, 225, 90, 220);
    const float t = std::clamp(occlusion / 0.9f, 0.0f, 1.0f);
    int r = 0, g = 0, b = 0;
    if (t < 0.5f) {
      const float u = t * 2.0f;
      r = static_cast<int>(70 + (245 - 70) * u);
      g = static_cast<int>(225 + (215 - 225) * u);
      b = static_cast<int>(90 + (50 - 90) * u);
    } else {
      const float u = (t - 0.5f) * 2.0f;
      r = static_cast<int>(245 + (240 - 245) * u);
      g = static_cast<int>(215 + (60 - 215) * u);
      b = 50;
    }
    return IM_COL32(r, g, b, 220);
  };

  const auto &audioSystem = systemManager.getSystem<AudioSystem>();
  for (const AudioOcclusionDebugRay &ray : audioSystem.occlusionDebugRays()) {
    const ImU32 color = occlusionColor(ray.occlusion);
    drawSegment(ray.listener, ray.source, color, 2.0f);
    ImVec2 sourceScreen;
    if (project(ray.source, sourceScreen))
      drawList->AddCircleFilled(sourceScreen, 3.5f, color);
    for (const glm::vec3 &hit : ray.hits) {
      ImVec2 hitScreen;
      if (project(hit, hitScreen))
        drawList->AddCircleFilled(hitScreen, 5.0f, IM_COL32(255, 80, 60, 255));
    }
  }
}

// Each SpringBones component's simulated bone segments and colliders (Debug views > Show spring bones)
void EditorUISystem::drawSpringBones(SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  auto project = [&](const glm::vec3 &point, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(point, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  auto line = [&](const glm::vec3 &a, const glm::vec3 &b, unsigned color, float thickness) {
    ImVec2 from, to;
    if (project(a, from) && project(b, to))
      drawList->AddLine(from, to, color, thickness);
  };
  auto capsule = [&](const glm::vec3 &start, const glm::vec3 &tip, float radius, unsigned color, float thickness) {
    if (radius <= 1e-4f)
      return;
    glm::vec3 axis = tip - start;
    const float length = glm::length(axis);
    axis = length > 1e-6f ? axis / length : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 helper = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 u = glm::normalize(glm::cross(axis, helper)), v = glm::cross(axis, u);
    constexpr int kSegments = 16;
    constexpr float kTau = 6.2831853f;
    const auto around = [&](float angle) { return u * std::cos(angle) + v * std::sin(angle); };
    const auto ring = [&](const glm::vec3 &center, float ringRadius) {
      glm::vec3 last = center + around(0.0f) * ringRadius;
      for (int i = 1; i <= kSegments; ++i) {
        const glm::vec3 next = center + around(kTau * static_cast<float>(i) / kSegments) * ringRadius;
        line(last, next, color, thickness);
        last = next;
      }
    };
    const int rings = std::clamp(static_cast<int>(length / std::max(radius, 1e-4f)), 0, 8) + 2;
    for (int i = 0; i < rings; ++i)
      ring(start + axis * (length * static_cast<float>(i) / static_cast<float>(rings - 1)), radius);
    for (int k = 0; k < 8; ++k) {
      const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f) * radius;
      line(start + side, tip + side, color, thickness);
    }
    for (const auto &[end, outward] : {std::pair{start, -axis}, std::pair{tip, axis}}) {
      for (int k = 0; k < 4; ++k) {
        const glm::vec3 side = around(kTau * static_cast<float>(k) / 8.0f);
        glm::vec3 last = end + side * radius;
        for (int i = 1; i <= kSegments / 2; ++i) {
          const float angle = kTau * 0.5f * static_cast<float>(i) / (static_cast<float>(kSegments) * 0.5f);
          const glm::vec3 next = end + (side * std::cos(angle) + outward * std::sin(angle)) * radius;
          line(last, next, color, thickness);
          last = next;
        }
      }
    }
  };

  auto &animationSystem = systemManager.getSystem<AnimationSystem>();
  std::vector<AnimationSystem::SpringDebugSegment> segments;
  std::vector<AnimationSystem::SpringDebugCollider> colliders;
  componentManager.forEachComponent<SpringBones>([&](Entity entity, SpringBones &) {
    animationSystem.springBoneDebug(entity, segments, colliders);
    const bool selected = isSelected(entity);
    const unsigned boneColor = selected ? IM_COL32(255, 90, 230, 255) : IM_COL32(220, 70, 200, 190);
    const unsigned colColor = selected ? IM_COL32(190, 130, 255, 220) : IM_COL32(160, 100, 230, 150);
    for (const AnimationSystem::SpringDebugSegment &seg : segments) {
      line(seg.head, seg.tail, boneColor, selected ? 2.5f : 1.5f);
      ImVec2 tipScreen;
      if (project(seg.tail, tipScreen))
        drawList->AddCircleFilled(tipScreen, selected ? 3.5f : 2.5f, boneColor);
    }
    for (const AnimationSystem::SpringDebugCollider &col : colliders)
      capsule(col.a, col.b, col.radius, colColor, selected ? 1.5f : 1.0f);
  });
}

// The occlusion buffer in the Game view's bottom left corner (Debug views > Show occlusion buffer)
void EditorUISystem::drawOcclusionBuffer(SystemManager &systemManager) {
  const RenderSystem &renderSystem = systemManager.getSystem<RenderSystem>();
  const GLuint texture = renderSystem.occlusionDebugTexture();
  const glm::ivec2 size = renderSystem.occlusionDebugSize();
  if (!texture || size.x <= 0 || size.y <= 0 || !renderSystem.occlusionStats().active)
    return;
  constexpr float kMargin = 10.0f;
  const float width = std::min(m_viewRect.z * 0.4f, static_cast<float>(size.x) * 2.0f);
  const float height = width * static_cast<float>(size.y) / static_cast<float>(size.x);
  const ImVec2 low(m_viewRect.x + kMargin, m_viewRect.y + m_viewRect.w - kMargin - height);
  const ImVec2 high(low.x + width, low.y + height);
  ImDrawList *draw = ImGui::GetForegroundDrawList();
  draw->AddImage(static_cast<ImTextureID>(texture), low, high);
  draw->AddRect(low, high, IM_COL32(255, 255, 255, 200));
  const RenderSystem::OcclusionStats &stats = renderSystem.occlusionStats();
  char label[96];
  std::snprintf(label, sizeof(label), "occlusion buffer %dx%d: %d occluders, %d hidden", size.x, size.y,
                stats.occluders, stats.culled);
  draw->AddText(ImVec2(low.x + 4.0f, low.y + 2.0f), IM_COL32(255, 255, 0, 255), label);
}

void EditorUISystem::drawStreaming(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!engine.isStreaming() || !camera)
    return;
  const glm::mat4 toClip = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  for (const StreamingArea &area : engine.streamingAreas()) {
    unsigned color = IM_COL32(150, 160, 180, 200);
    switch (area.state) {
    case StreamingState::Loading:
      color = IM_COL32(255, 220, 60, 255);
      break;
    case StreamingState::Loaded:
      color = IM_COL32(80, 230, 120, 255);
      break;
    case StreamingState::Unloading:
      color = IM_COL32(255, 150, 50, 255);
      break;
    case StreamingState::Unloaded:
      break;
    }
    glm::vec4 corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] = toClip * glm::vec4(i & 1 ? area.max.x : area.min.x, i & 2 ? area.max.y : area.min.y,
                                      i & 4 ? area.max.z : area.min.z, 1.0f);
    for (int a = 0; a < 8; ++a)
      for (int bit = 1; bit < 8; bit <<= 1) {
        const int b = a | bit;
        if (b == a || corners[a].w <= 0.01f || corners[b].w <= 0.01f) // skip edges behind the camera
          continue;
        drawList->AddLine(fromClip(corners[a]), fromClip(corners[b]), color, 2.0f);
      }
    // The scene's name and state at the box's middle, when that is in front of the camera
    const glm::vec4 middle = toClip * glm::vec4((area.min + area.max) * 0.5f, 1.0f);
    if (middle.w > 0.01f) {
      const std::string label = std::filesystem::path(area.scene).stem().string() + " (" + streamingStateName(area.state) + ")";
      drawList->AddText(fromClip(middle), color, label.c_str());
    }
  }
}

void EditorUISystem::renderGizmoControls() {
  auto option = [&](const char *label, GizmoOperation operation) {
    if (ImGui::RadioButton(label, m_gizmoOperation == operation))
      m_gizmoOperation = operation;
  };
  option("Move##gizmo", GizmoOperation::Move);
  ImGui::SameLine();
  option("Rotate##gizmo", GizmoOperation::Rotate);
  ImGui::SameLine();
  option("Scale##gizmo", GizmoOperation::Scale);
  ImGui::SameLine();
  option("Resize##gizmo", GizmoOperation::Resize);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A handle on each face: dragging one moves that face alone, the opposite face stays put");
  ImGui::SameLine();
  ImGui::TextDisabled("[WERT]");
  ImGui::Checkbox("Local axes##gizmo", &m_gizmoLocal);
  ImGui::SameLine();
  ImGui::Checkbox("Snap##gizmo", &m_gizmoSnap);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("0.5 units, 15 degrees, 0.1 scale; holding Ctrl snaps too");
  ImGui::SameLine();
  ImGui::Checkbox("Solid##gizmo", &m_gizmoSolid);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Moving stops where it touches another model (by their triangles) and slides along it;\n"
                      "a rotation or scale that would cut into one is not applied. It can still leave or slide\n"
                      "along a model it already cuts into, but not sink deeper.");
  ImGui::Checkbox("Align to surface##gizmo", &m_gizmoAlign);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Dragging the object itself (by the spot you grab, with Move) slides it over the surfaces, the\n"
                      "grabbed spot under the cursor: grab a tall object near its base to keep it on the floor by a wall.\n"
                      "Off, dragging the object moves it like the gizmo's center: on the screen's plane, keeping its\n"
                      "rotation.\n"
                      "Dragging the move gizmo's center (the white circle) slides the entity over the surfaces under the\n"
                      "cursor: its bottom on the one you point at, the circle on the cursor (held back at the surface's\n"
                      "edge; on a small top it follows the spot you point at). The arrows and squares still move it\n"
                      "along their axis or plane. With Snap on, its place goes to the 0.5 grid of the surface's model\n"
                      "and its heading to 15 degrees; the rotate gizmo then turns it around the surface's normal.\n"
                      "While dragging: R turns it 90 degrees around the surface's normal; T (without Tilt) tips it 90\n"
                      "degrees towards the camera's side.");
  ImGui::SameLine();
  // Only means something with Align on: greyed out (its choice kept) while Align is off
  ImGui::BeginDisabled(!m_gizmoAlign);
  ImGui::Checkbox("Tilt to surface##gizmo", &m_gizmoAlignTilt);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Needs Align to surface on. For dragging the object and the gizmo's center over surfaces.\n"
                      "On: its up axis follows the surface's slope, keeping its heading. Off: it keeps its rotation (a box\n"
                      "on its side stays on its side) and rests on whichever part of it points down.");
}

namespace {
constexpr float kSnapStep = 0.5f, kSnapAngle = 15.0f; // the Snap option: units and degrees

// TransformSystem rotates by Y, then X, then Z (qy * qx * qz), which eulerAngleYXZ builds and extractEulerAngleYXZ
// undoes
glm::quat rotationOf(const Transform &transform) {
  const glm::vec3 radians = glm::radians(transform.rotation);
  return glm::quat_cast(glm::eulerAngleYXZ(radians.y, radians.x, radians.z));
}
// The Transform's angles for a rotation: TransformSystem's, steady at +-90 degrees of pitch and without round-off
glm::vec3 eulerOf(const glm::quat &rotation) { return TransformSystem::eulerDegrees(rotation); }
// The turn around +Y left in a rotation once its tilt (the shortest turn taking +Y to where its up went) is taken
// out: the heading it keeps on a slope, in degrees. The twist of a swing-twist split.
float headingAround(const glm::quat &rotation) { return glm::degrees(2.0f * std::atan2(rotation.y, rotation.w)); }
} // namespace

void EditorUISystem::renderGizmo(SystemManager &systemManager, ComponentManager &componentManager) {
  // The gizmo sits on the primary; when an ancestor of it is selected too, on the topmost such ancestor, which
  // carries the primary along
  m_gizmoEntity = selectedEntity;
  Entity at = selectedEntity;
  for (int guard = 0; guard < 256; ++guard) {
    const Parent *parent = componentManager.tryGet<Parent>(at);
    if (!parent)
      break;
    at = parent->entity;
    if (isSelected(at))
      m_gizmoEntity = at;
  }
  const Transform *transform = componentManager.tryGet<Transform>(m_gizmoEntity);
  const Transform before = transform ? *transform : Transform();
  renderGizmoOn(systemManager, componentManager);
  // What it did to that entity is done to the others, except resizing a face: that is for one entity
  transform = componentManager.tryGet<Transform>(m_gizmoEntity);
  if (m_selection.size() > 1 && transform && *transform != before && m_gizmoOperation != GizmoOperation::Resize)
    followGizmo(systemManager, componentManager, before, *transform);
}

// The roots of the selection other than the gizmo's entity move, turn and scale as it did, around its place: the
// whole selection acts as one body with the pivot at the primary's (the gizmo)
void EditorUISystem::followGizmo(SystemManager &systemManager, ComponentManager &componentManager,
                                 const Transform &before, const Transform &after) {
  const glm::quat turnBefore = rotationOf(before);
  const bool turned = after.rotation != before.rotation, scaled = after.scale != before.scale;
  const glm::quat turn = turned ? rotationOf(after) * glm::inverse(turnBefore) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  const glm::vec3 ratio = after.scale / glm::max(before.scale, glm::vec3(1e-6f));
  for (Entity entity : selectionRoots(componentManager)) {
    Transform *transform = componentManager.tryGet<Transform>(entity);
    if (entity == m_gizmoEntity || !transform || componentManager.has<Camera>(entity))
      continue;
    glm::vec3 offset = transform->position - before.position;
    if (scaled) // along the gizmo entity's own axes, where scaling happens
      offset = turnBefore * (ratio * (glm::inverse(turnBefore) * offset));
    if (turned) {
      offset = turn * offset;
      transform->rotation = eulerOf(turn * rotationOf(*transform));
    }
    if (scaled)
      transform->scale *= ratio;
    transform->position = after.position + offset;
  }
  (void)systemManager;
}

void EditorUISystem::renderGizmoOn(SystemManager &systemManager, ComponentManager &componentManager) {
  // Cameras place themselves from their Camera component, not the Transform the gizmo would move
  auto *transform = componentManager.tryGet<Transform>(m_gizmoEntity);
  if (!transform || componentManager.has<Camera>(m_gizmoEntity))
    return;
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera)
    return;

  ImGuiIO &io = ImGui::GetIO();
  // Shortcuts, unless a text field has the keyboard, or the camera is being flown: W is forward there, not Move
  if (!io.WantTextInput && !ImGuizmo::IsUsing() && m_resize.axis < 0 &&
      !systemManager.getSystem<CameraSystem>().isNavigating()) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
      m_gizmoOperation = GizmoOperation::Move;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false))
      m_gizmoOperation = GizmoOperation::Rotate;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false))
      m_gizmoOperation = GizmoOperation::Scale;
    if (ImGui::IsKeyPressed(ImGuiKey_T, false))
      m_gizmoOperation = GizmoOperation::Resize;
  }

  const glm::mat4 view = cameraSystem.getViewMatrix(*camera);
  const glm::mat4 projection = cameraSystem.getProjectionMatrix(*camera);
  if (m_gizmoOperation == GizmoOperation::Resize) {
    if (m_viewForEditor) {
      renderResizeHandles(systemManager, componentManager, *transform, view, projection);
    } else { // nothing grabbed while the game has the clicks
      m_resizeHovered = false;
      m_resize.axis = -1;
    }
    return;
  }
  m_resize.axis = -1;
  m_resizeHovered = false;
  glm::mat4 model = systemManager.getSystem<TransformSystem>().calculateModelMatrix(*transform);

  const ImGuizmo::OPERATION operation = m_gizmoOperation == GizmoOperation::Move     ? ImGuizmo::TRANSLATE
                                        : m_gizmoOperation == GizmoOperation::Rotate ? ImGuizmo::ROTATE
                                                                                     : ImGuizmo::SCALE;
  // Scaling is always along the entity's own axes; so is rotating while aligning to surfaces, where its up axis is
  // the surface's normal and the ring around it turns the heading
  const ImGuizmo::MODE mode = m_gizmoLocal || operation == ImGuizmo::SCALE || (operation == ImGuizmo::ROTATE && m_gizmoAlign)
                                  ? ImGuizmo::LOCAL
                                  : ImGuizmo::WORLD;
  const float snapStep = operation == ImGuizmo::TRANSLATE ? kSnapStep : operation == ImGuizmo::ROTATE ? kSnapAngle : 0.1f;
  const float snap[3] = {snapStep, snapStep, snapStep};

  // Drawn over the game view, behind the editor's windows
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  // It takes the mouse only over its draw list's window or this one: the Game panel is what lies under the cursor
  ImGuizmo::SetAlternativeWindow(ImGui::FindWindowByName(kGamePanel));
  ImGuizmo::SetRect(m_viewRect.x, m_viewRect.y, m_viewRect.z, m_viewRect.w);
  m_gizmoShown = true;
  // The heading kept while aligning to surfaces is the one the entity had when the drag started
  const bool bodyGrab = m_bodyGrab.active && operation == ImGuizmo::TRANSLATE;
  if (!ImGuizmo::IsUsing() && (!bodyGrab || m_bodyGrab.fresh)) {
    m_alignHeading = componentManager.has<Decal>(m_gizmoEntity) ? surfacePlacement::pictureHeading(rotationOf(*transform))
                                                                : headingAround(rotationOf(*transform));
    m_alignSurface = -1;
    m_alignRotation = rotationOf(*transform);
    m_alignTurned = false;
    m_dragStartRotation = rotationOf(*transform);
    m_dragStartAngles = transform->rotation;
    m_dragRotation = m_dragStartRotation;
  }
  // The rotate gizmo turns the matrix it is given a little every frame. Given the snapped entity, it would be turned
  // back to the step it was on every frame and never get to the next one: it is given the unsnapped rotation of the
  // drag instead, and only what is applied to the entity is snapped.
  if (operation == ImGuizmo::ROTATE)
    model = glm::translate(glm::mat4(1.0f), transform->position) * glm::mat4_cast(m_dragRotation) *
            glm::scale(glm::mat4(1.0f), transform->scale);
  const bool snapping = m_gizmoSnap || io.KeyCtrl;
  if (ImGuizmo::IsUsing())
    cameraSystem.editorTookCamera();
  // Rotations are snapped here, not by the gizmo (which only steps from where the drag started): see below
  ImGuizmo::Enable(m_viewForEditor); // shown while the game plays, but its clicks are the game's (Alt: the gizmo's)
  const bool gizmoMoved =
      ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation, mode, glm::value_ptr(model),
                           nullptr, snapping && operation != ImGuizmo::ROTATE ? snap : nullptr);
  // Align to surface: dragging the gizmo's center (its free move) follows the cursor over surfaces (off any surface,
  // the gizmo moves it as usual). Only the center: an arrow or a plane square is a request to keep to that axis or
  // plane, and following the surface there would carry the entity somewhere the handle does not point (the cursor's
  // ray passes through the entity, onto whatever is behind it). Every frame of the drag, not only those the gizmo reports a change: a snapped gizmo
  // moves in steps, and the entity would stand still between them while the cursor slid along the surface.
  // The same by the body: the grabbed spot (not the center) stays under the cursor; off any surface, it moves on the
  // plane facing the camera
  if (bodyGrab && !ImGuizmo::IsUsing()) {
    if (m_bodyGrab.fresh) {
      m_bodyGrab.local = glm::inverse(rotationOf(*transform)) * (m_bodyGrab.point - transform->position);
      m_bodyGrab.fresh = false;
    }
    cameraSystem.editorTookCamera();
    // Align on: it rests on the surfaces under the cursor. Off: it moves like the gizmo's center does, the grabbed spot
    // on the plane through it facing the camera, keeping its rotation, stopped by other models when Solid is on
    if (!m_gizmoAlign) {
      Transform wanted = *transform;
      moveGrabFreely(systemManager, componentManager, wanted, m_bodyGrab.point, m_bodyGrab.local, false, snapping);
      applyGizmoChange(systemManager, componentManager, *transform, wanted, true);
    } else if (!alignToSurface(systemManager, componentManager, *transform, snapping, m_bodyGrab.local)) {
      moveGrabFreely(systemManager, componentManager, *transform, m_bodyGrab.point, m_bodyGrab.local);
    }
    m_bodyGrab.point = transform->position + rotationOf(*transform) * m_bodyGrab.local;
    return;
  }
  if (operation == ImGuizmo::TRANSLATE && m_gizmoAlign && ImGuizmo::IsUsing() &&
      ImGuizmo::GetActiveHandleType() == ImGuizmo::MT_MOVE_SCREEN &&
      alignToSurface(systemManager, componentManager, *transform, snapping))
    return;
  if (!gizmoMoved)
    return;

  // Back to position, rotation and scale. TransformSystem rotates by Y, then X, then Z (qy * qx * qz), which is the
  // order extractEulerAngleYXZ undoes.
  const glm::vec3 scale(glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])),
                        glm::length(glm::vec3(model[2])));
  if (scale.x <= 0.0f || scale.y <= 0.0f || scale.z <= 0.0f)
    return;
  glm::mat4 rotation(1.0f);
  rotation[0] = glm::vec4(glm::vec3(model[0]) / scale.x, 0.0f);
  rotation[1] = glm::vec4(glm::vec3(model[1]) / scale.y, 0.0f);
  rotation[2] = glm::vec4(glm::vec3(model[2]) / scale.z, 0.0f);

  // Only what this operation changes, so moving never nudges the rotation through float round-off
  Transform wanted = *transform;
  if (operation == ImGuizmo::TRANSLATE)
    wanted.position = glm::vec3(model[3]);
  else if (operation == ImGuizmo::ROTATE) {
    m_dragRotation = glm::normalize(glm::quat_cast(rotation));
    wanted.rotation = snapping ? snappedRotation(m_dragRotation)
                               : eulerOf(m_dragRotation); // steady at 90 degrees of pitch, no round-off
  }
  else
    wanted.scale = scale;
  // The gizmo snaps how far it moved, from where the drag started: an entity at 1.3 went to 1.8 and 2.3, never onto
  // the grid. The axes that changed go onto it instead (world axes: along local ones the grid has no meaning), and a
  // scale that changed to the 0.1 steps (angles: snappedRotation).
  if (snapping) {
    const auto onto = [](float value, float step) {
      const float snapped = std::round(value / step) * step;
      return snapped == 0.0f ? 0.0f : snapped; // not -0
    };
    for (int axis = 0; axis < 3; ++axis) {
      if (operation == ImGuizmo::TRANSLATE && mode == ImGuizmo::WORLD &&
          std::abs(wanted.position[axis] - transform->position[axis]) > 1e-5f)
        wanted.position[axis] = onto(wanted.position[axis], kSnapStep);
      if (operation == ImGuizmo::SCALE && std::abs(wanted.scale[axis] - transform->scale[axis]) > 1e-5f)
        wanted.scale[axis] = std::max(onto(wanted.scale[axis], snapStep), snapStep);
    }
  }
  applyGizmoChange(systemManager, componentManager, *transform, wanted, operation == ImGuizmo::TRANSLATE);
}

namespace {
// Whether `entity` is `root` or below it
bool descendsFrom(ComponentManager &componentManager, TransformSystem &transformSystem, Entity entity, Entity root) {
  for (int guard = 0; guard < 256 && entity != -1; ++guard) {
    if (entity == root)
      return true;
    entity = transformSystem.getParent(componentManager, entity);
  }
  return false;
}

// Whether a model is part of what `root` is, for the gizmo: the root's own, or a shown one below it (a hidden proxy
// is neither boxed nor collided)
bool isHierarchyPart(ComponentManager &componentManager, TransformSystem &transformSystem, Entity entity, Entity root) {
  return componentManager.has<Transform>(entity) && descendsFrom(componentManager, transformSystem, entity, root) &&
         (entity == root || !componentManager.has<Hidden>(entity));
}

// The world box of a model as placed (its bounds, rotated and scaled, boxed again along the world axes)
struct WorldBox {
  glm::vec3 min, max;
};
WorldBox worldBox(const Mesh &mesh, const glm::mat4 &matrix) {
  const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
  WorldBox box{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(-std::numeric_limits<float>::max())};
  for (int i = 0; i < 8; ++i) {
    const glm::vec3 corner(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z);
    const glm::vec3 world = glm::vec3(matrix * glm::vec4(corner, 1.0f));
    box.min = glm::min(box.min, world);
    box.max = glm::max(box.max, world);
  }
  return box;
}
bool boxesOverlap(const WorldBox &a, const WorldBox &b) {
  return glm::all(glm::lessThan(a.min, b.max)) && glm::all(glm::lessThan(b.min, a.max));
}
WorldBox merged(const WorldBox &a, const WorldBox &b) { return {glm::min(a.min, b.min), glm::max(a.max, b.max)}; }
} // namespace

bool EditorUISystem::applyGizmoChange(SystemManager &systemManager, ComponentManager &componentManager,
                                      Transform &transform, const Transform &wanted, bool translating) {
  // Flattened to nothing on an axis, there is no frame to carry the parts by
  if (!m_gizmoSolid || glm::any(glm::lessThan(glm::abs(transform.scale), glm::vec3(1e-6f)))) {
    transform = wanted;
    return true;
  }
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const ModelQueries queries(componentManager, resourceSystem, transformSystem);

  // What moves: its model and the models below it (a character selected by its root), carried along as it moves
  std::vector<Entity> parts;
  componentManager.forEachComponent<Model>([&](Entity entity, Model &) {
    if (isHierarchyPart(componentManager, transformSystem, entity, m_gizmoEntity))
      parts.push_back(entity);
  });
  if (parts.empty()) {
    transform = wanted;
    return true;
  }
  const auto isPart = [&](Entity entity) { return std::find(parts.begin(), parts.end(), entity) != parts.end(); };
  const glm::mat4 fromStart = glm::inverse(transformSystem.calculateModelMatrix(transform));
  // A part's pose with the entity at `pose`
  const auto partPose = [&](Entity part, const Transform &pose) {
    if (part == m_gizmoEntity)
      return pose;
    return TransformSystem::decompose(transformSystem.calculateModelMatrix(pose) * fromStart *
                                      transformSystem.calculateModelMatrix(componentManager.get<Transform>(part)));
  };
  // The world box of all of it with the entity at `pose`
  const auto boxAt = [&](const Transform &pose) {
    WorldBox box{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(-std::numeric_limits<float>::max())};
    for (Entity part : parts)
      box = merged(box, worldBox(resourceSystem.getMesh(componentManager.get<Model>(part).meshHandle),
                                 transformSystem.calculateModelMatrix(partPose(part, pose))));
    return box;
  };
  const auto touches = [&](const Transform &pose, Entity other) {
    for (Entity part : parts)
      if (queries.intersects(part, partPose(part, pose), other))
        return true;
    return false;
  };

  // Models it already cuts into (a floor it is sunk into a little) cannot block every move, or it would be stuck:
  // it may leave them or slide along them, just not sink deeper. Their boxes judge "deeper".
  std::vector<Entity> alreadyIn;
  std::vector<WorldBox> alreadyInBoxes;
  const WorldBox startBox = boxAt(transform);
  componentManager.forEachComponent<Model>([&](Entity entity, Model &other) {
    const auto *otherTransform = componentManager.tryGet<Transform>(entity);
    if (isPart(entity) || !otherTransform || componentManager.has<Hidden>(entity))
      return;
    const WorldBox box =
        worldBox(resourceSystem.getMesh(other.meshHandle), transformSystem.calculateModelMatrix(*otherTransform));
    if (boxesOverlap(startBox, box) && touches(transform, entity)) {
      alreadyIn.push_back(entity);
      alreadyInBoxes.push_back(box);
    }
  });
  const auto blocks = [&](Entity entity) {
    return !isPart(entity) && std::find(alreadyIn.begin(), alreadyIn.end(), entity) == alreadyIn.end();
  };

  if (!translating) {
    // Whether a pose cuts into another model, or deeper into one it already cuts into (by their boxes: sticking out
    // past one side of it at the start, it may not reach further in on that side)
    // What could be in the way, with its box: only those its box reaches are tested triangle by triangle
    std::vector<std::pair<Entity, WorldBox>> others;
    componentManager.forEachComponent<Model>([&](Entity entity, Model &other) {
      const auto *otherTransform = componentManager.tryGet<Transform>(entity);
      if (otherTransform && blocks(entity) && !componentManager.has<Hidden>(entity))
        others.emplace_back(entity, worldBox(resourceSystem.getMesh(other.meshHandle),
                                             transformSystem.calculateModelMatrix(*otherTransform)));
    });
    const auto collidesAt = [&](const Transform &pose) {
      const WorldBox now = boxAt(pose);
      for (const auto &[entity, box] : others)
        if (boxesOverlap(now, box) && touches(pose, entity))
          return true;
      for (const WorldBox &box : alreadyInBoxes)
        for (int axis = 0; axis < 3; ++axis) {
          const bool fromAbove = startBox.max[axis] > box.max[axis] && startBox.min[axis] > box.min[axis];
          const bool fromBelow = startBox.min[axis] < box.min[axis] && startBox.max[axis] < box.max[axis];
          if ((fromAbove && now.min[axis] < startBox.min[axis] - 1e-4f) ||
              (fromBelow && now.max[axis] > startBox.max[axis] + 1e-4f))
            return true;
        }
      return false;
    };

    // Rotation and scale: all or nothing
    if (collidesAt(wanted))
      return false;
    transform = wanted;
    return true;
  }

  // Moving: one axis at a time, each stopped where its triangles first touch another model's, so the rest of the
  // move still happens and the entity slides along what it hits. The whole path is swept: a big (snapped) step
  // cannot jump through a thin wall.
  Transform pose = transform;
  for (int axis = 0; axis < 3; ++axis) {
    glm::vec3 delta(0.0f);
    delta[axis] = wanted.position[axis] - pose.position[axis];
    if (delta[axis] == 0.0f)
      continue;
    float fraction = 1.0f;
    for (Entity part : parts)
      fraction = std::min(fraction, queries.sweep(part, partPose(part, pose), delta, blocks).fraction);

    // Not deeper into what it already cuts into: sticking out past its top (resting on a floor), no further down,
    // and so on for each side. Within it (a room) or across it on this axis there is nothing to sink into.
    const WorldBox here = boxAt(pose);
    for (const WorldBox &box : alreadyInBoxes) {
      const bool inside = here.min[axis] >= box.min[axis] && here.max[axis] <= box.max[axis];
      const bool around = here.min[axis] <= box.min[axis] && here.max[axis] >= box.max[axis];
      if (inside || around)
        continue;
      if ((here.max[axis] > box.max[axis] && delta[axis] < 0.0f) || (here.min[axis] < box.min[axis] && delta[axis] > 0.0f))
        fraction = 0.0f;
    }
    pose.position[axis] += delta[axis] * fraction;
  }
  transform.position = pose.position;
  return true;
}

glm::vec3 EditorUISystem::oneSidedScalePosition(SystemManager &systemManager, const Transform &transform,
                                                const glm::vec3 &newScale, const glm::vec3 &fixedPoint) const {
  // The entity's own axes (unit length): its rotation alone
  Transform rotationOnly = transform;
  rotationOnly.position = glm::vec3(0.0f);
  rotationOnly.scale = glm::vec3(1.0f);
  const glm::mat3 axes(systemManager.getSystem<TransformSystem>().calculateModelMatrix(rotationOnly));
  // The fixed point stays put: position + axes * (scale * point) is the same before and after
  glm::vec3 position = transform.position;
  for (int axis = 0; axis < 3; ++axis)
    position += axes[axis] * ((transform.scale[axis] - newScale[axis]) * fixedPoint[axis]);
  return position;
}

Transform EditorUISystem::resizedTransform(SystemManager &systemManager, ComponentManager &componentManager,
                                          float offset) const {
  Transform result = m_resize.start;
  const int axis = m_resize.axis;
  const float localSize = m_resize.high[axis] - m_resize.low[axis];
  if (axis < 0 || localSize <= 0.0f)
    return result;
  // The face moves `offset` outward: the size along the axis changes by that much, at least a sliver remaining
  const float startSize = localSize * m_resize.start.scale[axis];
  if (std::abs(startSize) < 1e-6f) // flattened: no size to grow from
    return result;
  const float size = std::max(startSize + offset, 0.01f);
  glm::vec3 scale = m_resize.start.scale;
  scale[axis] = m_resize.start.scale[axis] * size / startSize;
  result.scale = scale;
  // The opposite face stays: the low one when dragging the high face, and the other way round
  result.position = oneSidedScalePosition(systemManager, m_resize.start, scale,
                                          m_resize.side > 0.0f ? m_resize.low : m_resize.high);
  return result;
}

void EditorUISystem::renderResizeHandles(SystemManager &systemManager, ComponentManager &componentManager,
                                         Transform &transform, const glm::mat4 &view, const glm::mat4 &projection) {
  ImGuiIO &io = ImGui::GetIO();
  // The faces of what scales with it: its model and those below it (a character selected by its root), not the
  // capsule, which keeps its size. Kept from the start while a face is dragged.
  glm::vec3 low = m_resize.low, high = m_resize.high;
  const bool boxed = m_resize.axis >= 0 || hierarchyBounds(systemManager, componentManager, m_gizmoEntity, low, high, false);
  if (!boxed || m_viewRect.z <= 0.0f || m_viewRect.w <= 0.0f) {
    m_resize.axis = -1;
    m_resizeHovered = false;
    return;
  }
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const glm::mat4 toWorld = transformSystem.calculateModelMatrix(transform);
  const glm::mat4 toClip = projection * view;
  const glm::vec3 center = (low + high) * 0.5f;
  Transform rotationOnly = transform;
  rotationOnly.position = glm::vec3(0.0f);
  rotationOnly.scale = glm::vec3(1.0f);
  const glm::mat3 axes(transformSystem.calculateModelMatrix(rotationOnly));

  auto toScreen = [&](const glm::vec3 &world, ImVec2 &screen) {
    const glm::vec4 clip = toClip * glm::vec4(world, 1.0f);
    if (clip.w <= 0.01f)
      return false;
    screen = fromClip(clip);
    return true;
  };

  // The six handles: each face's center, the cursor's nearest one within reach
  constexpr float kRadius = 7.0f;
  struct Handle {
    int axis;
    float side;
    glm::vec3 world;
    ImVec2 screen;
  };
  std::vector<Handle> handles;
  int hovered = -1;
  float hoveredDistance = kRadius + 3.0f;
  for (int axis = 0; axis < 3; ++axis)
    for (float side : {1.0f, -1.0f}) {
      glm::vec3 local = center;
      local[axis] = side > 0.0f ? high[axis] : low[axis];
      Handle handle{axis, side, glm::vec3(toWorld * glm::vec4(local, 1.0f)), ImVec2()};
      if (!toScreen(handle.world, handle.screen))
        continue;
      const float distance = std::hypot(io.MousePos.x - handle.screen.x, io.MousePos.y - handle.screen.y);
      if (distance < hoveredDistance && !mouseOnPanels()) {
        hoveredDistance = distance;
        hovered = static_cast<int>(handles.size());
      }
      handles.push_back(handle);
    }
  m_resizeHovered = hovered >= 0;

  // Grab
  if (m_resize.axis < 0 && hovered >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    m_resize.axis = handles[hovered].axis;
    m_resize.side = handles[hovered].side;
    m_resize.start = transform;
    m_resize.faceStart = handles[hovered].world;
    m_resize.direction = glm::normalize(axes[m_resize.axis] * m_resize.side);
    m_resize.applied = 0.0f;
    m_resize.low = low;
    m_resize.high = high;
    systemManager.getSystem<CameraSystem>().editorTookCamera();
  }

  // Drag: the face follows the point of its line nearest to the cursor's ray
  if (m_resize.axis >= 0) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      m_resize.axis = -1;
    } else {
      const glm::vec2 ndc = toNdc(io.MousePos);
      const glm::mat4 inverse = glm::inverse(toClip);
      glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
      nearPoint /= nearPoint.w;
      farPoint /= farPoint.w;
      const glm::vec3 rayOrigin(nearPoint), rayDir = glm::normalize(glm::vec3(farPoint - nearPoint));
      // Closest points of the face's line (faceStart + direction * t) and the ray
      const glm::vec3 w0 = m_resize.faceStart - rayOrigin;
      const float b = glm::dot(m_resize.direction, rayDir), d = glm::dot(m_resize.direction, w0),
                  e = glm::dot(rayDir, w0);
      const float denominator = 1.0f - b * b;
      if (denominator > 1e-4f) { // not looking straight along the line
        float offset = (b * e - d) / denominator;
        if (m_gizmoSnap || io.KeyCtrl)
          offset = std::round(offset / 0.5f) * 0.5f;
        Transform wanted = resizedTransform(systemManager, componentManager, offset);
        Transform result = transform;
        if (applyGizmoChange(systemManager, componentManager, result, wanted, false)) {
          m_resize.applied = offset;
        } else {
          // Solid refused it: grow as far as it fits between where it is and where the cursor wants it
          float fits = m_resize.applied, blocked = offset;
          for (int step = 0; step < 12; ++step) {
            const float middle = (fits + blocked) * 0.5f;
            Transform candidate = transform;
            if (applyGizmoChange(systemManager, componentManager, candidate,
                                 resizedTransform(systemManager, componentManager, middle), false))
              fits = middle;
            else
              blocked = middle;
          }
          m_resize.applied = fits;
          result = resizedTransform(systemManager, componentManager, fits);
        }
        transform = result;
      }
    }
  }

  // Drawn last, at the faces as they are now
  ImDrawList *drawList = ImGui::GetBackgroundDrawList();
  const ImU32 colors[3] = {IM_COL32(230, 70, 70, 255), IM_COL32(80, 200, 90, 255), IM_COL32(70, 120, 240, 255)};
  for (size_t i = 0; i < handles.size(); ++i) {
    const Handle &handle = handles[i];
    const bool active = m_resize.axis == handle.axis && m_resize.side == handle.side;
    ImVec2 screen = handle.screen;
    if (active) { // the dragged face has moved since the handles were placed
      glm::vec3 local = center;
      local[handle.axis] = handle.side > 0.0f ? high[handle.axis] : low[handle.axis];
      toScreen(glm::vec3(transformSystem.calculateModelMatrix(transform) * glm::vec4(local, 1.0f)), screen);
    }
    drawList->AddCircleFilled(screen, kRadius, colors[handle.axis]);
    if (active || static_cast<int>(i) == hovered)
      drawList->AddCircle(screen, kRadius + 2.5f, IM_COL32(255, 255, 255, 230), 0, 2.0f);
  }
}

glm::vec3 EditorUISystem::snappedRotation(const glm::quat &dragged) const {
  // A turn that changed one angle only (about the world's up: the heading, whatever the entity's tilt; or one axis of
  // an entity that is not tilted otherwise) puts that angle on the 15 degree steps: a crate at 7 degrees goes to 0 or
  // 15, not 22. Wrapped, so 179 to -179 is a change of 2.
  const glm::vec3 angles = eulerOf(dragged);
  int changed = -1, count = 0;
  for (int axis = 0; axis < 3; ++axis) {
    const float difference = std::remainder(angles[axis] - m_dragStartAngles[axis], 360.0f);
    if (std::abs(difference) > 1e-3f) {
      changed = axis;
      ++count;
    }
  }
  if (count == 0)
    return m_dragStartAngles;
  if (count == 1) {
    glm::vec3 snapped = angles;
    snapped[changed] = std::round(angles[changed] / kSnapAngle) * kSnapAngle;
    if (snapped[changed] == 0.0f || std::abs(snapped[changed]) == 360.0f)
      snapped[changed] = 0.0f;
    return snapped;
  }
  // A turn that moved several angles at once (a ring tilted with the entity): rounding each would not be the turn the
  // ring made, so the turn itself goes to 15 degree steps, around its own axis, from where the drag started
  const glm::quat turn = glm::normalize(dragged * glm::inverse(m_dragStartRotation));
  const float angle = 2.0f * std::acos(std::clamp(std::abs(turn.w), 0.0f, 1.0f));
  if (angle < 1e-5f)
    return m_dragStartAngles;
  const glm::vec3 axis = glm::normalize(glm::vec3(turn.x, turn.y, turn.z) * (turn.w < 0.0f ? -1.0f : 1.0f));
  const float stepped = glm::radians(std::round(glm::degrees(angle) / kSnapAngle) * kSnapAngle);
  return eulerOf(glm::angleAxis(stepped, axis) * m_dragStartRotation);
}

// The box of what an entity is, in its own frame before its scale: its model, the models of everything below it (a
// character's mesh, its sword) and a CharacterController's capsule, which is what stands on the ground. False when
// there is none of those.
bool EditorUISystem::hierarchyBounds(SystemManager &systemManager, ComponentManager &componentManager, Entity root,
                                     glm::vec3 &boundsMin, glm::vec3 &boundsMax, bool withCapsule) const {
  const Transform *rootTransform = componentManager.tryGet<Transform>(root);
  if (!rootTransform)
    return false;
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const glm::mat4 toLocal = glm::inverse(transformSystem.calculateModelMatrix(*rootTransform));
  boundsMin = glm::vec3(std::numeric_limits<float>::max());
  boundsMax = glm::vec3(-std::numeric_limits<float>::max());
  bool any = false;
  const auto add = [&](const glm::vec3 &point) {
    boundsMin = glm::min(boundsMin, point);
    boundsMax = glm::max(boundsMax, point);
    any = true;
  };
  componentManager.forEachComponent<Model>([&](Entity entity, Model &model) {
    const Transform *transform = componentManager.tryGet<Transform>(entity);
    if (!isHierarchyPart(componentManager, transformSystem, entity, root))
      return;
    const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
    const glm::vec3 low = mesh.getBoundsMin(), high = mesh.getBoundsMax();
    if (entity == root) { // its own: exactly the mesh's box
      add(low);
      add(high);
      return;
    }
    const glm::mat4 toRoot = toLocal * transformSystem.calculateModelMatrix(*transform);
    for (int corner = 0; corner < 8; ++corner)
      add(glm::vec3(toRoot * glm::vec4(corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y,
                                       corner & 4 ? high.z : low.z, 1.0f)));
  });
  if (const CharacterController *controller = withCapsule ? componentManager.tryGet<CharacterController>(root) : nullptr) {
    // Upright, around the origin, as big as the scale makes it (characterCapsule)
    const CharacterCapsule capsule = characterCapsule(*controller, rootTransform->scale);
    const glm::vec3 half(capsule.radius, capsule.height * 0.5f, capsule.radius);
    const glm::vec3 scale = glm::max(glm::abs(rootTransform->scale), glm::vec3(1e-4f));
    add(-half / scale);
    add(half / scale);
  }
  return any;
}

bool EditorUISystem::alignToSurface(SystemManager &systemManager, ComponentManager &componentManager,
                                    Transform &transform, bool snapped, const glm::vec3 &grab) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  const ImGuiIO &io = ImGui::GetIO();
  glm::vec3 boundsMin, boundsMax; // the whole of it: a character selected by its root rests on its feet
  if (!camera || m_viewRect.z <= 0.0f || m_viewRect.w <= 0.0f)
    return false;
  // Without a model (a light, an empty, a sound) its origin goes on the surface, and it keeps its rotation; a picture
  // (Decal) lies on it
  const bool picture = componentManager.has<Decal>(m_gizmoEntity);
  const bool point = picture || !hierarchyBounds(systemManager, componentManager, m_gizmoEntity, boundsMin, boundsMax);
  if (point)
    boundsMin = boundsMax = glm::vec3(0.0f);

  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  const glm::mat4 viewProjection = cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera);
  const glm::vec2 mouse(io.MousePos.x, io.MousePos.y);

  // The cursor's ray
  const glm::vec2 ndc = toNdc(io.MousePos);
  const glm::mat4 inverse = glm::inverse(viewProjection);
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  const glm::vec3 origin(nearPoint);
  const glm::vec3 direction = glm::normalize(glm::vec3(farPoint - nearPoint));

  // Surfaces of anything but what is being moved: the entity, the other selected ones, and their children (a
  // prefab's parts), which it would otherwise climb onto
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  const auto other = [&](Entity entity) {
    for (int guard = 0; guard < 256 && entity != -1; ++guard) {
      if (entity == m_gizmoEntity || isSelected(entity))
        return false;
      entity = transformSystem.getParent(componentManager, entity);
    }
    return true;
  };
  const ModelQueries queries(componentManager, resourceSystem, transformSystem);
  const auto hit = queries.raycast(origin, direction, std::numeric_limits<float>::max(), other);
  if (!hit)
    return false;
  const glm::vec3 normal = hit->normal;

  // R and T while dragging (not while a text field has the keyboard). R turns it 90 degrees around the surface's
  // normal; T, without Tilt, tips it 90 degrees around the surface axis nearest the camera's right.
  if (!io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
      if (m_gizmoAlignTilt)
        m_alignHeading += 90.0f;
      else
        m_alignRotation = glm::angleAxis(glm::radians(90.0f), normal) * m_alignRotation;
      m_alignTurned = true;
    }
    if (!m_gizmoAlignTilt && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
      const glm::vec3 right(glm::inverse(cameraSystem.getViewMatrix(*camera))[0]);
      const glm::vec3 axis = right - normal * glm::dot(right, normal);
      if (glm::length(axis) > 1e-4f) {
        m_alignRotation = glm::angleAxis(glm::radians(90.0f), glm::normalize(axis)) * m_alignRotation;
        m_alignTurned = true;
      }
    }
  }

  // Tilt: its up (+Y) along the surface's normal, keeping the heading it had when the drag started (to 15 degrees
  // when snapping: the rotation around the normal). Otherwise the rotation it has, which only R and T change.
  glm::quat rotation = m_alignRotation;
  if (m_gizmoAlignTilt) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float headingDegrees = snapped ? std::round(m_alignHeading / kSnapAngle) * kSnapAngle : m_alignHeading;
    rotation = picture ? surfacePlacement::pictureRotation(normal, headingDegrees)
                       : glm::rotation(up, normal) * glm::angleAxis(glm::radians(headingDegrees), up);
  }

  // The gizmo's center (the origin) stays under the cursor: on the cursor's ray, as high above the surface it points
  // at as the entity's base is below its origin, while that surface is under the center. Whether it can be is decided
  // when the cursor comes onto a surface (with a ray not along it). On one too small for it (a pillar's top or a head seen from low, where the
  // held center is in front of it), or with the ray running along the surface, the entity follows the spot pointed at
  // instead, its origin over it, so it moves freely there. Near the edge of a surface it holds on, it is slid back
  // towards that spot, the least that puts the center over the surface again: it always rests on the surface you
  // point at, without jumping.
  const float height = surfacePlacement::supportDistance(boundsMin, boundsMax, transform.scale, rotation, normal);
  // The grabbed spot as the entity will rest (its own frame turned by that rotation); zero for the gizmo's center
  const glm::vec3 grabbed = rotation * grab;
  const glm::vec3 grabbedAlong = normal * glm::dot(grabbed, normal);
  constexpr float kLift = 0.01f; // the ray down starts a little above the center, for an entity whose base is it
  const auto onSurface = [&](const glm::vec3 &at) {
    const auto below = queries.raycast(at + normal * kLift, -normal, std::numeric_limits<float>::max(), other);
    // The surface pointed at, or another in its plane (a floor of several tiles)
    return below && glm::dot(below->normal, normal) > 0.99f &&
           std::abs(below->distance - kLift - height) < 0.01f + 0.01f * height;
  };
  glm::vec3 center;
  const bool canHold = surfacePlacement::grabbedOrigin(origin, direction, hit->point, normal, height, grabbed, center);
  if (canHold && hit->entity != m_alignSurface) { // with the ray along the surface, decided once it is not
    m_alignSurface = hit->entity;
    m_alignHeld = onSurface(center);
  }
  const glm::vec3 overHit = hit->point + normal * height - (grabbed - grabbedAlong); // the grabbed spot over the hit
  glm::vec3 position =
      canHold && m_alignHeld ? surfacePlacement::slideToSupport(center, overHit, onSurface) : overHit;
  if ((m_gizmoAlignTilt && (picture || !point)) || m_alignTurned)
    transform.rotation = eulerOf(rotation);

  // When snapping, the spot under its origin goes to the grid of the model it rests on, and the origin follows
  if (snapped) {
    glm::quat frameRotation(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 frameOrigin(0.0f);
    if (const Transform *surface = componentManager.tryGet<Transform>(hit->entity)) {
      const glm::mat4 world = transformSystem.calculateModelMatrix(*surface);
      frameRotation = glm::quat_cast(glm::mat3(glm::normalize(glm::vec3(world[0])), glm::normalize(glm::vec3(world[1])),
                                               glm::normalize(glm::vec3(world[2]))));
      frameOrigin = glm::vec3(world[3]);
    }
    position = surfacePlacement::snapInFrame(position - normal * height, normal, frameRotation, frameOrigin, kSnapStep) +
               normal * height;
  }
  transform.position = position;
  return true;
}

// No surface under the cursor: the grabbed spot goes where the cursor's ray meets the plane facing the camera through
// where the spot was
void EditorUISystem::moveGrabFreely(SystemManager &systemManager, ComponentManager &componentManager,
                                    Transform &transform, const glm::vec3 &point, const glm::vec3 &local, bool level,
                                    bool snapped) {
  auto &cameraSystem = systemManager.getSystem<CameraSystem>();
  const Entity cameraEntity = cameraSystem.getActiveCamera();
  const Camera *camera = cameraEntity != -1 ? componentManager.tryGet<Camera>(cameraEntity) : nullptr;
  if (!camera || m_viewRect.z <= 0.0f || m_viewRect.w <= 0.0f)
    return;
  const glm::mat4 cameraToWorld = glm::inverse(cameraSystem.getViewMatrix(*camera));
  const glm::vec3 forward = -glm::normalize(glm::vec3(cameraToWorld[2]));
  const glm::mat4 inverse = glm::inverse(cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera));
  const glm::vec2 ndc = toNdc(ImGui::GetIO().MousePos);
  glm::vec4 nearPoint = inverse * glm::vec4(ndc, -1.0f, 1.0f), farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
  nearPoint /= nearPoint.w;
  farPoint /= farPoint.w;
  const glm::vec3 origin(nearPoint), direction = glm::normalize(glm::vec3(farPoint - nearPoint));
  // The plane's normal: up for a level move, which never changes the height: past that plane's horizon (the ray never
  // meets it in front) or absurdly far along it, the entity just stays where it was
  const glm::vec3 normal = level ? glm::vec3(0.0f, 1.0f, 0.0f) : forward;
  const float facing = glm::dot(direction, normal);
  if (std::abs(facing) < 1e-4f)
    return;
  const float along = glm::dot(point - origin, normal) / facing;
  constexpr float kFarthest = 500.0f;
  if (along <= 0.0f || along > kFarthest)
    return;
  transform.position = origin + direction * along - rotationOf(transform) * local;
  if (snapped) // onto the grid, like the gizmo's snapped moves
    transform.position = glm::round(transform.position / kSnapStep) * kSnapStep;
}

namespace {
std::string displayName(ComponentManager &componentManager, Entity entity) {
  const Name *name = componentManager.tryGet<Name>(entity);
  return name && !name->name.empty() ? name->name : "Entity " + std::to_string(entity);
}
} // namespace

// Whether the Explorer may give `child` the parent `parent` (-1: none), with the reason in the status bar if not
bool EditorUISystem::reparentAllowed(Engine &engine, Entity child, Entity parent) {
  if (engine.isTesting()) {
    setStatus("The scene is not edited while playing: Stop first", true);
    return false;
  }
  if (const PrefabPart *part = engine.tryGet<PrefabPart>(child)) {
    if (!engine.has<PrefabInstance>(child) || part->outer != -1) {
      setStatus("A part of a prefab instance cannot be moved alone: move the instance root", true);
      return false;
    }
  }
  if (parent != -1) {
    const EntityManager &entities = engine.getEntityManager();
    if ((entities.sceneOf(child) == -1) != (entities.sceneOf(parent) == -1)) {
      setStatus("Running entities and scene entities cannot be parented to each other", true);
      return false;
    }
  }
  return true;
}

void EditorUISystem::dragToParent(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                                  Entity entity, const std::string &label) {
  // Drag an entity onto another to make it a child of it
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("ENTITY", &entity, sizeof(Entity));
    ImGui::Text("Attach %s to...", displayName(componentManager, entity).c_str());
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY")) {
      const Entity dragged = *static_cast<const Entity *>(payload->Data);
      if (dragged != entity && reparentAllowed(engine, dragged, entity))
        systemManager.getSystem<TransformSystem>().setParent(componentManager, dragged, entity);
    }
    // A script, sound, model or animator from the asset browser goes onto the entity
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data) {
      const std::string path = static_cast<const char *>(asset->Data);
      const AssetBrowser::Kind kind = AssetBrowser::classify(path);
      if ((kind == AssetBrowser::Kind::Script || kind == AssetBrowser::Kind::Sound ||
           kind == AssetBrowser::Kind::Model || kind == AssetBrowser::Kind::Animator) &&
          ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
        engine.beginCheckpoint();
        assignAssetToEntity(engine, componentManager, entity, path);
        engine.endCheckpoint();
        selectOnly(entity);
      }
    }
    ImGui::EndDragDropTarget();
  }
  (void)label;
}

std::vector<Entity> EditorUISystem::environmentGroup(Engine &engine, const std::function<bool(Entity)> &hasChildren) {
  ComponentManager &components = engine.getComponentManager();
  const EntityManager &entities = engine.getEntityManager();
  auto &transforms = engine.getSystemManager().getSystem<TransformSystem>();
  std::vector<Entity> group;
  auto consider = [&](Entity entity) {
    if (std::find(group.begin(), group.end(), entity) != group.end() || !entities.isAlive(entity) ||
        entities.sceneOf(entity) != entities.activeScene() || components.has<Model>(entity))
      return;
    const Entity parent = transforms.getParent(components, entity);
    if ((parent != -1 && entities.isAlive(parent)) ||
        (hasChildren ? hasChildren(entity) : !transforms.getChildren(components, entity).empty()))
      return;
    group.push_back(entity);
  };
  components.forEachComponent<Skybox>([&](Entity entity, Skybox &) { consider(entity); });
  components.forEachComponent<Light>([&](Entity entity, Light &light) {
    if (light.type == LightType::Directional)
      consider(entity);
  });
  std::sort(group.begin(), group.end());
  return group;
}

void EditorUISystem::setSceneFilter(const std::string &text) {
  std::snprintf(m_sceneFilter, sizeof(m_sceneFilter), "%s", text.c_str());
}

void EditorUISystem::renderHierarchy(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager) {
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  auto &serializer = systemManager.getSystem<SceneSerializer>();

  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##sceneSearch", "Search (name, t:Light, tag:enemy)", m_sceneFilter, sizeof(m_sceneFilter));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Words match the name; t:Model, t:Light, t:Script... match a component; tag:enemy a tag.\n"
                      "Every term must match. A search shows a flat list.");
  const sceneFilter::Query query = sceneFilter::parse(m_sceneFilter);

  // The list fills the panel (it is all there is); the empty space at its bottom is where a drop detaches
  ImGui::BeginChild("Hierarchy", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, ui(120.0f))),
                    ImGuiChildFlags_Borders);

  // Every entity of the scene, in creation order. Nothing is left out: Hidden only turns the entity's drawing off, and
  // the editor keeps no entities of its own.
  std::vector<Entity> all(engine.getEntityManager().entities().begin(), engine.getEntityManager().entities().end());
  std::sort(all.begin(), all.end());

  // The rows as drawn, for Shift+click ranges; the range is made once they all are
  std::vector<Entity> visible;
  Entity rangeTarget = -1;

  // The tag in front of the name: what the entity is, as the old per-type lists said
  auto isSun = [&](Entity entity) {
    const Light *light = componentManager.tryGet<Light>(entity);
    return light && light->type == LightType::Directional;
  };
  auto iconOf = [&](Entity entity) -> const char * {
    if (isSun(entity))
      return "[Sun] "; // before [M]: a sun with a model is still found as the sun
    if (componentManager.has<Skybox>(entity))
      return "[Sky] ";
    if (componentManager.has<Model>(entity))
      return "[M] ";
    if (componentManager.has<Light>(entity))
      return "[L] ";
    if (componentManager.has<Camera>(entity))
      return "[C] ";
    if (componentManager.has<ParticleEmitter>(entity))
      return "[FX] "; // [P] is a prefab's
    return "";
  };
  // "[P] " on a prefab instance's root, "[P door] " on a nested one (it names its own prefab)
  auto prefabMark = [&](Entity entity) -> std::string {
    const PrefabInstance *instance = componentManager.tryGet<PrefabInstance>(entity);
    if (!instance)
      return "";
    return serializer.enclosingInstance(entity) != -1
               ? "[P " + std::filesystem::path(instance->path).stem().string() + "] "
               : "[P] ";
  };

  // After the name: which sun casts the sun shadow, and a second sky of the active scene, which does nothing
  const EntityManager &entityList = engine.getEntityManager();
  const Entity shadowSun = systemManager.getSystem<LightSystem>().shadowSun(componentManager, &entityList);
  const Entity usedSky = findSceneSkyEntity(componentManager, &entityList, true);
  auto markOf = [&](Entity entity) -> const char * {
    if (entity == shadowSun)
      return "  (shadows)";
    if (const Light *light = componentManager.tryGet<Light>(entity); light && light->type == LightType::Directional &&
                                                                        light->castShadows && shadowSun != -1 &&
                                                                        !entityList.isAreaEntity(entity))
      return "  (shadow unused)"; // one sun casts the shadow at a time
    if (componentManager.has<Skybox>(entity) && entity != usedSky && entityList.sceneOf(entity) == entityList.activeScene())
      return "  (ignored)";
    return "";
  };

  const bool scroll = m_scrollToSelection;
  if (query.empty()) {
    // Children by parent, built once for the frame (asking the TransformSystem per row would be quadratic)
    std::unordered_map<Entity, std::vector<Entity>> children;
    std::vector<Entity> roots;
    for (Entity entity : all) {
      const Entity parent = transformSystem.getParent(componentManager, entity);
      if (parent == -1 || !engine.getEntityManager().isAlive(parent))
        roots.push_back(entity);
      else
        children[parent].push_back(entity);
    }
    // The way to the selected entity opens when a click elsewhere selected it
    std::unordered_set<Entity> openPath;
    if (scroll && selectedEntity != -1)
      for (Entity up = transformSystem.getParent(componentManager, selectedEntity); up != -1 && openPath.size() < 256;
           up = transformSystem.getParent(componentManager, up))
        openPath.insert(up);
    // In a big scene the roots start closed, or the list would open with thousands of rows
    const bool bigScene = all.size() > 200;

    std::function<void(Entity, int)> node = [&](Entity entity, int depth) {
      static const std::vector<Entity> none;
      const auto found = children.find(entity);
      const std::vector<Entity> &kids = found == children.end() ? none : found->second;
      ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
      if (!(bigScene && depth == 0))
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
      if (kids.empty())
        flags |= ImGuiTreeNodeFlags_Leaf;
      if (isSelected(entity))
        flags |= ImGuiTreeNodeFlags_Selected;
      // Linked prefab instances: blue, the root marked
      const bool linked = serializer.instanceRoot(entity) != -1;
      const std::string label = std::string(iconOf(entity)) + prefabMark(entity) + displayName(componentManager, entity) +
                                markOf(entity) + "##tree" + std::to_string(entity);
      visible.push_back(entity);
      if (openPath.count(entity))
        ImGui::SetNextItemOpen(true);
      // What the game created is dimmed (and wins over the prefab blue): it is not saved and Stop discards it
      const bool runtime = engine.isRuntime(entity);
      if (runtime)
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      else if (linked)
        ImGui::PushStyleColor(ImGuiCol_Text, kPrefabLinkColor);
      if (m_renamingEntity == entity) {
        if (runtime || linked)
          ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(-1.0f);
        if (m_renameFocus) {
          ImGui::SetKeyboardFocusHere();
          m_renameFocus = false;
        }
        const bool submitted =
            ImGui::InputText("##inlineRename", m_renameBuf, sizeof(m_renameBuf),
                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (submitted || (!cancelled && ImGui::IsItemDeactivatedAfterEdit())) {
          const std::string newName(m_renameBuf);
          if (!newName.empty()) {
            engine.beginCheckpoint();
            if (Name *n = componentManager.tryGet<Name>(entity))
              n->name = newName;
            else
              componentManager.addInPlace<Name>(entity, newName);
            engine.endCheckpoint();
          }
          m_renamingEntity = -1;
        } else if (cancelled || ImGui::IsItemDeactivated()) {
          m_renamingEntity = -1;
        }
        if (openPath.count(entity) && !kids.empty()) {
          for (Entity child : kids)
            node(child, depth + 1);
        }
        return;
      }
      const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
      if (runtime || linked)
        ImGui::PopStyleColor();
      if (runtime && ImGui::IsItemHovered())
        ImGui::SetTooltip("Created by the game: not saved, gone on Stop");
      if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
          rangeTarget = entity;
        else
          clickInList(entity, visible, false);
      }
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
        focusEntity(engine, systemManager, componentManager, entity);
      if (scroll && selectedEntity == entity)
        ImGui::SetScrollHereY();
      dragToParent(engine, systemManager, componentManager, entity, label);
      entityContextMenu(engine, systemManager, componentManager, entity);
      if (open) {
        if (depth < 64)
          for (Entity child : kids)
            node(child, depth + 1);
        ImGui::TreePop();
      }
    };
    // Explorer layout: Game -> Scene (Environment + embedded entities + Areas) -> Running (N)
    const EntityManager &entities = engine.getEntityManager();
    const bool testing = engine.isTesting();
    const auto &scenes = entities.scenes();

    // 1. Game layer (only when the project has one)
    if (const EntityManager::Scene *game = entities.gameScene()) {
      const bool gameDirty = engine.isSceneDirty(game->path);
      const std::string gameName =
          game->path.empty() ? std::string("game.json") : std::filesystem::path(game->path).filename().string();
      const std::string gameLabel =
          "Game  (" + gameName + ")" + (gameDirty ? "  *" : "") + "##gameLayer";
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.88f, 1.0f, 1.0f));
      const bool gameOpen =
          ImGui::TreeNodeEx(gameLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                                   ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Framed);
      ImGui::PopStyleColor();
      if (ImGui::BeginPopupContextItem("##gameLayerMenu")) {
        if (ImGui::BeginMenu("Add Entity", !testing && !game->path.empty())) {
          renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, game->path);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save", nullptr, false, !testing && !game->path.empty()))
          engine.saveOpenScene(game->path);
        const std::string prefix(EngineConfig::ASSETS_PREFIX);
        const bool inAssets = game->path.compare(0, prefix.size(), prefix) == 0;
        if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
          m_assets.reveal(game->path.substr(prefix.size()));
          m_assetsOpenRequest = true;
        }
        ImGui::EndPopup();
      }
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
          if (!testing)
            moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data), game->path);
        ImGui::EndDragDropTarget();
      }
      if (gameOpen) {
        bool any = false;
        for (Entity root : roots)
          if (entities.sceneOf(root) == game->id) {
            any = true;
            node(root, 0);
          }
        if (!any)
          ImGui::TextDisabled("  (empty)");
        ImGui::TreePop();
      }
    }

    // 2. Active Scene (Environment + embedded entities + Areas)
    const EntityManager::Scene *activeScene = entities.findScene(entities.activeScene());
    if (activeScene) {
      const bool sceneDirty = engine.isSceneDirty(activeScene->path);
      const std::string sceneStem = activeScene->path.empty()
                                        ? std::string("untitled")
                                        : std::filesystem::path(activeScene->path).stem().string();
      const std::string sceneLabel =
          "Scene: " + sceneStem + (sceneDirty ? "  *" : "") + "##scene" + std::to_string(activeScene->id);
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.4f, 1.0f));
      const bool sceneOpen = ImGui::TreeNodeEx(
          sceneLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                                  ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Framed |
                                  (m_selectedSceneId == activeScene->id ? ImGuiTreeNodeFlags_Selected : 0));
      ImGui::PopStyleColor();
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
        selectScene(activeScene->id);
      if (ImGui::BeginPopupContextItem("##activeSceneMenu")) {
        if (ImGui::BeginMenu("Add Entity", !testing)) {
          renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, activeScene->path);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Area", nullptr, false, !testing))
          createNewArea(engine, systemManager, componentManager);
        if (ImGui::BeginMenu("Add Scene as Area", !testing)) {
          bool any = false;
          for (const std::string &candidate : engine.getSceneSerializer().listScenes(EngineConfig::SCENES_DIR)) {
            if (SceneSerializer::sceneKey(candidate) == activeScene->key)
              continue;
            const std::string ckey = SceneSerializer::sceneKey(candidate);
            const bool already = std::any_of(activeScene->world.areas.begin(), activeScene->world.areas.end(),
                                             [&](const SceneArea &a) { return SceneSerializer::sceneKey(a.scene) == ckey; });
            if (already)
              continue;
            any = true;
            if (ImGui::MenuItem(std::filesystem::path(candidate).filename().string().c_str()))
              addSceneArea(engine, systemManager, componentManager, candidate);
          }
          if (!any)
            ImGui::TextDisabled("No scene available");
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (activeScene->path.empty()) {
          if (ImGui::MenuItem("Save As...", nullptr, false, !testing))
            openSaveAs();
        } else if (ImGui::MenuItem("Save", nullptr, false, !testing)) {
          if (engine.saveOpenScene(activeScene->path))
            rememberScene(activeScene->path);
        }
        if (ImGui::MenuItem("Rename", "Enter", false, !testing && !activeScene->path.empty()))
          openRenameScene(activeScene->path);
        if (ImGui::MenuItem("Duplicate...", nullptr, false, !testing && !activeScene->path.empty()))
          openDuplicateScene(activeScene->path);
        const std::string prefix(EngineConfig::ASSETS_PREFIX);
        const bool inAssets = activeScene->path.compare(0, prefix.size(), prefix) == 0;
        if (ImGui::MenuItem("Show in Assets", nullptr, false, inAssets)) {
          m_assets.reveal(activeScene->path.substr(prefix.size()));
          m_assetsOpenRequest = true;
        }
        ImGui::EndPopup();
      }
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
          if (!testing)
            moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data), activeScene->path);
        const ImGuiPayload *asset = ImGui::GetDragDropPayload();
        if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
            AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Scene)
          if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
            addSceneArea(engine, systemManager, componentManager,
                         std::string(EngineConfig::ASSETS_PREFIX) + static_cast<const char *>(payload->Data));
        ImGui::EndDragDropTarget();
      }

      if (sceneOpen) {
        // Environment: a group the list makes, not an entity. It holds the active scene's roots that are only a sky or
        // a sun (no Model, no children); a sun with a model, or one under another entity, stays where it is, marked
        // [Sun]. Clicking the row opens the Environment panel, which edits the sky and every sun either way.
        const std::vector<Entity> environment =
            environmentGroup(engine, [&](Entity entity) { return children.count(entity) > 0; });
        ImGuiTreeNodeFlags envFlags =
            ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (environment.empty())
          envFlags |= ImGuiTreeNodeFlags_Leaf;
        if (m_environmentSelected)
          envFlags |= ImGuiTreeNodeFlags_Selected;
        if (scroll && selectedEntity != -1 &&
            std::find(environment.begin(), environment.end(), selectedEntity) != environment.end())
          ImGui::SetNextItemOpen(true);
        const bool envOpen = ImGui::TreeNodeEx("Environment##sceneEnv", envFlags);
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
          selectEnvironment();
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("The scene's sky and suns. Click to edit them together.");
        if (envOpen) {
          for (Entity member : environment)
            node(member, 1);
          ImGui::TreePop();
        }

        // Embedded entities of the active scene
        for (Entity root : roots)
          if (entities.sceneOf(root) == activeScene->id &&
              std::find(environment.begin(), environment.end(), root) == environment.end())
            node(root, 0);

        // Listed Areas of the active scene
        std::unordered_set<std::string> listedKeys;
        const std::vector<SceneArea> &sceneAreas = activeScene->world.areas;
        for (size_t i = 0; i < sceneAreas.size(); ++i) {
          const SceneArea &area = sceneAreas[i];
          const std::string akey = SceneSerializer::sceneKey(area.scene);
          listedKeys.insert(akey);
          const int openId = entities.findSceneByKey(akey);
          const bool loaded = openId != -1;
          const bool pinned = engine.isStreamingAreaPinned(area.scene);
          const bool dirty = loaded && engine.isSceneDirty(area.scene);
          const std::string stem = std::filesystem::path(area.scene).stem().string();
          std::string label = "Area: " + stem + "   " + areaLoadModeName(area.load) +
                              (loaded ? "   [loaded]" : "   [unloaded]") + (pinned ? " [pin]" : "") +
                              (dirty ? " *" : "") + "##area" + std::to_string(i);
          const bool selected = m_selectedSceneArea == static_cast<int>(i);

          auto areaContextMenu = [&]() {
            if (ImGui::BeginPopupContextItem(("##areaCtx" + std::to_string(i)).c_str())) {
              if (loaded) {
                const EntityManager::Scene *areaScene = entities.findScene(openId);
                if (ImGui::BeginMenu("Add Entity", !testing && areaScene && !areaScene->path.empty())) {
                  renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, areaScene->path);
                  ImGui::EndMenu();
                }
                ImGui::Separator();
              }
              if (!loaded && ImGui::MenuItem("Load", nullptr, false, !testing))
                loadAndPinArea(engine, area.scene);
              if (loaded && ImGui::MenuItem("Unload", nullptr, false, !testing)) {
                setAreaPinned(engine, area.scene, false);
                requestScene(engine, SceneAction::Kind::Unload, area.scene);
              }
              if (ImGui::MenuItem(pinned ? "Unpin" : "Pin", nullptr, false, !testing))
                setAreaPinned(engine, area.scene, !pinned);
              if (ImGui::MenuItem("Edit Alone", nullptr, false, !testing)) {
                m_editingAreaParent = sceneStem;
                requestScene(engine, SceneAction::Kind::Open, area.scene);
              }
              ImGui::Separator();
              if (ImGui::MenuItem("Rename", "Enter", false, !testing))
                openRenameScene(area.scene);
              if (ImGui::MenuItem("Delete", "Del", false, !testing))
                m_areaToDelete = area.scene;
              if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Takes the area out of the scene; its file stays");
              ImGui::EndPopup();
            }
          };

          if (loaded) {
            const bool areaOpen =
                ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                     (selected ? ImGuiTreeNodeFlags_Selected : 0));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
              selectSceneArea(static_cast<int>(i));
            areaContextMenu();
            if (ImGui::BeginDragDropTarget()) {
              if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
                if (!testing)
                  moveEntityToScene(engine, *static_cast<const Entity *>(payload->Data),
                                    entities.findScene(openId)->path);
              ImGui::EndDragDropTarget();
            }
            if (areaOpen) {
              bool any = false;
              for (Entity root : roots)
                if (entities.sceneOf(root) == openId) {
                  any = true;
                  node(root, 0);
                }
              if (!any)
                ImGui::TextDisabled("  (empty area)");
              ImGui::TreePop();
            }
          } else {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(("   " + label).c_str(), selected))
              selectSceneArea(static_cast<int>(i));
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !testing)
              loadAndPinArea(engine, area.scene);
            areaContextMenu();
          }
        }

        // Dynamic script areas (loaded via loadSceneAdditive, not listed in scene file)
        for (const EntityManager::Scene &other : scenes) {
          if (other.id == activeScene->id || listedKeys.count(other.key))
            continue;
          const std::string stem =
              other.path.empty() ? std::string("untitled") : std::filesystem::path(other.path).stem().string();
          const bool dirty = engine.isSceneDirty(other.path);
          const std::string label =
              "Area: " + stem + "   script   [loaded]" + (dirty ? " *" : "") + "##dynArea" + std::to_string(other.id);
          const bool areaOpen =
              ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
                                                   (m_selectedSceneId == other.id ? ImGuiTreeNodeFlags_Selected : 0));
          if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
            selectScene(other.id);
          if (ImGui::BeginPopupContextItem(("##dynAreaCtx" + std::to_string(other.id)).c_str())) {
            if (ImGui::BeginMenu("Add Entity", !testing && !other.path.empty())) {
              renderCreateEntityMenuItems(engine, systemManager, componentManager, -1, other.path);
              ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Unload", nullptr, false, !testing))
              requestScene(engine, SceneAction::Kind::Unload, other.path);
            if (ImGui::MenuItem("Rename", nullptr, false, !testing && !other.path.empty()))
              openRenameScene(other.path);
            if (ImGui::MenuItem("Edit Alone", nullptr, false, !testing && !other.path.empty())) {
              m_editingAreaParent = sceneStem;
              requestScene(engine, SceneAction::Kind::Open, other.path);
            }
            ImGui::EndPopup();
          }
          if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY"))
              if (!testing)
                engine.moveToScene(*static_cast<const Entity *>(payload->Data), other.path);
            ImGui::EndDragDropTarget();
          }
          if (areaOpen) {
            for (Entity root : roots)
              if (entities.sceneOf(root) == other.id)
                node(root, 0);
            ImGui::TreePop();
          }
        }
        ImGui::TreePop();
      }
    }

    // 3. Running (runtime entities created by game code while playing; dimmed, read-only)
    std::vector<Entity> loose;
    for (Entity root : roots)
      if (entities.sceneOf(root) == -1)
        loose.push_back(root);
    if (scenes.empty() && !entities.gameScene()) {
      for (Entity root : loose)
        node(root, 0);
      if (roots.empty())
        ImGui::TextDisabled("  (empty scene)");
    } else if (!loose.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      const std::string runLabel = "Running (" + std::to_string(loose.size()) + ")##runningEntities";
      const bool open = ImGui::TreeNodeEx(runLabel.c_str(),
                                          ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
      ImGui::PopStyleColor();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Runtime entities created while playing: not saved, gone on Stop or scene switch");
      if (open) {
        for (Entity root : loose)
          node(root, 0);
        ImGui::TreePop();
      }
    }
    if (rangeTarget != -1)
      clickInList(rangeTarget, visible, false);
  } else {
    // A search: the matches as a flat list, each with the names of its parents in front, dimmed
    std::unordered_map<std::string, std::string> componentNames; // lowercase -> the name Engine::hasComponent knows
    for (const std::string &name : sceneFilter::builtInComponentNames())
      componentNames[sceneFilter::lower(name)] = name;
    for (const auto &reflected : engine.getReflectedComponents())
      componentNames[sceneFilter::lower(reflected.name)] = reflected.name;
    for (Entity entity : all) {
      const bool fits = sceneFilter::matches(
          query, displayName(componentManager, entity),
          [&](const std::string &term) {
            const auto name = componentNames.find(term);
            return name != componentNames.end() && engine.hasComponent(entity, name->second);
          },
          [&](const std::string &term) {
            const Tags *tags = componentManager.tryGet<Tags>(entity);
            if (tags)
              for (const std::string &tag : tags->tags)
                if (sceneFilter::lower(tag) == term)
                  return true;
            return false;
          });
      if (fits)
        visible.push_back(entity);
    }

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()));
    if (scroll) {
      const auto at = std::find(visible.begin(), visible.end(), selectedEntity);
      if (at != visible.end())
        clipper.IncludeItemByIndex(static_cast<int>(at - visible.begin())); // drawn even if off screen, to scroll to it
    }
    while (clipper.Step()) {
      for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
        const Entity entity = visible[row];
        std::string path;
        if (engine.getEntityManager().scenes().size() > 1)
          if (const EntityManager::Scene *scene =
                  engine.getEntityManager().findScene(engine.getEntityManager().sceneOf(entity)))
            path = (scene->path.empty() ? std::string("untitled") : std::filesystem::path(scene->path).stem().string()) +
                   " / ";
        Entity up = transformSystem.getParent(componentManager, entity);
        for (int guard = 0; up != -1 && guard < 64; ++guard, up = transformSystem.getParent(componentManager, up))
          path = displayName(componentManager, up) + " / " + path;
        const std::string head = std::string(iconOf(entity)) + prefabMark(entity);
        const std::string name = displayName(componentManager, entity);
        const bool linked = serializer.instanceRoot(entity) != -1;
        const std::string label = head + path + name + "##flat" + std::to_string(entity);

        // The row is one selectable; its text is drawn over it in two colors, the path dimmed
        const ImVec2 textPos = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable(("##flat" + std::to_string(entity)).c_str(), isSelected(entity))) {
          if (ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
            rangeTarget = entity;
          else
            clickInList(entity, visible, false);
        }
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImU32 color = linked ? ImGui::GetColorU32(kPrefabLinkColor) : ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        float x = textPos.x;
        draw->AddText(ImVec2(x, textPos.y), color, head.c_str());
        x += ImGui::CalcTextSize(head.c_str()).x;
        draw->AddText(ImVec2(x, textPos.y), dim, path.c_str());
        x += ImGui::CalcTextSize(path.c_str()).x;
        draw->AddText(ImVec2(x, textPos.y), color, name.c_str());
        if (scroll && selectedEntity == entity)
          ImGui::SetScrollHereY();
        dragToParent(engine, systemManager, componentManager, entity, label);
        entityContextMenu(engine, systemManager, componentManager, entity);
      }
    }
    if (rangeTarget != -1)
      clickInList(rangeTarget, visible, false);
    if (visible.empty())
      ImGui::TextDisabled("  Nothing matches");
  }
  m_scrollToSelection = false;

  // Dropped on the empty space below: no parent any more
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, std::max(ImGui::GetContentRegionAvail().y, 20.0f)));
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ENTITY")) {
      const Entity dragged = *static_cast<const Entity *>(payload->Data);
      if (reparentAllowed(engine, dragged, -1))
        transformSystem.setParent(componentManager, dragged, -1);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsItemHovered() && ImGui::GetDragDropPayload())
    ImGui::SetTooltip("Drop here to detach it");
  ImGui::EndChild();
}

void EditorUISystem::renderParentAndPrefab(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  auto &transformSystem = systemManager.getSystem<TransformSystem>();
  if (!componentManager.has<Transform>(selectedEntity))
    return;

  // Parent: any entity with a Transform but this one and its descendants (which would make a loop)
  const Entity current = transformSystem.getParent(componentManager, selectedEntity);
  const std::string preview = current == -1 ? "(none)" : displayName(componentManager, current);
  if (ImGui::BeginCombo("Parent", preview.c_str())) {
    if (ImGui::Selectable("(none)", current == -1))
      transformSystem.setParent(componentManager, selectedEntity, -1);
    const std::vector<Entity> descendants = transformSystem.getDescendants(componentManager, selectedEntity);
    std::vector<Entity> candidates;
    componentManager.forEachComponent<Transform>([&](Entity entity, Transform &) {
      if (entity != selectedEntity && std::find(descendants.begin(), descendants.end(), entity) == descendants.end())
        candidates.push_back(entity);
    });
    std::sort(candidates.begin(), candidates.end());
    for (Entity candidate : candidates) {
      const std::string label = displayName(componentManager, candidate) + "##parent" + std::to_string(candidate);
      if (ImGui::Selectable(label.c_str(), candidate == current) && candidate != current) // (the same one: keeps its bone)
        transformSystem.setParent(componentManager, selectedEntity, candidate);
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Follows the parent; keeps its place in the world when attached or detached.\n"
                      "Dragging one entity onto another in the Scene Explorer does the same.");

  // Bone: a child of an animated model can follow one of the bones of its skeleton instead of the model's origin (a
  // sword in a hand). It keeps its place in the world when it is attached; its offset and rotation are then relative
  // to the bone.
  if (current != -1) {
    const std::vector<std::string> bones = engine.getAnimationBones(current);
    if (!bones.empty()) {
      const std::string attached = engine.getAttachedBone(selectedEntity);
      if (ImGui::BeginCombo("Bone", attached.empty() ? "(none)" : attached.c_str())) {
        if (ImGui::Selectable("(none)", attached.empty()) && !attached.empty())
          engine.setParent(selectedEntity, current); // a plain child again, where it is
        for (const std::string &bone : bones) {
          const std::string label = bone + "##bone";
          if (ImGui::Selectable(label.c_str(), bone == attached) && bone != attached) {
            AttachOptions options;
            options.keepWorld = true;
            engine.attachToBone(selectedEntity, current, bone, options);
          }
        }
        ImGui::EndCombo();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Follows a bone of the parent's skeleton (a hand, the head) as it animates, keeping its place\n"
                          "in the world when picked. (none): follows the parent itself.");
    }
    const Parent *link = componentManager.tryGet<Parent>(selectedEntity);
    if (link && !link->bone.empty()) {
      Transform local = link->local;
      bool edited = ImGui::DragFloat3("Bone offset", &local.position.x, 0.005f);
      edited |= ImGui::DragFloat3("Bone rotation", &local.rotation.x, 0.5f);
      edited |= ImGui::DragFloat3("Bone scale", &local.scale.x, 0.01f);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Its place relative to the bone, in the bone's own axes");
      if (edited)
        engine.setLocalTransform(selectedEntity, local);
    }
  }

  // Prefab: this entity and its children, to instantiate as often as needed
  ImGui::BeginDisabled(engine.isTesting()); // a link made while playing would go with Stop, the file would stay
  if (ImGui::Button("Save as Prefab..."))
    openSavePrefab(engine, selectedEntity);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && engine.isTesting())
    ImGui::SetTooltip("Works while editing: stop the game first");
  else if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Saves this entity and its children in assets/prefabs and links it to the file: editing the\n"
                      "prefab updates every instance. Add Entity > Prefab and the Assets panel place linked copies of it");
}

void EditorUISystem::renderPlayToolbar(Engine &engine, SystemManager &systemManager) {
  const ImGuiIO &io = ImGui::GetIO();
  const Engine::PlayMode mode = engine.getPlayMode();

  // Ctrl+P: Play from Editing, Stop while testing, and pause a running game. Ctrl+Shift+P: Pause and Resume a test.
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false) && !io.WantTextInput &&
      !systemManager.getSystem<CameraSystem>().isNavigating()) {
    if (io.KeyShift) {
      if (mode == Engine::PlayMode::Testing || mode == Engine::PlayMode::Running)
        engine.pause();
      else if (mode == Engine::PlayMode::Paused)
        engine.resume();
    } else if (mode == Engine::PlayMode::Editing)
      engine.play();
    else if (mode == Engine::PlayMode::Testing || mode == Engine::PlayMode::Paused)
      engine.stop();
    else
      engine.pause();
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
  const bool assetUndo = !engine.isTesting() && m_assetHistory.undoCount() > 0;
  const bool assetRedo = !engine.isTesting() && m_assetHistory.redoCount() > 0;
  historyButton("Undo", engine.canUndo() || assetUndo, "Undoes the last edit (Ctrl+Z); not available while testing",
                [&] { undoOrRedo(engine, false); });
  ImGui::SameLine();
  historyButton("Redo", engine.canRedo() || assetRedo, "Does the undone edit again (Ctrl+Shift+Z or Ctrl+Y)",
                [&] { undoOrRedo(engine, true); });
  ImGui::SameLine();
  if (ImGui::Button(m_panelsHidden ? "Restore" : "Maximize"))
    toggleMaximized();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s the panels, keeping the editor going: click to select, the gizmo, the camera\n"
                      "(Shift+Space or Tab)",
                      m_panelsHidden ? "Shows" : "Hides");
  ImGui::SameLine();
  const bool editing = mode == Engine::PlayMode::Editing;
  const bool gridHighlight = editing && m_showEditorGrid;
  ImGui::BeginDisabled(!editing);
  if (gridHighlight)
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.44f, 0.72f, 1.0f));
  if (ImGui::Button("Grid"))
    m_showEditorGrid = !m_showEditorGrid;
  if (gridHighlight)
    ImGui::PopStyleColor();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Shows the horizontal XZ ground grid (y = 0) while editing");
  ImGui::SameLine();
  ImGui::TextDisabled("|");
  ImGui::SameLine();
  const ImVec4 green(0.25f, 0.65f, 0.3f, 1.0f), red(0.75f, 0.2f, 0.2f, 1.0f), blue(0.25f, 0.45f, 0.8f, 1.0f);
  auto coloredButton = [this](const char *label, const ImVec4 &color) {
    ImGui::PushStyleColor(ImGuiCol_Button, color);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x + 0.1f, color.y + 0.1f, color.z + 0.1f, 1.0f));
    const bool pressed = ImGui::Button(label, ImVec2(ui(70.0f), 0.0f));
    ImGui::PopStyleColor(2);
    return pressed;
  };
  if (mode == Engine::PlayMode::Running) {
    if (coloredButton("Pause", blue))
      engine.pause();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Freezes the game to edit the scene (Ctrl+P or Ctrl+Shift+P). Changes made here are kept:\n"
                        "there is no way back. Pause, then Play, tests the game with a way back (Stop)");
    ImGui::SameLine();
    ImGui::TextDisabled("Live: changes are kept");
  } else if (mode == Engine::PlayMode::Editing) {
    if (coloredButton("Play", green))
      engine.play();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Runs the game from the scene as it is now (Ctrl+P); Stop puts everything back");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "Editing");
  } else if (mode == Engine::PlayMode::Testing) {
    if (coloredButton("Pause", blue))
      engine.pause();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Freezes the test; the camera and the editor keep working (Ctrl+Shift+P)");
    ImGui::SameLine();
    if (coloredButton("Stop", red))
      engine.stop();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Puts every entity back as it was at Play (Ctrl+P)");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.5f, 1.0f), "Playing");
  } else {
    if (coloredButton("Resume", green))
      engine.resume();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Continues the test (Ctrl+Shift+P), edits made while paused included");
    ImGui::SameLine();
    if (coloredButton("Stop", red))
      engine.stop();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ends the test and puts every entity back as it was at Play, edits made while paused\n"
                        "included (Ctrl+P)");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.3f, 1.0f), "Paused (test)");
  }
  ImGui::End();
}

void EditorUISystem::renderSceneExplorer(Engine &engine, SystemManager &systemManager,
                                         ComponentManager &componentManager) {
  pollPendingFileCreate(engine, systemManager, componentManager);

  // Docked at the left, the top part of the column (Settings is below it)
  ImGui::Begin("Scene Explorer");
  m_explorerFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

  ImVec2 avail = ImGui::GetContentRegionAvail();
  float buttonHeight = ImGui::GetFrameHeightWithSpacing();
  const ImVec2 treeMin = ImGui::GetCursorScreenPos();
  ImGui::BeginChild("SceneTree", ImVec2(avail.x, avail.y - buttonHeight), true);

  renderHierarchy(engine, systemManager, componentManager);

  // Right-click on empty space in the hierarchy opens the quick creation menu
  if (!engine.isTesting() &&
      ImGui::BeginPopupContextWindow("ExplorerEmptyContext",
                                     ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
    renderCreateEntityMenuItems(engine, systemManager, componentManager);
    ImGui::EndPopup();
  }

  ImGui::EndChild();
  // A scene dragged from the Assets panel onto the list is added next to the open ones
  acceptSceneDrop(engine, treeMin, ImVec2(treeMin.x + avail.x, treeMin.y + avail.y - buttonHeight));

  ImGui::BeginDisabled(engine.isTesting());
  if (ImGui::Button("+ Add Entity", ImVec2(-1, 0))) {
    ImGui::OpenPopup("AddEntityPopup");
  }
  ImGui::EndDisabled();
  renderAddEntityPopup(engine, systemManager, componentManager);

  ImGui::End();
}

namespace {
// A vec3 or vec4 named "color" or "colour" (any case, as part of a name too: "glowColor") gets a color picker
bool isColorName(const std::string &name) {
  std::string lower = name;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  return lower.find("color") != std::string::npos || lower.find("colour") != std::string::npos;
}

bool editString(const char *label, std::string &text) {
  char buffer[256];
  std::strncpy(buffer, text.c_str(), sizeof(buffer) - 1);
  buffer[sizeof(buffer) - 1] = '\0';
  if (!ImGui::InputText(label, buffer, sizeof(buffer)))
    return false;
  text = buffer;
  return true;
}

// `values` points at 2, 3 or 4 floats; true when edited
bool editFloats(const std::string &name, float *values, int count) {
  if (count >= 3 && isColorName(name))
    return count == 3 ? ImGui::ColorEdit3(name.c_str(), values) : ImGui::ColorEdit4(name.c_str(), values);
  return ImGui::DragScalarN(name.c_str(), ImGuiDataType_Float, values, count, 0.05f);
}

bool editScriptValue(const std::string &name, ScriptValue &value) {
  if (auto *flag = std::get_if<bool>(&value))
    return ImGui::Checkbox(name.c_str(), flag);
  if (auto *number = std::get_if<float>(&value))
    return ImGui::DragFloat(name.c_str(), number, 0.05f);
  if (auto *text = std::get_if<std::string>(&value))
    return editString(name.c_str(), *text);
  return editFloats(name, &std::get<glm::vec3>(value).x, 3);
}

// The script's `properties`: each with the script's value until this entity overrides it
void drawScriptProperties(Script &script, const std::vector<ScriptProperty> &declared) {
  if (declared.empty())
    return;
  ImGui::Separator();
  ImGui::TextDisabled("Properties");
  for (const ScriptProperty &property : declared) {
    ImGui::PushID(property.name.c_str());
    auto own = script.properties.find(property.name);
    // An override of another kind than the script now declares is ignored (and replaced by the next edit)
    const bool overridden = own != script.properties.end() && own->second.index() == property.value.index();
    ScriptValue value = overridden ? own->second : property.value;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    if (editScriptValue(property.name, value)) {
      if (value == property.value)
        script.properties.erase(property.name); // back at the script's value: nothing to keep
      else
        script.properties[property.name] = value;
    }
    if (overridden) {
      ImGui::SameLine();
      if (ImGui::SmallButton("reset"))
        script.properties.erase(property.name);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Back to the script's value");
    }
    ImGui::PopID();
  }
}

void drawReflectedField(const ReflectedField &field, void *component) {
  void *data = field.access(component);
  switch (field.kind) {
  case FieldKind::Float: ImGui::DragFloat(field.name.c_str(), static_cast<float *>(data), 0.05f); break;
  case FieldKind::Int: ImGui::DragInt(field.name.c_str(), static_cast<int *>(data)); break;
  case FieldKind::Bool: ImGui::Checkbox(field.name.c_str(), static_cast<bool *>(data)); break;
  case FieldKind::String: editString(field.name.c_str(), *static_cast<std::string *>(data)); break;
  case FieldKind::Vec2: editFloats(field.name, &static_cast<glm::vec2 *>(data)->x, 2); break;
  case FieldKind::Vec3: editFloats(field.name, &static_cast<glm::vec3 *>(data)->x, 3); break;
  case FieldKind::Vec4: editFloats(field.name, &static_cast<glm::vec4 *>(data)->x, 4); break;
  }
}
// The Animation State Machine section: the definition file (typed, or dropped from the asset browser), the state it
// is in, and a widget per parameter, so a character can be driven from here while the game plays
// Returns true when "Open in Animator" was pressed
bool drawAnimationStateMachine(Engine &engine, SystemManager &systemManager, Entity entity,
                               AnimationStateMachine &machine) {
  bool openRequested = false;
  static char pathBuffer[256] = "";
  static Entity pathEntity = -1;
  static std::string shownPath;
  if (pathEntity != entity || shownPath != machine.path) {
    pathEntity = entity;
    shownPath = machine.path;
    std::strncpy(pathBuffer, machine.path.c_str(), sizeof(pathBuffer) - 1);
    pathBuffer[sizeof(pathBuffer) - 1] = '\0';
  }
  ImGui::SetNextItemWidth(200.0f);
  std::optional<std::string> path;
  if (ImGui::InputText("File##statemachine", pathBuffer, sizeof(pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue))
    path = pathBuffer;
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Relative to the assets folder, e.g. animators/character.json (Enter applies); drop a file from the Assets panel here");
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Animator &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      path = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  if (path) {
    engine.setAnimator(entity, *path);
    // setAnimator with "" removed the component
    if (!engine.has<AnimationStateMachine>(entity))
      return false;
  }

  auto &animationSystem = systemManager.getSystem<AnimationSystem>();
  const std::shared_ptr<const AnimationGraph> graph = animationSystem.graph(machine.path);
  if (machine.path.empty()) {
    ImGui::TextDisabled("No file yet");
    return false;
  }
  if (!graph) {
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "The file did not load (see the log)");
    return false;
  }

  // The animation events' windows open in a layer, by name: " [damage, invulnerable]"
  auto windowsOf = [&](const std::string &layer) {
    std::string text;
    for (const std::string &name : animationSystem.openWindows(entity, layer))
      text += (text.empty() ? " [" : ", ") + name;
    return text.empty() ? text : text + "]";
  };
  ImGui::Text("State: %s", engine.getAnimationState(entity).c_str());
  const std::string baseWindows = windowsOf(AnimationGraph::kBaseLayer);
  if (!baseWindows.empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("%s", baseWindows.c_str());
  }
  if (machine.manual) {
    ImGui::SameLine();
    ImGui::TextDisabled("(a clip was played by hand)");
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Restart##statemachine"))
    engine.setAnimator(entity, machine.path);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Back to the default state with the parameters at their initial values");
  ImGui::SameLine();
  if (ImGui::SmallButton("Open in Animator##statemachine"))
    openRequested = true;
  // The layers on top of it: where each is and how much of it shows now (its weight times its presence)
  for (const AnimationStateMachine::LayerState &layer : machine.layers)
    ImGui::TextDisabled("  %s: %s (weight %.2f)%s", layer.name.c_str(), layer.state.c_str(), layer.effectiveWeight,
                        windowsOf(layer.name).c_str());

  for (const auto &[name, param] : graph->params) {
    // A parameter the running machine does not have yet (added to the file while it ran) starts at its initial value
    float &value = machine.params.try_emplace(name, param.initial).first->second;
    const std::string label = name + "##param";
    if (param.source != AnimationGraph::Source::None) {
      ImGui::TextDisabled("%s: %.2f (from the character)", name.c_str(), value);
    } else if (param.type == AnimationGraph::ParamType::Float) {
      ImGui::DragFloat(label.c_str(), &value, 0.05f);
    } else if (param.type == AnimationGraph::ParamType::Bool) {
      bool flag = value != 0.0f;
      if (ImGui::Checkbox(label.c_str(), &flag))
        value = flag ? 1.0f : 0.0f;
    } else {
      if (ImGui::Button((name + "##trigger").c_str()))
        value = 1.0f;
      ImGui::SameLine();
      ImGui::TextDisabled(value != 0.0f ? "trigger (raised)" : "trigger");
    }
  }
  return openRequested;
}

} // namespace

void EditorUISystem::renderPropertiesPanel(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  auto &renderSystem = systemManager.getSystem<RenderSystem>();
  auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
  auto *window = systemManager.getSystem<WindowSystem>().getWindow();
  ImGuiIO &io = ImGui::GetIO();

  // Docked at the right, the whole height
  bool propOpen = true;
  ImGui::Begin("Properties", &propOpen);
  if (selectedEntity == -1) {
    if (m_environmentSelected)
      renderEnvironmentSection(engine, systemManager, componentManager);
    else if (m_selectedSceneArea >= 0)
      renderSceneAreaSection(engine);
    else if (sceneSelected(engine))
      renderSceneSection(engine, systemManager, componentManager);
    else
      ImGui::TextDisabled("Nothing selected");
    ImGui::End();
    return;
  }

  if (!propOpen) {
    selectOnly(-1);
    ImGui::End();
    return;
  }

  // --- All early-out actions (Remove buttons, Delete entity) set this flag.
  //     We NEVER return early from inside BeginChild/End — we always let the
  //     stack unwind cleanly first.
  bool earlyOut = false;

  ImGui::BeginChild("PropertiesScroll", ImVec2(0, 0), false, ImGuiWindowFlags_None);

  if (!earlyOut) {
    auto *nc = componentManager.tryGet<Name>(selectedEntity);
    if (nc) {
      char buf[64];
      std::strncpy(buf, nc->name.c_str(), sizeof(buf) - 1);
      buf[sizeof(buf) - 1] = '\0';
      if (ImGui::InputText("Name", buf, sizeof(buf))) {
        nc->name = buf;
      }
    }
    ImGui::Text("Entity ID: %d", selectedEntity);
    // Save games (components/saveId.h): the id the scene file gives it, and whether a bonfire rest brings it back
    if (!engine.isRuntime(selectedEntity)) {
      const SaveId *saveId = componentManager.tryGet<SaveId>(selectedEntity);
      bool respawns = saveId && saveId->respawns;
      if (ImGui::Checkbox("Respawns", &respawns)) {
        if (SaveId *existing = componentManager.tryGet<SaveId>(selectedEntity))
          existing->respawns = respawns;
        else
          componentManager.addInPlace<SaveId>(selectedEntity, SaveId{std::string(), respawns});
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Save games: once the game destroys it, it stays gone in that save slot.\n"
                          "With Respawns it comes back when the game calls save.respawn()\n"
                          "(resting at a bonfire), and its saved state is forgotten.");
      ImGui::SameLine();
      ImGui::TextDisabled("save id: %s", saveId && !saveId->id.empty() ? saveId->id.c_str() : "(given on save)");
    }
    if (m_selection.size() > 1) {
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%zu selected; showing the last one clicked", m_selection.size());
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Position, rotation and scale edits here apply to all of them (as changes);\n"
                          "the gizmo moves, turns and scales them together.\nA light's Mode applies to all the lights selected");
    }
    renderParentAndPrefab(engine, systemManager, componentManager);
    renderPrefabLink(engine, systemManager, componentManager);
    ImGui::Separator();
  }

  // Transform
  if (!earlyOut && componentManager.has<Transform>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      // No Remove, as in Unity: the render, physics, camera and children all read an entity's Transform
      {
        auto &t = componentManager.get<Transform>(selectedEntity);
        if (!componentManager.has<Camera>(selectedEntity))
          renderGizmoControls();
        const Transform editedFrom = t;
        const bool movedField = ImGui::DragFloat3("Position##t", &t.position.x, 0.1f);
        const bool turnedField = ImGui::DragFloat3("Rotation##t", &t.rotation.x, 0.1f);
        const bool scaledField = ImGui::DragFloat3("Scale##t", &t.scale.x, 0.01f);
        // With several selected, the same change goes to the others (the roots, which carry their children)
        if ((movedField || turnedField || scaledField) && m_selection.size() > 1)
          for (Entity other : selectionRoots(componentManager)) {
            Transform *otherTransform = componentManager.tryGet<Transform>(other);
            if (other == selectedEntity || !otherTransform || componentManager.has<Camera>(other))
              continue;
            if (movedField)
              otherTransform->position += t.position - editedFrom.position;
            if (turnedField)
              otherTransform->rotation += t.rotation - editedFrom.rotation;
            if (scaledField)
              otherTransform->scale = glm::max(otherTransform->scale + (t.scale - editedFrom.scale), glm::vec3(0.001f));
          }
      }
    }
  }

  // Camera
  if (!earlyOut && componentManager.has<Camera>(selectedEntity)) {
    earlyOut = renderCameraInspector(selectedEntity, systemManager, componentManager, resourceSystem, window);
  }

  // Tags
  if (!earlyOut && componentManager.has<Tags>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Tags", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##tags")) {
        componentManager.removeComponent<Tags>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &tags = componentManager.get<Tags>(selectedEntity).tags;
        int removeIndex = -1;
        for (int i = 0; i < static_cast<int>(tags.size()); ++i) {
          ImGui::PushID(i);
          if (ImGui::SmallButton("x"))
            removeIndex = i;
          ImGui::SameLine();
          ImGui::TextUnformatted(tags[i].c_str());
          ImGui::PopID();
        }
        if (removeIndex >= 0)
          tags.erase(tags.begin() + removeIndex);
        static char newTag[64] = "";
        ImGui::SetNextItemWidth(140.0f);
        const bool enter = ImGui::InputText("##newTag", newTag, sizeof(newTag), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Add tag##tags") || enter) && newTag[0] != '\0') {
          if (std::find(tags.begin(), tags.end(), std::string(newTag)) == tags.end())
            tags.push_back(newTag);
          newTag[0] = '\0';
        }
      }
    }
  }

  // Camera rig: follows another entity (only while the free camera is off, which the panel says)
  if (!earlyOut && componentManager.has<CameraRig>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Camera Rig", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##rig")) {
        componentManager.removeComponent<CameraRig>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &rig = componentManager.get<CameraRig>(selectedEntity);
        editString("Target (name)##rig", rig.target);
        ImGui::DragFloat3("Offset##rig", &rig.offset.x, 0.05f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("x: to the target's right, y: up, z: behind it");
        ImGui::DragFloat("Look ahead##rig", &rig.lookAhead, 0.05f, -20.0f, 20.0f, "%.2f");
        ImGui::DragFloat("Position smoothing##rig", &rig.positionSmoothing, 0.01f, 0.0f, 5.0f, "%.2f s");
        ImGui::DragFloat("Rotation smoothing##rig", &rig.rotationSmoothing, 0.01f, 0.0f, 5.0f, "%.2f s");
        ImGui::Checkbox("Turns with the target##rig", &rig.followRotation);
        ImGui::Checkbox("Avoid walls##rig", &rig.avoidWalls);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Comes closer when a wall is between it and the target");
        ImGui::Checkbox("Orbit (mouse, right stick)##rig", &rig.orbit);
        if (rig.orbit) {
          ImGui::DragFloat("Mouse sensitivity##rig", &rig.orbitSensitivity, 0.005f, 0.01f, 2.0f, "%.3f");
          ImGui::DragFloat("Stick speed##rig", &rig.orbitSpeed, 1.0f, 10.0f, 720.0f, "%.0f deg/s");
        }
        if (ImGui::TreeNode("Lock-on##rig")) {
          editString("Tag##rigLock", rig.lockTag);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("camera.lockOn() picks among the entities with this tag");
          ImGui::DragFloat("Range##rigLock", &rig.lockRange, 0.1f, 0.0f, 200.0f, "%.1f");
          ImGui::DragFloat("Break range##rigLock", &rig.lockBreakRange, 0.1f, 0.0f, 200.0f, "%.1f");
          ImGui::DragFloat("Height##rigLock", &rig.lockHeight, 0.05f, -5.0f, 5.0f, "%.2f");
          ImGui::DragFloat("Lost sight after##rigLock", &rig.lockLostSight, 0.05f, 0.0f, 30.0f, "%.2f s");
          ImGui::TreePop();
        }
        if (!rig.target.empty() && rig.targetEntity == -1)
          ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "No entity named \"%s\"", rig.target.c_str());
        if (systemManager.getSystem<StateSystem>().isToggled(Toggle::FreeCamera))
          ImGui::TextDisabled("Off while Free camera is on (Settings)");
      }
    }
  }

  // Light
  if (!earlyOut && componentManager.has<Light>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##light")) {
        systemManager.getSystem<LightSystem>().destroyLight(selectedEntity);
        componentManager.removeComponent<Light>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &light = componentManager.get<Light>(selectedEntity);
        const char *types[] = {"Directional", "Point", "Spot"};
        int type = static_cast<int>(light.type);
        if (ImGui::Combo("Type##light", &type, types, IM_ARRAYSIZE(types))) {
          if (light.type != LightType::Directional && type == static_cast<int>(LightType::Directional))
            light.castShadows = true; // a light made a sun casts the sun shadow, as a new sun does
          light.type = static_cast<LightType>(type);
        }
        const char *modes[] = {"Realtime", "Mixed", "Baked"};
        const bool differ = std::any_of(m_selection.begin(), m_selection.end(), [&](Entity other) {
          const Light *otherLight = componentManager.tryGet<Light>(other);
          return otherLight && otherLight->mode != light.mode;
        });
        // Not a Combo, which says nothing when the one shown is picked again for the others to follow
        const bool modesOpen = ImGui::BeginCombo("Mode##light", differ ? "(several)" : modes[static_cast<int>(light.mode)]);
        const bool modeHovered = ImGui::IsItemHovered();
        if (modesOpen) {
          for (int i = 0; i < IM_ARRAYSIZE(modes); ++i)
            if (ImGui::Selectable(modes[i], !differ && static_cast<int>(light.mode) == i))
              setSelectedLightModes(componentManager, static_cast<LightMode>(i));
          ImGui::EndCombo();
        }
        if (modeHovered)
          ImGui::SetTooltip("Realtime: nothing is baked.\nMixed: direct light and shadows stay real time; the light it "
                            "bounces off static\nmodels is baked into the lightmap and the light probe volumes.\n"
                            "Baked: all of it is baked, so it costs nothing as the game runs, but nothing\nthat moves "
                            "casts a shadow from it. The scene needs a Lightmap.\n\nThen Lighting > Bake Lighting.\n"
                            "With several lights selected, it changes them all.");
        ImGui::DragFloat3("Local offset##lp", &light.position.x, 0.1f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where the light is, relative to the entity (turned by its rotation)");
        ImGui::DragFloat3("Local direction##ld", &light.direction.x, 0.01f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where the light shines, relative to the entity: rotate the entity (or its parent) to aim it. "
                            "Default (0, -1, 0): straight down.");
        ImGui::ColorEdit3("Color##lc", &light.color.x);
        ImGui::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 50.0f);
        int flicker = static_cast<int>(light.flicker);
        if (ImGui::Combo("Flicker##light", &flicker, "None\0Torch\0Pulse\0Faulty\0Script\0"))
          for (Entity each : m_selection)
            if (Light *other = componentManager.tryGet<Light>(each))
              other->flicker = static_cast<LightFlicker>(flicker);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How its brightness changes by itself.\nTorch: trembles like a flame.\nPulse: up and down.\n"
                            "Faulty: fits of going off and on, like a bad lamp.\nScript: only when a script changes "
                            "light.dimmer.\n\nOn a Mixed or Baked light, bake again after changing from or to None:\n"
                            "the light it bounces then follows.");
        if (light.flicker != LightFlicker::None && light.flicker != LightFlicker::Script) {
          ImGui::DragFloat("Flicker speed", &light.flickerSpeed, 0.01f, 0.0f, 20.0f, "%.2f");
          ImGui::DragFloat("Flicker amount", &light.flickerAmount, 0.01f, 0.0f, 1.0f, "%.2f");
        }
        ImGui::DragFloat("Dimmer", &light.dimmer, 0.01f, 0.0f, 10.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Times the intensity: 0 is off. What scripts change to put a light out (light.dimmer).");

        if (light.type == LightType::Spot) {
          ImGui::DragFloat("Cutoff", &light.cutOff, 0.01f, 0.0f, glm::min(light.outerCutOff - 0.01f, 0.98f));
          ImGui::DragFloat("Outer Cutoff", &light.outerCutOff, 0.01f, light.cutOff + 0.01f, 0.98f);
        }
        if (light.type == LightType::Directional) {
          ImGui::Checkbox("Cast shadows##light", &light.castShadows);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The sun shadow. One sun casts it: the active scene's first with this on (then the Game "
                              "layer's).\nWith none on, there is no sun shadow. The others light without it (a baked "
                              "shadow still shows).");
          const Entity shadowed =
              systemManager.getSystem<LightSystem>().shadowSun(componentManager, &engine.getEntityManager());
          if (light.castShadows && shadowed != -1 && shadowed != selectedEntity) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "(one sun at a time: \"%s\" casts it)",
                               displayName(componentManager, shadowed).c_str());
          }
        }
        if (light.type == LightType::Point || light.type == LightType::Spot) {
          ImGui::Checkbox("Cast shadows##light", &light.castShadows);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Cube shadow map; up to %d lights at once", EngineConfig::MAX_POINT_SHADOWS);
          if (light.castShadows)
            ImGui::DragFloat("Shadow range", &light.shadowRange, 0.5f, 1.0f, 500.0f);
          ImGui::DragFloat("Range", &light.range, 0.1f, 0.0f, 500.0f);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("How far the light reaches (world units). It falls off like the inverse square of the "
                              "distance and is exactly 0 at the range.");
        }
      }
    }
  }

  // Model / Material
  if (!earlyOut && componentManager.has<Model>(selectedEntity)) {
    earlyOut = renderModelInspector(engine, selectedEntity, componentManager, resourceSystem, renderSystem, window);
  }

  // Particle
  if (!earlyOut && componentManager.has<ParticleEmitter>(selectedEntity)) {
    earlyOut = renderParticleInspector(selectedEntity, componentManager);
  }

  // Trail
  if (!earlyOut && componentManager.has<Trail>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Trail", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##trail")) {
        componentManager.removeComponent<Trail>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        Trail &trail = componentManager.get<Trail>(selectedEntity);
        ImGui::Checkbox("Active##trail", &trail.active);
        ImGui::SameLine();
        ImGui::Checkbox("Additive##trail", &trail.additive);
        ImGui::DragFloat3("Start##trail", &trail.start.x, 0.005f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("One end of the edge that leaves the ribbon, in this entity's own space");
        ImGui::DragFloat3("Tip##trail", &trail.tip.x, 0.005f);
        if (const Hitbox *hitbox = componentManager.tryGet<Hitbox>(selectedEntity))
          if (ImGui::Button("From the hitbox##trail")) {
            trail.start = hitbox->start;
            trail.tip = hitbox->tip;
          }
        ImGui::DragFloat("Lifetime##trail", &trail.lifetime, 0.01f, 0.01f, 10.0f, "%.2f s");
        ImGui::ColorEdit4("At the edge##trail", &trail.startColor.x);
        ImGui::ColorEdit4("At the end##trail", &trail.endColor.x);
        ImGui::TextDisabled("Seen while the game runs");
      }
    }
  }

  // Collision
  if (!earlyOut && componentManager.has<Collision>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Collision (AABB)", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##collision")) {
        componentManager.removeComponent<Collision>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &col = componentManager.get<Collision>(selectedEntity);
        ImGui::Checkbox("Static", &col.isStatic);
        layerCombo("Layer##col", col.layer, engine.layers());
        ImGui::DragFloat3("Min##col", &col.min.x, 0.05f);
        ImGui::DragFloat3("Max##col", &col.max.x, 0.05f);
      }
    }
  }

  // Audio source
  if (!earlyOut && componentManager.has<AudioSource>(selectedEntity)) {
    bool open = ImGui::CollapsingHeader("Audio Source", ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
      if (ImGui::SmallButton("Remove##audio")) {
        componentManager.removeComponent<AudioSource>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &src = componentManager.get<AudioSource>(selectedEntity);
        // Static: the file dialog fills it after this frame. Applied on Enter or Load, not on every keystroke.
        static char audioPath[256] = "";
        static Entity audioPathEntity = -1;
        if (audioPathEntity != selectedEntity) {
          audioPathEntity = selectedEntity;
          std::strncpy(audioPath, src.path.c_str(), sizeof(audioPath) - 1);
          audioPath[sizeof(audioPath) - 1] = '\0';
        }
        ImGui::SetNextItemWidth(140.0f);
        bool apply = ImGui::InputText("##audioPath", audioPath, sizeof(audioPath),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        pickFileButton("pick_audio", audioPath, sizeof(audioPath), window);
        ImGui::SameLine();
        if ((ImGui::Button("Load##audio") || apply) && src.path != audioPath) {
          src.path = audioPath;
          src.playing = true;
        }
        ImGui::Checkbox("Playing##audio", &src.playing);
        ImGui::SameLine();
        ImGui::Checkbox("Loop##audio", &src.loop);
        ImGui::SameLine();
        ImGui::Checkbox("Spatial##audio", &src.spatial);
        ImGui::Checkbox("Occlusion##audio", &src.occlusion);
        if (!engine.isFrozen() && src.spatial) {
          const auto &audioSystem = systemManager.getSystem<AudioSystem>();
          const float occ = audioSystem.entityOcclusion(selectedEntity);
          const float cutoff = audioSystem.entityCutoff(selectedEntity);
          ImGui::SameLine();
          ImGui::TextDisabled("Current: %.2f (%.0f Hz)", occ, cutoff);
        }
        ImGui::SliderFloat("Volume##audio", &src.volume, 0.0f, 2.0f, "%.2f");
        ImGui::SliderFloat("Pitch##audio", &src.pitch, 0.1f, 3.0f, "%.2f");
        if (src.spatial) {
          ImGui::DragFloat("Min distance##audio", &src.minDistance, 0.1f, 0.01f, src.maxDistance);
          ImGui::DragFloat("Max distance##audio", &src.maxDistance, 0.5f, src.minDistance, 1000.0f);
          ImGui::DragFloat("Rolloff##audio", &src.rolloff, 0.05f, 0.0f, 10.0f);
        }
      }
    }
  }

  // Reverb zone
  if (!earlyOut && componentManager.has<ReverbZone>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Reverb Zone", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##reverb")) {
        componentManager.removeComponent<ReverbZone>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &zone = componentManager.get<ReverbZone>(selectedEntity);
        static const char *const kPresets[] = {"small", "room", "bathroom", "hall", "cave"};
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::BeginCombo("Preset##reverb", "Apply...")) {
          for (const char *preset : kPresets)
            if (ImGui::Selectable(preset))
              zone.applyPreset(preset);
          ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Sets the room size, damping, wet and width; radius and priority stay");
        ImGui::DragFloat("Radius##reverb", &zone.radius, 0.1f, 0.0f, 1000.0f, "%.1f m");
        ImGui::DragFloat("Blend##reverb", &zone.blendDistance, 0.1f, 0.0f, 1000.0f, "%.1f m");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("The reverb fades in over this distance inside the edge");
        ImGui::DragInt("Priority##reverb", &zone.priority, 0.1f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Where zones overlap, the higher priority is laid over the lower (a room inside a cave)");
        ImGui::SliderFloat("Room size##reverb", &zone.roomSize, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Damping##reverb", &zone.damping, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How fast the high frequencies die out: soft rooms high, stone and tile low");
        ImGui::SliderFloat("Wet##reverb", &zone.wet, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Width##reverb", &zone.width, 0.0f, 1.0f, "%.2f");
        if (!engine.isFrozen()) {
          const AudioSystem::Reverb now = engine.audioReverb();
          ImGui::TextDisabled("Heard now: wet %.2f, room %.2f", now.wet, now.roomSize);
        }
        ImGui::TextDisabled("Sound effects only; music stays dry");
      }
    }
  }

  // Rigid body
  if (!earlyOut && componentManager.has<RigidBody>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Rigid Body", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##body")) {
        componentManager.removeComponent<RigidBody>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // Edited on a copy: the body is rebuilt when its settings change, so not on every drag step's write
        RigidBody body = componentManager.get<RigidBody>(selectedEntity);
        int type = static_cast<int>(body.type);
        ImGui::Combo("Type##body", &type, "Static\0Dynamic\0Kinematic\0");
        body.type = static_cast<BodyType>(type);
        int shape = static_cast<int>(body.shape);
        ImGui::Combo("Shape##body", &shape, "Box\0Sphere\0Capsule\0Convex hull\0Mesh\0");
        body.shape = static_cast<BodyShape>(shape);
        ImGui::DragFloat3("Size##body", &body.size.x, 0.05f, 0.0f, 1000.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("All zero: the model's bounds");
        if (body.type == BodyType::Dynamic) {
          ImGui::DragFloat("Mass##body", &body.mass, 0.1f, 0.0f, 100000.0f, body.mass > 0.0f ? "%.1f kg" : "from volume");
          ImGui::SliderFloat("Gravity##body", &body.gravityScale, -2.0f, 4.0f, "%.2fx");
          ImGui::Checkbox("Lock rotation##body", &body.lockRotation);
        }
        ImGui::SliderFloat("Friction##body", &body.friction, 0.0f, 2.0f, "%.2f");
        ImGui::SliderFloat("Bounce##body", &body.restitution, 0.0f, 1.0f, "%.2f");
        ImGui::Checkbox("Sensor##body", &body.sensor);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Reports contacts but lets things pass through");
        layerCombo("Layer##body", body.layer, engine.layers());
        componentManager.get<RigidBody>(selectedEntity) = body;
      }
    }
  }

  // Joint
  if (!earlyOut && componentManager.has<Joint>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Joint", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##joint")) {
        componentManager.removeComponent<Joint>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // Edited on a copy, like the body: the constraint is built again only when what it is made of changes
        Joint joint = componentManager.get<Joint>(selectedEntity);
        drawJoint(engine, selectedEntity, joint);
        componentManager.get<Joint>(selectedEntity) = joint;
      }
    }
  }

  // Ragdoll: a skinned humanoid model (the entity's or a child's) with a valid description
  if (!earlyOut)
    drawRagdollSection(engine, selectedEntity);

  // Spring Bones
  if (!earlyOut && componentManager.has<SpringBones>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Spring Bones", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##springBones")) {
        engine.removeSpringBones(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        SpringBones &springs = componentManager.get<SpringBones>(selectedEntity);
        const std::vector<std::string> bones = engine.getAnimationBones(selectedEntity);
        ImGui::SliderFloat("Weight##springBones", &springs.weight, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Blend of the simulated pose over the animated one (0: off, 1: full)");

        auto boneCombo = [&](const char *label, std::string &value) {
          if (ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str())) {
            if (ImGui::Selectable("(none)", value.empty()))
              value.clear();
            for (const std::string &bone : bones) {
              if (ImGui::Selectable(bone.c_str(), bone == value))
                value = bone;
            }
            ImGui::EndCombo();
          }
        };

        ImGui::Spacing();
        ImGui::TextUnformatted("Chains");
        int removeChain = -1;
        for (size_t i = 0; i < springs.chains.size(); ++i) {
          SpringChain &chain = springs.chains[i];
          ImGui::PushID(static_cast<int>(i));
          ImGui::Separator();
          ImGui::Checkbox("##enabled", &chain.enabled);
          ImGui::SameLine();
          ImGui::SetNextItemWidth(150.0f);
          boneCombo("Root##chainRoot", chain.root);
          ImGui::SameLine();
          if (ImGui::SmallButton("X##delChain"))
            removeChain = static_cast<int>(i);
          ImGui::DragFloat("Stiffness##chain", &chain.stiffness, 0.05f, 0.0f, 20.0f, "%.2f");
          ImGui::SliderFloat("Drag##chain", &chain.drag, 0.0f, 1.0f, "%.2f");
          ImGui::DragFloat3("Gravity##chain", &chain.gravity.x, 0.05f);
          ImGui::DragFloat("Radius##chain", &chain.radius, 0.002f, 0.0f, 5.0f, "%.3f");
          chain.radius = std::max(chain.radius, 0.0f);
          ImGui::PopID();
        }
        if (removeChain >= 0)
          springs.chains.erase(springs.chains.begin() + removeChain);
        if (ImGui::SmallButton("+ Add chain##springBones"))
          springs.chains.emplace_back();

        ImGui::Spacing();
        ImGui::TextUnformatted("Colliders");
        int removeCollider = -1;
        for (size_t i = 0; i < springs.colliders.size(); ++i) {
          SpringCollider &col = springs.colliders[i];
          ImGui::PushID(10000 + static_cast<int>(i));
          ImGui::Separator();
          ImGui::SetNextItemWidth(170.0f);
          boneCombo("Bone##colBone", col.bone);
          ImGui::SameLine();
          if (ImGui::SmallButton("X##delCol"))
            removeCollider = static_cast<int>(i);
          ImGui::DragFloat3("Offset##col", &col.offset.x, 0.01f);
          ImGui::DragFloat3("Tail##col", &col.tail.x, 0.01f);
          ImGui::DragFloat("Radius##col", &col.radius, 0.005f, 0.0f, 10.0f, "%.3f");
          col.radius = std::max(col.radius, 0.0f);
          ImGui::PopID();
        }
        if (removeCollider >= 0)
          springs.colliders.erase(springs.colliders.begin() + removeCollider);
        if (ImGui::SmallButton("+ Add collider##springBones"))
          springs.colliders.emplace_back();

        ImGui::TextDisabled("Drawn by Settings > Debug views > Show spring bones");
      }
    }
  }

  // Hitbox
  if (!earlyOut && componentManager.has<Hitbox>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Hitbox", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##hitbox")) {
        componentManager.removeComponent<Hitbox>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        Hitbox &hitbox = componentManager.get<Hitbox>(selectedEntity);
        bool edited = ImGui::DragFloat3("Start##hitbox", &hitbox.start.x, 0.005f);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Base of the blade capsule, in this entity's own space (scaled by its Transform)");
        edited |= ImGui::DragFloat3("Tip##hitbox", &hitbox.tip.x, 0.005f);
        edited |= ImGui::DragFloat("Radius##hitbox", &hitbox.radius, 0.002f, 0.001f, 100.0f, "%.3f");
        hitbox.radius = std::max(hitbox.radius, 0.001f);
        if (componentManager.has<Model>(selectedEntity)) {
          if (ImGui::Button("Fit to model##hitbox"))
            engine.fitHitboxToModel(selectedEntity);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Lays the capsule along the longest axis of this entity's model");
        }
        ImGui::Checkbox("Hit characters##hitbox", &hitbox.characters);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Also strikes CharacterControllers (enemies, the player), not only physics bodies");
        std::string layersShown = hitbox.layers.empty() ? "(all layers)" : "";
        for (const std::string &layer : hitbox.layers)
          layersShown += (layersShown.empty() ? "" : ", ") + layer;
        if (ImGui::BeginCombo("Layers##hitbox", layersShown.c_str())) {
          for (const std::string &name : engine.layers().names()) {
            const auto found = std::find(hitbox.layers.begin(), hitbox.layers.end(), name);
            if (ImGui::Selectable(name.c_str(), found != hitbox.layers.end(), ImGuiSelectableFlags_DontClosePopups)) {
              if (found != hitbox.layers.end())
                hitbox.layers.erase(found);
              else
                hitbox.layers.push_back(name);
            }
          }
          ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Only bodies on these layers are struck; none ticked means every layer");
        if (edited)
          hitbox.hasPrevious = false;
        ImGui::TextDisabled("Drawn by Settings > Debug views > Show hitboxes");
      }
    }
  }

  // Script
  if (!earlyOut && componentManager.has<Script>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Script", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##script")) {
        componentManager.removeComponent<Script>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &script = componentManager.get<Script>(selectedEntity);
        static char scriptPath[256] = "";
        static Entity scriptPathEntity = -1;
        if (scriptPathEntity != selectedEntity) {
          scriptPathEntity = selectedEntity;
          std::strncpy(scriptPath, script.path.c_str(), sizeof(scriptPath) - 1);
          scriptPath[sizeof(scriptPath) - 1] = '\0';
        }
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::InputText("##scriptPath", scriptPath, sizeof(scriptPath), ImGuiInputTextFlags_EnterReturnsTrue))
          script.path = scriptPath;
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Relative to the assets folder, e.g. scripts/coin.lua (Enter applies)");
        // The file on disk: open it in the system's editor for .lua files, or create it from a skeleton
        std::string file = script.path;
        if (!file.empty() && file.rfind("../", 0) != 0 && !std::filesystem::path(file).is_absolute())
          file = "../assets/" + file;
        file = EngineConfig::resolvePath(file);
        ImGui::SameLine();
        if (std::filesystem::exists(file)) {
          if (ImGui::Button("Open##script"))
            openInEditor(file);
        } else if (!script.path.empty() && ImGui::Button("Create##script")) {
          std::filesystem::create_directories(std::filesystem::path(file).parent_path());
          std::ofstream out(file);
          out << "-- " << std::filesystem::path(file).filename().string() << "\n\n"
              << "function onStart(self)\nend\n\n"
              << "function onUpdate(self, dt)\nend\n";
          out.close();
          openInEditor(file);
        }
        ImGui::TextDisabled("Saved changes to the file reload while the game runs");
        drawScriptProperties(script, engine.scripts().getProperties(selectedEntity));
      }
    }
  }

  // Animator
  if (!earlyOut && componentManager.has<Animator>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Animator", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##anim")) {
        componentManager.removeComponent<Animator>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &animator = componentManager.get<Animator>(selectedEntity);
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        const MeshAnimation *animation =
            model ? systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation() : nullptr;
        if (!animation || animation->clips.empty()) {
          ImGui::TextDisabled("Its model has no animations");
        } else {
          const int current = animator.clip.empty() ? 0 : animation->findClip(animator.clip);
          const char *preview = current >= 0 ? animation->clips[current].name.c_str() : animator.clip.c_str();
          if (ImGui::BeginCombo("Clip##anim", preview)) {
            for (size_t i = 0; i < animation->clips.size(); ++i)
              if (ImGui::Selectable(animation->clips[i].name.c_str(), static_cast<int>(i) == current)) {
                animator.clip = animation->clips[i].name;
                animator.time = 0.0f;
                animator.playing = true;
              }
            ImGui::EndCombo();
          }
          const float duration = current >= 0 ? animation->clips[current].duration : 0.0f;
          ImGui::SliderFloat("Time##anim", &animator.time, 0.0f, std::max(duration, 0.01f), "%.2f s");
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Drag to scrub through the clip (pause it first to hold a pose)");
          ImGui::SliderFloat("Speed##anim", &animator.speed, -2.0f, 3.0f, "%.2fx");
          ImGui::Checkbox("Playing##anim", &animator.playing);
          ImGui::SameLine();
          ImGui::Checkbox("Loop##anim", &animator.loop);
        }
        // Clips of another file, noted in the model's import file
        if (animation) {
          const std::string modelPath(systemManager.getSystem<ResourceSystem>().getMeshPath(model->meshHandle));
          drawSharedClips(engine, selectedEntity, modelPath, *animation);
          ImGui::Button("Drop a model here to share its clips##anim", ImVec2(-1.0f, 0.0f));
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Every entity of this model gets the clips of the other: one of the same\n"
                              "rig, or another humanoid. "
                              "Saved in %s.import.json", modelPath.substr(modelPath.rfind('/') + 1).c_str());
          if (ImGui::BeginDragDropTarget()) {
            const ImGuiPayload *asset = ImGui::GetDragDropPayload();
            if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
                AssetBrowser::classify(static_cast<const char *>(asset->Data)) == AssetBrowser::Kind::Model)
              if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(AssetBrowser::kPayload)) {
                const std::string file = static_cast<const char *>(payload->Data);
                if (shareClips(engine, selectedEntity, modelPath, file))
                  setStatus("Its clips are now this model's too: see the Animator section for how the bones matched");
                else
                  setStatus("No clips to share there (see the log)", true);
              }
            ImGui::EndDragDropTarget();
          }
        }
      }
    }
  }

  // Animation State Machine
  if (!earlyOut && componentManager.has<AnimationStateMachine>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Animation State Machine", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##statemachine")) {
        componentManager.removeComponent<AnimationStateMachine>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        AnimationStateMachine &machine = componentManager.get<AnimationStateMachine>(selectedEntity);
        if (drawAnimationStateMachine(engine, systemManager, selectedEntity, machine))
          openAnimator(machine.path, selectedEntity);
      }
    }
  }

  // Character controller
  if (!earlyOut && componentManager.has<CharacterController>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Character Controller", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##character")) {
        componentManager.removeComponent<CharacterController>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &character = componentManager.get<CharacterController>(selectedEntity);
        ImGui::DragFloat("Radius##character", &character.radius, 0.01f, 0.05f, 5.0f, "%.2f");
        ImGui::DragFloat("Height##character", &character.height, 0.01f, 0.1f, 10.0f, "%.2f");
        ImGui::SliderFloat("Max slope##character", &character.maxSlope, 0.0f, 89.0f, "%.0f deg");
        ImGui::DragFloat("Step height##character", &character.stepHeight, 0.01f, 0.0f, 2.0f, "%.2f");
        layerCombo("Layer##character", character.layer, engine.layers());
        ImGui::Text("On ground: %s   speed: %.2f", character.onGround ? "yes" : "no", glm::length(character.velocity));
      }
    }
  }

  if (!earlyOut && componentManager.has<NavLink>(selectedEntity))
    earlyOut = renderNavLinkSection(engine, componentManager);

  // Navigation agent
  if (!earlyOut && componentManager.has<NavAgent>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Nav Agent", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##navagent")) {
        componentManager.removeComponent<NavAgent>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        auto &agent = componentManager.get<NavAgent>(selectedEntity);
        ImGui::DragFloat("Radius##navagent", &agent.radius, 0.01f, 0.05f, 5.0f, "%.2f");
        ImGui::DragFloat("Height##navagent", &agent.height, 0.01f, 0.1f, 10.0f, "%.2f");
        ImGui::DragFloat("Max speed##navagent", &agent.maxSpeed, 0.05f, 0.0f, 50.0f, "%.2f");
        ImGui::DragFloat("Max acceleration##navagent", &agent.maxAcceleration, 0.1f, 0.1f, 100.0f, "%.1f");
        ImGui::DragFloat("Stopping distance##navagent", &agent.stoppingDistance, 0.01f, 0.0f, 10.0f, "%.2f");
        int avoidance = static_cast<int>(agent.avoidance);
        if (ImGui::Combo("Avoidance##navagent", &avoidance, "Off\0Low\0Medium\0High\0"))
          agent.avoidance = static_cast<AgentAvoidance>(avoidance);
        ImGui::DragFloat("Separation##navagent", &agent.separation, 0.05f, 0.0f, 20.0f, "%.2f");
        ImGui::Checkbox("Face movement##navagent", &agent.faceMovement);
        if (agent.faceMovement)
          ImGui::DragFloat("Turn speed##navagent", &agent.turnSpeed, 1.0f, 1.0f, 2000.0f, "%.0f deg/s");
        ImGui::Checkbox("Use links##navagent", &agent.useLinks);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Goes over Nav Links: jumps, ladders");
        const AgentState state = engine.navigation().agentState(selectedEntity);
        ImGui::Text("State: %s", state == AgentState::Moving        ? "moving"
                                 : state == AgentState::Arrived     ? "arrived"
                                 : state == AgentState::Unreachable ? "unreachable"
                                                                    : "idle");
        if (!componentManager.has<CharacterController>(selectedEntity))
          ImGui::TextDisabled("Without a Character Controller the Transform is at its feet.");
      }
    }
  }

  // Skybox
  if (!earlyOut && componentManager.has<Skybox>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Skybox / Environment", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##sky")) {
        componentManager.removeComponent<Skybox>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut) {
        ImGui::Separator();
        // A scene has one sky: a second one in the active scene does nothing (sceneSky.h)
        if (engine.getEntityManager().sceneOf(selectedEntity) == engine.getEntityManager().activeScene()) {
          const Entity used = findSceneSkyEntity(componentManager, &engine.getEntityManager(), true);
          if (used != -1 && used != selectedEntity)
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                               "Ignored: \"%s\" is this scene's sky.\nA scene has one Skybox; remove this one.",
                               displayName(componentManager, used).c_str());
        }
        auto &sky = componentManager.get<Skybox>(selectedEntity);
        // Applied on Enter or Load, like the audio path
        static char skyPath[256] = "";
        static Entity skyPathEntity = -1;
        if (skyPathEntity != selectedEntity) {
          skyPathEntity = selectedEntity;
          std::strncpy(skyPath, sky.path.c_str(), sizeof(skyPath) - 1);
          skyPath[sizeof(skyPath) - 1] = '\0';
        }
        ImGui::SetNextItemWidth(140.0f);
        bool apply = ImGui::InputText("##skyPath", skyPath, sizeof(skyPath), ImGuiInputTextFlags_EnterReturnsTrue);
        pickFileButton("pick_sky", skyPath, sizeof(skyPath), window);
        ImGui::SameLine();
        if (ImGui::Button("Load##sky") || apply)
          sky.path = skyPath;
        ImGui::DragFloat("Intensity##sky", &sky.intensity, 0.02f, 0.0f, 20.0f, "%.2f");
        ImGui::SliderFloat("Rotation##sky", &sky.rotation, -180.0f, 180.0f, "%.0f deg");
        ImGui::ColorEdit3("Sky color##sky", &sky.color.x); // the background; the panorama draws over it

        ImGui::Separator();
        ImGui::Checkbox("Fog##sky", &sky.fog.enabled);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Lit things blend toward the fog color with distance from the camera");
        if (sky.fog.enabled) {
          int mode = static_cast<int>(sky.fog.mode);
          ImGui::Combo("Mode##fog", &mode, "Linear\0Exponential\0");
          sky.fog.mode = static_cast<FogMode>(mode);
          ImGui::Checkbox("Match sky color##fog", &sky.fog.matchSky);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Distant things fade into the sky color; a panorama is not matched, pick its color");
          if (!sky.fog.matchSky)
            ImGui::ColorEdit3("Fog color##fog", &sky.fog.color.x);
          if (sky.fog.mode == FogMode::Linear) {
            ImGui::DragFloat("Start##fog", &sky.fog.start, 0.5f, 0.0f, 10000.0f, "%.1f");
            ImGui::DragFloat("Finish##fog", &sky.fog.finish, 0.5f, 0.0f, 10000.0f, "%.1f");
          } else {
            ImGui::DragFloat("Density##fog", &sky.fog.density, 0.0005f, 0.0f, 1.0f, "%.4f");
          }
        }
        drawVolumetricFog(sky.volumetricFog);
        ImGui::Text("Ambient occlusion");
        ImGui::DragFloat("Radius##ssao", &sky.ssaoRadius, 0.01f, SsaoSettings::kMinRadius, SsaoSettings::kMaxRadius,
                         "%.2f");
        ImGui::DragFloat("Intensity##ssao", &sky.ssaoIntensity, 0.01f, 0.0f, SsaoSettings::kMaxIntensity, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How far geometry shades a point (world units) and how dark; saved with the scene. "
                            "Whether it is on is the player's setting.");
        ImGui::DragFloat("Sky lighting##environment", &sky.environmentIntensity, 0.01f, 0.0f, 10.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("How strongly the sky lights things: diffuse light and reflections from the panorama "
                            "(evenly from the sky color without one); 0 turns it off");
        ImGui::Text("Ambient light");
        ImGui::ColorEdit3("Color##ambient", &sky.ambientColor.x);
        ImGui::DragFloat("Intensity##ambient", &sky.ambientIntensity, 0.01f, 0.0f, 5.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Light added to everything, from nowhere (color times intensity); 0 adds nothing");
      }
    }
  }

  // Cubemap
  if (!earlyOut && componentManager.has<Cubemap>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Cubemap", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##probe")) {
        componentManager.removeComponent<Cubemap>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawCubemap(engine, selectedEntity, componentManager.get<Cubemap>(selectedEntity));
    }
  }

  // Decal
  if (!earlyOut && componentManager.has<Decal>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Decal", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##decal")) {
        componentManager.removeComponent<Decal>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawDecal(engine, componentManager.get<Decal>(selectedEntity));
    }
  }

  // Lightmap
  if (!earlyOut && componentManager.has<Lightmap>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Lightmap", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##lightmap")) {
        componentManager.removeComponent<Lightmap>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawLightmap(engine, selectedEntity, componentManager.get<Lightmap>(selectedEntity));
    }
  }

  // Terrain
  if (!earlyOut && componentManager.has<Terrain>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##terrain")) {
        componentManager.removeComponent<Terrain>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawTerrain(engine, selectedEntity, componentManager.get<Terrain>(selectedEntity), window);
    }
  }

  // Far model
  if (!earlyOut && componentManager.has<FarModel>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Far Model", ImGuiTreeNodeFlags_DefaultOpen))
      drawFarModel(engine, selectedEntity, componentManager.get<FarModel>(selectedEntity));
  }

  // Light probe volume
  if (!earlyOut && componentManager.has<LightProbeVolume>(selectedEntity)) {
    if (ImGui::CollapsingHeader("Light Probe Volume", ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove##lightvolume")) {
        componentManager.removeComponent<LightProbeVolume>(selectedEntity);
        earlyOut = true;
      }
      if (!earlyOut)
        drawLightProbeVolume(engine, selectedEntity, componentManager.get<LightProbeVolume>(selectedEntity));
    }
  }

  // The game's own components, registered with Engine::registerComponent
  for (const ReflectedComponent &reflected : engine.getReflectedComponents()) {
    void *component = earlyOut ? nullptr : reflected.get(componentManager, selectedEntity);
    if (!component)
      continue;
    ImGui::PushID(reflected.name.c_str());
    if (ImGui::CollapsingHeader(reflected.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
      if (ImGui::SmallButton("Remove")) {
        reflected.remove(componentManager, selectedEntity);
        earlyOut = true;
      } else {
        ImGui::Separator();
        for (const ReflectedField &field : reflected.fields)
          drawReflectedField(field, component);
      }
    }
    ImGui::PopID();
  }

  // Add Component button with searchable popup
  if (!earlyOut) {
    ImGui::Separator();
    static char compFilter[64] = "";
    static bool focusCompFilter = false;
    ImGui::BeginDisabled(engine.isTesting());
    if (ImGui::Button("+ Add Component", ImVec2(-1, 0))) {
      compFilter[0] = '\0';
      focusCompFilter = true;
      ImGui::OpenPopup("AddComponentPopup");
    }
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("AddComponentPopup")) {
      ImGui::SetNextItemWidth(220.0f);
      if (focusCompFilter) {
        ImGui::SetKeyboardFocusHere();
        focusCompFilter = false;
      }
      const bool enterPressed =
          ImGui::InputTextWithHint("##compFilter", "Search component...", compFilter, sizeof(compFilter),
                                   ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::Separator();

      std::string queryLower(compFilter);
      std::transform(queryLower.begin(), queryLower.end(), queryLower.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      auto matches = [&](const char *label) {
        if (queryLower.empty())
          return true;
        std::string lower(label);
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return lower.find(queryLower) != std::string::npos;
      };

      bool picked = false;
      bool anyShown = false;
      auto compItem = [&](const char *label, const std::function<void()> &addFn) {
        if (!matches(label))
          return;
        anyShown = true;
        if (ImGui::MenuItem(label) || (enterPressed && !picked)) {
          engine.beginCheckpoint();
          addFn();
          engine.endCheckpoint();
          picked = true;
          ImGui::CloseCurrentPopup();
        }
      };

      if (!componentManager.has<Model>(selectedEntity)) {
        compItem("Model...", [&] {
          m_pendingFileCreate = {PendingFileCreate::Kind::AttachModel, selectedEntity, {}};
          static const SDL_DialogFileFilter filters[] = {{"3D Models", "glb;gltf;obj;fbx"}};
          SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1,
                                 nullptr, false);
        });
      }
      if (!componentManager.has<Light>(selectedEntity)) {
        compItem("Light", [&] {
          componentManager.addInPlace<Light>(selectedEntity);
          systemManager.getSystem<LightSystem>().createLight(selectedEntity);
        });
      }
      if (!componentManager.has<Camera>(selectedEntity)) {
        compItem("Camera", [&] { componentManager.addInPlace<Camera>(selectedEntity); });
      }
      if (componentManager.has<Camera>(selectedEntity) && !componentManager.has<CameraRig>(selectedEntity)) {
        compItem("Camera Rig", [&] { componentManager.addInPlace<CameraRig>(selectedEntity); });
      }
      if (!componentManager.has<ParticleEmitter>(selectedEntity)) {
        compItem("Particle Emitter", [&] { componentManager.addInPlace<ParticleEmitter>(selectedEntity); });
      }
      if (!componentManager.has<Trail>(selectedEntity)) {
        compItem("Trail", [&] { engine.entity(selectedEntity).addTrail(); });
      }
      if (!componentManager.has<Cubemap>(selectedEntity)) {
        compItem("Cubemap", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<Cubemap>(selectedEntity);
        });
      }
      if (!componentManager.has<Decal>(selectedEntity)) {
        compItem("Decal", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<Decal>(selectedEntity);
        });
      }
      if (!componentManager.has<Lightmap>(selectedEntity))
        compItem("Lightmap", [&] { componentManager.addInPlace<Lightmap>(selectedEntity); });
      if (!componentManager.has<LightProbeVolume>(selectedEntity)) {
        compItem("Light Probe Volume", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<LightProbeVolume>(selectedEntity);
        });
      }
      if (!componentManager.has<Terrain>(selectedEntity) && !componentManager.has<Model>(selectedEntity)) {
        compItem("Terrain", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          Terrain &terrain = componentManager.addInPlace<Terrain>(selectedEntity);
          terrain.path = systemManager.getSystem<SceneSerializer>().freeTerrainPath();
          terrain.edit();
        });
      }
      if (!componentManager.has<Skybox>(selectedEntity)) {
        compItem("Skybox / Environment", [&] { componentManager.addInPlace<Skybox>(selectedEntity); });
      }
      if (!componentManager.has<RigidBody>(selectedEntity) && !componentManager.has<CharacterController>(selectedEntity)) {
        compItem("Rigid Body", [&] { componentManager.addInPlace<RigidBody>(selectedEntity); });
        compItem("Character Controller", [&] { componentManager.addInPlace<CharacterController>(selectedEntity); });
      }
      if (!componentManager.has<Collision>(selectedEntity)) {
        compItem("Collision (AABB)", [&] { componentManager.addInPlace<Collision>(selectedEntity); });
      }
      if (!componentManager.has<Joint>(selectedEntity) && componentManager.has<RigidBody>(selectedEntity)) {
        compItem("Joint", [&] { componentManager.addInPlace<Joint>(selectedEntity); });
      }
      if (!componentManager.has<Hitbox>(selectedEntity)) {
        compItem("Hitbox", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          engine.setHitbox(selectedEntity);
        });
      }
      if (!componentManager.has<NavAgent>(selectedEntity)) {
        compItem("Nav Agent", [&] { componentManager.addInPlace<NavAgent>(selectedEntity); });
      }
      if (!componentManager.has<NavLink>(selectedEntity)) {
        compItem("Nav Link", [&] {
          if (!componentManager.has<Transform>(selectedEntity))
            componentManager.addInPlace<Transform>(selectedEntity);
          componentManager.addInPlace<NavLink>(selectedEntity);
        });
      }
      if (!componentManager.has<Script>(selectedEntity)) {
        compItem("Script", [&] {
          std::string name = "entity";
          if (const Name *entityName = componentManager.tryGet<Name>(selectedEntity))
            name = entityName->name;
          std::transform(name.begin(), name.end(), name.begin(),
                         [](unsigned char c) { return std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_'; });
          componentManager.addInPlace<Script>(selectedEntity, "scripts/" + name + ".lua");
        });
      }
      if (!componentManager.has<AudioSource>(selectedEntity)) {
        compItem("Audio Source", [&] {
          auto &src = componentManager.addInPlace<AudioSource>(selectedEntity);
          src.playing = false;
        });
      }
      if (!componentManager.has<ReverbZone>(selectedEntity))
        compItem("Reverb Zone", [&] { componentManager.addInPlace<ReverbZone>(selectedEntity); });
      if (!componentManager.has<Animator>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Animator", [&] { componentManager.addInPlace<Animator>(selectedEntity); });
      }
      if (!componentManager.has<SpringBones>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Spring Bones", [&] { engine.setSpringBones(selectedEntity, SpringBones()); });
      }
      if (!componentManager.has<AnimationStateMachine>(selectedEntity)) {
        const Model *model = componentManager.tryGet<Model>(selectedEntity);
        if (model && systemManager.getSystem<ResourceSystem>().getMesh(model->meshHandle).getAnimation())
          compItem("Animation State Machine", [&] { componentManager.addInPlace<AnimationStateMachine>(selectedEntity); });
      }
      if (!componentManager.has<Tags>(selectedEntity)) {
        compItem("Tags", [&] { componentManager.addInPlace<Tags>(selectedEntity); });
      }
      if (!componentManager.has<Transform>(selectedEntity)) {
        compItem("Transform", [&] { componentManager.addInPlace<Transform>(selectedEntity); });
      }
      for (const ReflectedComponent &reflected : engine.getReflectedComponents()) {
        if (reflected.add && !reflected.get(componentManager, selectedEntity))
          compItem(reflected.name.c_str(), [&] { reflected.add(componentManager, selectedEntity); });
      }
      if (!anyShown)
        ImGui::TextDisabled("No matching component");
      ImGui::EndPopup();
    }

    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.15f, 0.15f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.2f, 0.2f, 1.0f));
    const std::string deleteLabel =
        m_selection.size() > 1 ? "Delete " + std::to_string(m_selection.size()) + " Entities" : "Delete Entity";
    if (ImGui::Button(deleteLabel.c_str(), ImVec2(-1, 0))) {
      deleteSelected(engine, systemManager, componentManager);
      earlyOut = true;
    }
    ImGui::PopStyleColor(2);
  }

  // Always close BeginChild and End before any return
  ImGui::EndChild();
  ImGui::End();
}

// Returns true if the component was removed (caller should set earlyOut).
bool EditorUISystem::renderCameraInspector(Entity entity, SystemManager &systemManager,
                                           ComponentManager &componentManager, ResourceSystem & /*resourceSystem*/,
                                           SDL_Window * /*window*/) {

  if (!ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  auto &camSys = systemManager.getSystem<CameraSystem>();
  if (ImGui::SmallButton("Remove##ce")) {
    if (camSys.getActiveCamera() == entity) {
      camSys.removeActiveCamera();
    }
    componentManager.removeComponent<Camera>(entity);
    return true;
  }

  ImGui::Separator();
  auto &cam = componentManager.get<Camera>(entity);

  bool camToogle = (camSys.getActiveCamera() == entity);

  ImGui::Checkbox("Active##ce", &camToogle);
  ImGui::SameLine();
  ImGui::Checkbox("Relative to Transform##ce", &cam.isRelative);
  ImGui::DragFloat3("Position##ce", &cam.position.x, 0.1f);
  ImGui::DragFloat("FOV##ce", &cam.fov, 0.5f, 30.0f, 120.0f);
  ImGui::DragFloat("View distance##ce", &cam.viewDistance, 1.0f, 1.0f, 20000.0f, "%.0f");
  ImGui::DragFloat("Shadow distance##ce", &cam.shadowDistance, 1.0f, 1.0f, 2000.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far the sun's shadows go: farther is less sharp up close");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far the camera sees; nothing further is drawn");
  ImGui::DragFloat("Move Speed##ce", &cam.moveSpeed, 0.1f, 0.5f, 20.0f);
  ImGui::DragFloat("Sensitivity##ce", &cam.mouseSensitivity, 0.05f, 0.1f, 5.0f);
  ImGui::DragFloat("Yaw##ce", &cam.yaw, 0.5f);
  ImGui::DragFloat("Pitch##ce", &cam.pitch, 0.5f, -89.0f, 89.0f);

  if (camToogle) {
    camSys.setActiveCamera(entity);
  } else if (camSys.getActiveCamera() == entity) {
    camSys.removeActiveCamera();
  }

  return false;
}

// Returns true if the component was removed (caller should set earlyOut).
bool EditorUISystem::renderParticleInspector(Entity entity, ComponentManager &componentManager) {
  if (!ImGui::CollapsingHeader("ParticleEmitter Emitter", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  if (ImGui::SmallButton("Remove##pe")) {
    componentManager.removeComponent<ParticleEmitter>(entity);
    return true;
  }

  ImGui::Separator();
  auto &p = componentManager.get<ParticleEmitter>(entity);

  ImGui::Checkbox("Active##pe", &p.active);
  ImGui::SameLine();
  ImGui::Checkbox("Additive Blend##pe", &p.additiveBlending);

  ImGui::DragFloat("Emit Rate", &p.emitRate, 1.0f, 1.0f, 10000.0f);
  ImGui::DragFloat("Lifetime", &p.particleLifetime, 0.1f, 0.1f, 100.0f);
  ImGui::DragInt("Max Particles", &p.maxParticles, 1, 10, 50000);
  ImGui::Separator();

  ImGui::Text("Motion");
  int shape = static_cast<int>(p.emissionShape);
  if (ImGui::Combo("Emitter Shape##pe", &shape, "Cone\0Sphere\0Box\0")) {
    p.emissionShape = static_cast<EmissionShape>(shape);
  }

  if (p.emissionShape == EmissionShape::Sphere) {
    ImGui::DragFloat("Sphere Radius##pe", &p.sphereRadius, 0.05f, 0.0f, 100.0f);
  } else if (p.emissionShape == EmissionShape::Box) {
    ImGui::DragFloat3("Box Half Extents##pe", &p.boxHalfExtents.x, 0.05f, 0.0f, 100.0f);
  }

  ImGui::DragFloat("Speed", &p.speed, 0.1f, 0.0f, 100.0f);
  ImGui::DragFloat("Speed Variance", &p.speedVariance, 0.1f, 0.0f, 50.0f);

  if (p.emissionShape != EmissionShape::Sphere) {
    ImGui::DragFloat3("Direction##pe", &p.emitDirection.x, 0.01f);
    ImGui::DragFloat("Spread", &p.spread, 0.01f, 0.0f, 10.0f);
  }

  ImGui::DragFloat3("Offset##pe", &p.offset.x, 0.05f);
  ImGui::DragFloat3("Gravity##pe", &p.gravity.x, 0.05f);
  ImGui::Checkbox("Emit Tangentially##pe", &p.emitTangentially);
  ImGui::DragFloat("Tangent Variance##pe", &p.tangentVariance, 0.01f, 0.0f, 10.0f);
  ImGui::DragFloat("Friction##pe", &p.friction, 0.01f, 0.0f, 5.0f);
  ImGui::Separator();

  ImGui::Text("Appearance");
  ImGui::DragFloat("Size##pe", &p.size, 0.01f, 0.01f, 10.0f);
  ImGui::DragFloat("Size Decay", &p.sizeDecay, 0.1f, 0.0f, 20.0f);
  ImGui::ColorEdit4("Start Color", &p.startColor.x);
  ImGui::ColorEdit4("End Color", &p.endColor.x);
  ImGui::Checkbox("Distance-Based Color##pe", &p.distBasedColor);
  ImGui::DragFloat("Color Radius##pe", &p.colorRadius, 1.0f, 0.1f, 500.0f);
  ImGui::Separator();

  ImGui::Text("Attraction");
  ImGui::Checkbox("Attract Mode##pe", &p.attractMode);
  ImGui::SameLine();
  ImGui::Checkbox("Attract Point Relative##pe", &p.attractPointRelative);
  ImGui::Checkbox("Enable Recycling##pe", &p.enableRecycling);
  ImGui::DragFloat3("Attract Point##pe", &p.attractPoint.x, 0.1f);
  ImGui::DragFloat("Attract Strength##pe", &p.attractStrength, 0.05f, 0.0f, 100.0f);
  ImGui::DragFloat("Tangent Strength##pe", &p.tangentStrength, 0.050f, 0.0f, 100.0f);
  ImGui::DragFloat("Reset Radius##pe", &p.resetRadius, 0.1f, 0.0f, 500.0f);
  ImGui::Separator();

  int alive = static_cast<int>(p.particles.size());
  ImGui::Text("Alive: %d / %d", alive, p.maxParticles);
  ImGui::ProgressBar(p.maxParticles > 0 ? static_cast<float>(alive) / static_cast<float>(p.maxParticles) : 0.0f);

  return false;
}

// Returns true if the component was removed (caller should set earlyOut).
namespace {
// A text field that shows `current` until you type in it; true (with the text) when Enter was pressed. The ID stack
// tells fields apart, so call it inside the PushID of whatever it belongs to.
bool pathField(const char *label, const std::string &current, std::string &typed) {
  struct State {
    std::array<char, 256> text{};
    std::string seen;
  };
  static std::unordered_map<ImGuiID, State> states;
  State &state = states[ImGui::GetID(label)];
  if (state.seen != current) {
    state.seen = current;
    std::snprintf(state.text.data(), state.text.size(), "%s", current.c_str());
  }
  const bool entered = ImGui::InputText(label, state.text.data(), state.text.size(), ImGuiInputTextFlags_EnterReturnsTrue);
  typed = state.text.data();
  return entered;
}

// The last item takes a file from the asset browser of this kind: its path (relative to assets/) when dropped
std::optional<std::string> acceptAssetDrop(AssetBrowser::Kind kind) {
  std::optional<std::string> dropped;
  if (ImGui::BeginDragDropTarget()) {
    const ImGuiPayload *asset = ImGui::GetDragDropPayload();
    if (asset && asset->IsDataType(AssetBrowser::kPayload) && asset->Data &&
        AssetBrowser::classify(static_cast<const char *>(asset->Data)) == kind &&
        ImGui::AcceptDragDropPayload(AssetBrowser::kPayload))
      dropped = static_cast<const char *>(asset->Data);
    ImGui::EndDragDropTarget();
  }
  return dropped;
}

bool nameHasColor(const std::string &name) {
  std::string lower = name;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  return lower.find("color") != std::string::npos || lower.find("colour") != std::string::npos;
}
} // namespace

bool EditorUISystem::renderModelInspector(Engine &engine, Entity entity, ComponentManager &componentManager,
                                          ResourceSystem &resourceSystem, RenderSystem &renderSystem,
                                          SDL_Window *window) {
  // The Model component: its parts, how it is drawn and culled, and each part's material
  if (!ImGui::CollapsingHeader("Model", ImGuiTreeNodeFlags_DefaultOpen))
    return false;

  if (ImGui::SmallButton("Remove##model")) {
    componentManager.removeComponent<Model>(entity);
    renderSystem.markBatchesDirty();
    return true;
  }

  ImGui::Separator();
  auto &model = componentManager.get<Model>(entity);
  const Mesh &mesh = resourceSystem.getMesh(model.meshHandle);
  const auto &submeshes = mesh.getSubmeshes();

  constexpr int kSlotCount = 6;
  const char *labels[kSlotCount] = {"Diffuse", "Normal", "Emission", "Metal/Rough", "Occlusion", "Height"};
  const TextureSlot slots[kSlotCount] = {TextureSlot::Diffuse,           TextureSlot::Normal,
                                         TextureSlot::Emission,          TextureSlot::MetallicRoughness,
                                         TextureSlot::Occlusion,         TextureSlot::Height};
  // The texture a material has in a slot (0: none; a solid color is no texture here, it is the Color)
  const auto textureOf = [&](const Material &material, int slot) -> GLuint {
    const GLuint texture = slot == 0   ? (material.hasDiffuseTexture() ? material.getDiffuse() : 0)
                           : slot == 1 ? material.getNormal()
                           : slot == 2 ? material.getEmission()
                           : slot == 3 ? material.getMetallicRoughness()
                           : slot == 4 ? material.getOcclusion()
                                       : material.getHeight();
    if (!texture || Material::isDefaultTexture(texture))
      return GLuint(0);
    return resourceSystem.getTexturePath(texture).rfind("solid_", 0) == 0 ? 0 : texture;
  };
  // A texture as an asset path ("" when it has no file: embedded in the model)
  const auto assetPathOf = [&](GLuint texture) -> std::string {
    std::string path = texture ? EngineConfig::relativePath(resourceSystem.getTexturePath(texture)) : std::string();
    if (path.rfind(EngineConfig::ASSETS_PREFIX, 0) == 0)
      path.erase(0, EngineConfig::ASSETS_PREFIX.size());
    return path;
  };

  ImGui::Text("%zu parts", submeshes.size());

  // Levels of detail: simplified versions made when the model loads, chosen by distance (Settings > LOD bias)
  if (mesh.lodCount() > 1) {
    ImGui::Checkbox("Level of detail", &model.lod);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Drawn with fewer triangles when far enough that the difference is under a pixel");
    std::string triangles;
    for (int level = 0; level < mesh.lodCount(); ++level)
      triangles += (level ? " / " : "") + std::to_string(mesh.lodTriangles(level));
    ImGui::Text("%d levels: %s triangles", mesh.lodCount(), triangles.c_str());
    ImGui::Text("Drawn at level %d", model.lod ? std::min(model.lodLevel, mesh.lodCount() - 1) : 0);
  } else {
    ImGui::TextDisabled("No levels of detail (%u triangles)", mesh.lodTriangles(0));
  }

  // Occlusion culling (Settings > Occlusion culling): what this model hides, and whether it can be hidden
  {
    int occluder = static_cast<int>(model.occluder);
    if (ImGui::Combo("Occluder", &occluder, "Auto\0Always\0Never\0"))
      model.occluder = static_cast<OccluderMode>(occluder);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Whether this model hides what is behind it from the occlusion culling. Auto: large, opaque, "
                        "static ones (no body or a static one). Always: also small or moving ones. Never: not even "
                        "when large. Skinned, see-through and custom-shaded models never do.");
    ImGui::Checkbox("Occludable", &model.occludable);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Not drawn when fully hidden behind occluders. Turn off for what must always be drawn.");
    const char *impostors[] = {model.drawnAsImpostor ? "Auto (a picture now)" : "Auto", "Yes", "No"};
    const bool impostorsOpen = ImGui::BeginCombo("Impostor", impostors[static_cast<int>(model.impostor)]);
    const bool impostorHovered = ImGui::IsItemHovered();
    if (impostorsOpen) {
      for (int i = 0; i < IM_ARRAYSIZE(impostors); ++i)
        if (ImGui::Selectable(i == 0 ? "Auto" : impostors[i], static_cast<int>(model.impostor) == i))
          for (Entity each : m_selection)
            if (Model *other = componentManager.tryGet<Model>(each))
              other->impostor = static_cast<ImpostorMode>(i);
      ImGui::EndCombo();
    }
    if (impostorHovered)
      ImGui::SetTooltip("Whether it is drawn as a flat picture of itself when far away, which costs almost nothing.\n"
                        "The pictures are made by the engine. Auto: when the models like it have triangles enough\n"
                        "to be worth it. Yes: always. No: never. Animated and see-through models never are.\n"
                        "With several models selected, it changes them all.");
    const bool isStatic = engine.isStaticModel(selectedEntity);
    const char *statics[] = {isStatic ? "Auto (static)" : "Auto (moves)", "Yes", "No"};
    const bool staticsOpen = ImGui::BeginCombo("Static", statics[static_cast<int>(model.staticMode)]);
    const bool staticHovered = ImGui::IsItemHovered();
    if (staticsOpen) {
      for (int i = 0; i < IM_ARRAYSIZE(statics); ++i)
        if (ImGui::Selectable(i == 0 ? "Auto" : statics[i], static_cast<int>(model.staticMode) == i))
          for (Entity each : m_selection)
            if (Model *other = componentManager.tryGet<Model>(each))
              other->staticMode = static_cast<StaticMode>(i);
      ImGui::EndCombo();
    }
    if (staticHovered)
      ImGui::SetTooltip("Whether baked lighting sees it: light bounces off it, and it blocks light.\n"
                        "Auto: yes, unless it has a script, an animation, a moving body... or hangs from something\n"
                        "that does. Yes: always. No: never, for what something else moves (a door a lever opens).\n"
                        "With several models selected, it changes them all.");
    if (isStatic) {
      ImGui::DragFloat("Lightmap scale", &model.lightmapScale, 0.05f, 0.0f, 16.0f, "%.2f");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Resolution of its lightmap, times the scene's. 0: no lightmap, lit by the light probes\n"
                          "(enough for something small).");
    }
  }

  if (ImGui::DragFloat("Opacity", &model.opacity, 0.01f, 0.0f, 1.0f, "%.2f"))
    renderSystem.markBatchesDirty();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The whole model's opacity, for this entity only");

  GameEntity gameEntity(engine, entity);
  // A material file dropped on a Material field (or typed in it) gives the part, or every part, the file's shared
  // material; X gives back the model file's own. A scene edit.
  const auto materialField = [&](const char *id, const std::string &current, int part) {
    ImGui::PushID(id);
    std::string typed;
    ImGui::SetNextItemWidth(ui(200.0f));
    const bool entered = pathField("##material", current, typed);
    const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Material);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A material file (.mat.json): drop one from the asset browser, or type its path.\n"
                        "Every part using a file shares its material: changing it changes them all.");
    ImGui::SameLine();
    const bool clear = !current.empty() && ImGui::Button("X");
    if (clear && ImGui::IsItemHovered())
      ImGui::SetTooltip("Back to the model file's own material");
    if (dropped || (entered && typed != current) || clear) {
      engine.beginCheckpoint();
      gameEntity.setMaterial(clear ? std::string() : dropped ? *dropped : typed, part);
    }
    ImGui::PopID();
  };
  if (model.materialHandles.size() > 1) {
    std::string shared = resourceSystem.getMaterialFile(entity, 0);
    for (size_t i = 1; i < model.materialHandles.size() && !shared.empty(); ++i)
      if (resourceSystem.getMaterialFile(entity, static_cast<int>(i)) != shared)
        shared.clear();
    ImGui::TextUnformatted("Material of every part");
    materialField("all", shared, -1);
  }

  // One change to part i. On a material file's shared material it goes to the file's material, which every part using
  // the file shows: an asset edit (one undo step per drag, "*" until Save). Otherwise it goes to this entity's part, a
  // scene edit (a part sharing the model's material gets a copy of its own first).
  const auto editPart = [&](size_t i, const std::function<void()> &change) {
    const std::string file = resourceSystem.materialFilePath(model.materialHandles[i]);
    if (file.empty()) {
      change();
      renderSystem.markBatchesDirty();
      return;
    }
    // A step still open for something else (another file, another kind of asset) is closed first, so this edit does
    // not land in it
    if (m_assetHistory.editing() &&
        (m_assetHistory.pending().kind != "material" || m_assetHistory.pending().asset != file)) {
      if (m_assetHistory.pending().kind == "material") {
        const std::string other = m_assetHistory.pending().asset;
        if (m_assetHistory.commitEdit(resourceSystem.materialFileJson(other), m_materialDirty.count(other) > 0, true,
                                      engine.undoSequence()))
          engine.clearRedo();
      } else {
        m_assetHistory.cancelEdit();
      }
    }
    if (!m_assetHistory.editing()) {
      AssetHistory::Step step;
      step.kind = "material";
      step.asset = file;
      step.before = resourceSystem.materialFileJson(file);
      step.dirtyBefore = m_materialDirty.count(file) > 0;
      m_assetHistory.beginEdit(std::move(step));
    }
    change();                                                              // onto a copy for this entity...
    resourceSystem.setMaterialFileValues(file, model.materialHandles[i]); // ...which the file's material takes
    resourceSystem.setMaterial(entity, static_cast<int>(i), file);         // and the part shares it again
    m_materialDirty.insert(file);
    renderSystem.markBatchesDirty();
  };

  for (size_t i = 0; i < model.materialHandles.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    const int part = static_cast<int>(i);
    const std::string &partName = i < submeshes.size() ? submeshes[i].name : std::string();
    const std::string file = resourceSystem.materialFilePath(model.materialHandles[i]);
    const std::string source = resourceSystem.getMaterial(model.materialHandles[i]).getSourceFile();
    const bool dirty = !file.empty() && m_materialDirty.count(file) > 0;
    std::string title = std::to_string(i) + ": " + (partName.empty() ? "part" : partName);
    if (!source.empty())
      title += "  [" + std::filesystem::path(source).filename().string() + (file.empty() ? ", own copy" : "") +
               (dirty ? "*" : "") + "]";
    if (!model.isPartVisible(i))
      title += " (hidden)";
    const bool hasShader = !resourceSystem.getMaterial(model.materialHandles[i]).getShaderPath().empty();
    // A lone part, or one with a custom shader, starts open
    const bool open = ImGui::TreeNodeEx((title + "###part").c_str(),
                                        hasShader || model.materialHandles.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen
                                                                                       : ImGuiTreeNodeFlags_None);
    if (!open) {
      ImGui::PopID();
      continue;
    }
    bool partVisible = model.isPartVisible(i);
    if (ImGui::Checkbox("Visible", &partVisible)) {
      engine.beginCheckpoint();
      engine.setPartVisible(entity, partVisible, part);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Draws this part (and its shadow) or not; saved with the scene");

    // Which material it is: a file's shared one, this entity's copy of one, or the model file's own
    ImGui::SeparatorText("Material");
    materialPreviewImage(model.materialHandles[i], ui(64.0f));
    ImGui::SameLine();
    ImGui::BeginGroup();
    materialField("part", source, part);
    ImGui::EndGroup();
    if (!file.empty()) {
      ImGui::TextDisabled("Shared by %d part(s): changes here change them all%s", resourceSystem.materialFileUsers(file),
                          dirty ? " (not saved)" : "");
      if (ImGui::Button("Save##material")) {
        if (resourceSystem.saveMaterialFile(model.materialHandles[i], file))
          m_materialDirty.erase(file);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Writes %s", file.c_str());
      if (dirty) {
        ImGui::SameLine();
        if (ImGui::Button("Revert##material")) {
          // One undo step: Ctrl+Z brings the changes back
          AssetHistory::Step step;
          step.kind = "material";
          step.asset = file;
          step.before = resourceSystem.materialFileJson(file);
          step.dirtyBefore = true;
          if (resourceSystem.reloadMaterialFile(file)) {
            step.after = resourceSystem.materialFileJson(file);
            step.dirtyAfter = false;
            m_assetHistory.push(std::move(step), engine.undoSequence());
            engine.clearRedo();
            m_materialDirty.erase(file);
            renderSystem.markBatchesDirty();
          }
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Reads the file again, dropping the changes not saved");
      }
      ImGui::SameLine();
      if (ImGui::Button("Make unique")) {
        engine.beginCheckpoint();
        resourceSystem.ensureOwnMaterial(model.materialHandles[i]);
        renderSystem.markBatchesDirty();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Gives this entity a copy of the material, to change it here alone (saved in the scene)");
    } else if (!source.empty()) {
      ImGui::TextDisabled("This entity's own copy of the file (its changes are saved in the scene)");
      if (ImGui::Button("Use the file again")) {
        engine.beginCheckpoint();
        gameEntity.setMaterial(source, part);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Shares the file's material again, dropping this entity's changes");
      ImGui::SameLine();
      if (ImGui::Button("Save as material file...")) {
        m_saveMaterialDialog.request = true;
        m_saveMaterialDialog.entity = entity;
        m_saveMaterialDialog.part = part;
        m_saveMaterialDialog.error.clear();
        const Material &cur = resourceSystem.getMaterial(model.materialHandles[i]);
        m_saveMaterialDialog.hasEmbeddedTextures = false;
        for (int t = 0; t < kSlotCount; ++t) {
          const GLuint tex = textureOf(cur, t);
          if (tex && assetPathOf(tex).empty())
            m_saveMaterialDialog.hasEmbeddedTextures = true;
        }
        std::string suggested = std::filesystem::path(source).stem().string();
        if (suggested.size() > 4 && suggested.compare(suggested.size() - 4, 4, ".mat") == 0)
          suggested.erase(suggested.size() - 4);
        std::strncpy(m_saveMaterialDialog.name, suggested.c_str(), sizeof(m_saveMaterialDialog.name) - 1);
        m_saveMaterialDialog.name[sizeof(m_saveMaterialDialog.name) - 1] = '\0';
      }
    } else {
      ImGui::TextDisabled("The model file's own material (changes are this entity's, saved in the scene)");
      if (ImGui::Button("Save as material file...")) {
        m_saveMaterialDialog.request = true;
        m_saveMaterialDialog.entity = entity;
        m_saveMaterialDialog.part = part;
        m_saveMaterialDialog.error.clear();
        const Material &cur = resourceSystem.getMaterial(model.materialHandles[i]);
        m_saveMaterialDialog.hasEmbeddedTextures = false;
        for (int t = 0; t < kSlotCount; ++t) {
          const GLuint tex = textureOf(cur, t);
          if (tex && assetPathOf(tex).empty())
            m_saveMaterialDialog.hasEmbeddedTextures = true;
        }
        std::string suggested = !partName.empty() ? partName : std::string("Material");
        if (suggested == "Material")
          if (const Name *n = componentManager.tryGet<Name>(entity); n && !n->name.empty())
            suggested = n->name;
        std::strncpy(m_saveMaterialDialog.name, suggested.c_str(), sizeof(m_saveMaterialDialog.name) - 1);
        m_saveMaterialDialog.name[sizeof(m_saveMaterialDialog.name) - 1] = '\0';
      }
    }

    // The values below are read once: an edit may give the part another material
    const Material values = resourceSystem.getMaterial(model.materialHandles[i]);

    // The shader: the standard one, or a custom surface shader file (listed when the list opens)
    ImGui::SeparatorText("Shader");
    {
      const std::string current = values.getShaderPath();
      std::optional<std::string> chosen;
      ImGui::SetNextItemWidth(ui(220.0f));
      if (ImGui::BeginCombo("##shader", current.empty() ? "Standard" : current.c_str())) {
        if (ImGui::IsWindowAppearing())
          m_shaderChoices = AssetBrowser::listFiles(AssetBrowser::Kind::Shader);
        if (ImGui::Selectable("Standard", current.empty()))
          chosen = std::string();
        for (const std::string &path : m_shaderChoices)
          if (ImGui::Selectable(path.c_str(), path == current))
            chosen = path;
        ImGui::EndCombo();
      }
      if (const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Shader))
        chosen = dropped;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Standard: the engine's lit shader. A .glsl file adds its surface() and/or vertex() to it\n"
                          "(see shaders/examples), a .shadergraph.json does it with nodes; drop one from the asset\n"
                          "browser or pick it here.");
      if (isShaderGraphPath(current)) {
        ImGui::SameLine();
        if (ImGui::Button("Edit graph"))
          openShaderGraph(engine, current);
      }
      if (chosen && *chosen != current)
        editPart(i, [&]() { resourceSystem.setShader(entity, part, *chosen); });

      // The shader's own uniforms, found by reading its file
      if (!current.empty()) {
        const CustomShader *custom = resourceSystem.findCustomShader(current);
        if (!custom || !custom->ok) {
          ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Does not compile (see the log): drawn with the standard shader");
        } else {
          for (const ShaderParamDecl &decl : custom->code.params) {
            ImGui::PushID(decl.name.c_str());
            const ShaderValue now = resourceSystem.getShaderParam(entity, part, decl.name).value_or(shaderParamDefault(decl));
            const char *label = decl.name.c_str();
            bool changed = false;
            ShaderValue edited = now;
            switch (decl.type) {
            case ShaderParamType::Float: {
              float v = shaderValueAsVec4(now).x;
              changed = ImGui::DragFloat(label, &v, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec2: {
              glm::vec2 v(shaderValueAsVec4(now));
              changed = ImGui::DragFloat2(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec3: {
              glm::vec3 v(shaderValueAsVec4(now));
              changed = nameHasColor(decl.name) ? ImGui::ColorEdit3(label, &v.x, ImGuiColorEditFlags_Float)
                                                : ImGui::DragFloat3(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Vec4: {
              glm::vec4 v = shaderValueAsVec4(now);
              changed = nameHasColor(decl.name) ? ImGui::ColorEdit4(label, &v.x, ImGuiColorEditFlags_Float)
                                                : ImGui::DragFloat4(label, &v.x, 0.01f);
              edited = v;
              break;
            }
            case ShaderParamType::Texture: {
              std::string typedTexture;
              const std::string *shown = std::get_if<std::string>(&now);
              ImGui::SetNextItemWidth(ui(180.0f));
              changed = pathField("##texture", shown ? *shown : std::string(), typedTexture);
              const std::optional<std::string> droppedTexture = acceptAssetDrop(AssetBrowser::Kind::Texture);
              ImGui::SameLine();
              const bool clear = ImGui::Button("X");
              ImGui::SameLine();
              ImGui::TextUnformatted(label);
              if (droppedTexture || clear)
                typedTexture = clear ? std::string() : *droppedTexture;
              changed = changed || droppedTexture || clear;
              edited = typedTexture;
              break;
            }
            }
            if (changed)
              editPart(i, [&]() { resourceSystem.setShaderParam(entity, part, decl.name, edited); });
            ImGui::PopID();
          }
        }
      }
    }

    // The textures: a picture of each, a texture dropped from the asset browser (or picked) on it to set it, X to clear
    ImGui::SeparatorText("Textures");
    {
      const std::string fillId = "fill_folder_" + std::to_string(i);
      std::string pickedFolder;
      {
        PickedFile &picked = pickedFile();
        std::lock_guard<std::mutex> lock(picked.mutex);
        if (picked.age >= 0 && picked.id == fillId) {
          pickedFolder = picked.path;
          picked.age = -1;
        }
      }
      if (!pickedFolder.empty()) {
        const std::vector<TextureSet> sets = scanTextureSetsInFolder(pickedFolder);
        if (sets.empty()) {
          setStatus("No texture set found in that folder", true);
        } else if (sets.size() == 1) {
          applyTextureSetToPart(engine, entity, part, sets[0]);
        } else {
          m_textureSetPicker = {true, entity, part, sets};
        }
      }
      if (ImGui::SmallButton("Fill from folder")) {
        // If the part already has a texture with a file path, try its folder and set first
        std::string existingTex;
        for (int s = 0; s < kSlotCount && existingTex.empty(); ++s) {
          if (const GLuint tex = textureOf(values, s)) {
            const std::string p = resourceSystem.getTexturePath(tex);
            if (!p.empty() && p.rfind("solid_", 0) != 0)
              existingTex = PathUtils::normalizeSeparators(EngineConfig::resolveAsset(p));
          }
        }
        bool filled = false;
        if (!existingTex.empty()) {
          const std::string folder =
              PathUtils::normalizeSeparators(std::filesystem::path(existingTex).parent_path().string());
          const std::vector<TextureSet> sets = scanTextureSetsInFolder(folder);
          const TextureFileMatch m = classifyTextureFile(existingTex);
          for (const TextureSet &s : sets) {
            if (s.diffuse == existingTex || s.normal == existingTex || s.roughness == existingTex ||
                s.metallic == existingTex || s.occlusion == existingTex || s.orm == existingTex ||
                s.emission == existingTex || s.height == existingTex || (m.slot != TextureSetSlot::None && s.name == m.setName)) {
              applyTextureSetToPart(engine, entity, part, s);
              filled = true;
              break;
            }
          }
        }
        if (!filled)
          SDL_ShowOpenFolderDialog(fileDialogCallback, new std::string(fillId), window, nullptr, false);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Fills every texture slot from matching file names in the texture's folder (or a folder you pick);\n"
                          "a slot the set has no file for is cleared, and files from outside the project are copied in");
    }
    for (int t = 0; t < kSlotCount; ++t) {
      ImGui::PushID(t);
      const GLuint texture = textureOf(values, t);
      const float side = ui(36.0f);
      if (texture)
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(side, side));
      else
        ImGui::Button("##none", ImVec2(side, side));
      std::optional<std::string> chosen = acceptAssetDrop(AssetBrowser::Kind::Texture);
      if (texture && ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(ui(192.0f), ui(192.0f)));
        ImGui::EndTooltip();
      }
      ImGui::SameLine();
      ImGui::BeginGroup();
      ImGui::TextUnformatted(labels[t]);
      const std::string path = assetPathOf(texture);
      ImGui::TextDisabled("%s", !texture ? "none: drop a texture here" : path.empty() ? "(inside the model file)" : path.c_str());
      ImGui::EndGroup();
      if (const std::optional<std::string> dropped = acceptAssetDrop(AssetBrowser::Kind::Texture))
        chosen = dropped;
      char picked[512] = "";
      pickFileButton((std::string("pick_") + std::to_string(i) + "_" + labels[t]).c_str(), picked, sizeof(picked), window);
      if (picked[0])
        chosen = copyTextureIntoAssets(std::string(picked));
      if (texture) {
        ImGui::SameLine();
        if (ImGui::Button("X"))
          editPart(i, [&]() { resourceSystem.removeTexture(entity, part, slots[t]); });
        if (t == 1 && !resourceSystem.getTexturePath(texture).empty()) {
          ImGui::SameLine();
          if (ImGui::Button("Flip green")) {
            // Toggles: a "<name>_flipped" goes back to "<name>" when that file is beside it; otherwise "<name>_flipped"
            // is written (or reused while newer than its source, so a texture already loaded from it is not stale)
            const std::filesystem::path source(EngineConfig::resolveAsset(resourceSystem.getTexturePath(texture)));
            const std::string stem = source.stem().string();
            const std::string kFlippedSuffix = "_flipped";
            std::string flipped;
            std::error_code ec;
            if (stem.size() > kFlippedSuffix.size() &&
                stem.compare(stem.size() - kFlippedSuffix.size(), kFlippedSuffix.size(), kFlippedSuffix) == 0) {
              const std::string baseStem = stem.substr(0, stem.size() - kFlippedSuffix.size());
              for (const char *ext : {".png", ".jpg", ".jpeg", ".tga", ".bmp"}) {
                const std::filesystem::path original = source.parent_path() / (baseStem + ext);
                if (std::filesystem::exists(original, ec)) {
                  flipped = PathUtils::normalizeSeparators(original.string());
                  break;
                }
              }
            }
            if (flipped.empty())
              flipped = flipNormalGreen(PathUtils::normalizeSeparators(source.string()), kFlippedSuffix, true);
            if (!flipped.empty()) {
              editPart(i, [&]() { resourceSystem.setTexture(entity, part, TextureSlot::Normal, flipped); });
              setStatus("Flipped normal green channel");
            } else {
              setStatus("Could not flip normal map", true);
            }
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Inverts the green channel (DirectX <-> OpenGL) into <name>_flipped.png");
        }
      }
      if (chosen)
        editPart(i, [&]() { resourceSystem.setTexture(entity, part, slots[t], *chosen); });
      ImGui::PopID();
    }

    ImGui::SeparatorText("Surface");
    // A texture's tint, or the color itself without one
    if (textureOf(values, 0)) {
      glm::vec4 tint = values.getBaseColorFactor();
      if (ImGui::ColorEdit4("Tint", &tint.x))
        editPart(i, [&]() { resourceSystem.setTint(entity, part, tint); });
    } else {
      glm::vec3 color = values.getDiffuseColor();
      if (ImGui::ColorEdit3("Color", &color.x))
        editPart(i, [&]() { resourceSystem.setSolidColor(entity, part, color); });
    }
    float metallic = values.getMetallic();
    if (ImGui::SliderFloat("Metallic", &metallic, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setMetallic(entity, part, metallic); });
    float roughness = values.getRoughness();
    if (ImGui::SliderFloat("Roughness", &roughness, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setRoughness(entity, part, roughness); });
    glm::vec3 emissionColor = values.getEmissionColor();
    float emissionStrength = values.getEmissionStrength();
    if (ImGui::ColorEdit3("Emission", &emissionColor.x))
      editPart(i, [&]() { resourceSystem.setEmission(entity, part, emissionColor, emissionStrength); });
    if (ImGui::DragFloat("Emission strength", &emissionStrength, 0.1f, 0.0f, 50.0f))
      editPart(i, [&]() { resourceSystem.setEmission(entity, part, emissionColor, emissionStrength); });
    bool unlit = values.isUnlit();
    if (ImGui::Checkbox("Unlit", &unlit))
      editPart(i, [&]() { resourceSystem.setUnlit(entity, part, unlit); });
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Its own color, with no lights, shadows or sky light");
    bool screenReflections = values.screenReflections();
    if (ImGui::Checkbox("Screen reflections", &screenReflections))
      editPart(i, [&]() { resourceSystem.setScreenReflections(entity, part, screenReflections); });
    float refraction = values.getRefraction();
    if (ImGui::SliderFloat("Refraction", &refraction, 0.0f, 1.0f))
      editPart(i, [&]() { resourceSystem.setRefraction(entity, part, refraction); });
    if (textureOf(values, 5)) {
      float heightScale = values.getHeightScale();
      if (ImGui::SliderFloat("Height scale", &heightScale, 0.0f, Material::kMaxHeightScale, "%.3f"))
        editPart(i, [&]() { resourceSystem.setHeightScale(entity, part, heightScale); });
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How deep the height map makes the surface look, in texture coordinates (0 turns it off).\n"
                          "Standard shader only: not with a custom shader or an alpha cutout");
    }

    ImGui::TreePop();
    ImGui::PopID();
  }

  return false;
}

std::string EditorUISystem::savePartAsMaterialFile(Engine &engine, Entity entity, int part, const std::string &name,
                                                   const std::string &folder) {
  const Model *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return {};
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  const uint32_t handle = model->materialHandles[static_cast<size_t>(part)];
  const bool isAbs = !folder.empty() && std::filesystem::path(folder).is_absolute();
  const std::string folderDisk = isAbs ? folder : EngineConfig::resolveAsset(folder);
  const std::string diskPath = MaterialFile::uniquePath(folderDisk, name, ".mat.json");
  std::string savePath;
  if (isAbs) {
    savePath = diskPath;
  } else {
    std::string relFolder = PathUtils::normalizeSeparators(folder);
    while (!relFolder.empty() && relFolder.back() == '/')
      relFolder.pop_back();
    const std::string filename = std::filesystem::path(diskPath).filename().generic_string();
    savePath = relFolder.empty() ? filename : (relFolder + "/" + filename);
  }
  if (!resourceSystem.saveMaterialFile(handle, savePath))
    return {};
  engine.beginCheckpoint();
  if (!GameEntity(engine, entity).setMaterial(savePath, part))
    return {};
  return savePath;
}

void EditorUISystem::renderSaveMaterialDialog(Engine &engine) {
  constexpr const char *kTitle = "Save as material file";
  if (m_saveMaterialDialog.request) {
    m_saveMaterialDialog.request = false;
    if (!engine.isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Saved in assets/materials/");
  if (m_saveMaterialDialog.hasEmbeddedTextures)
    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.3f, 1.0f),
                       "Some textures are inside the model file: use Extract on the model first");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  const bool entered = ImGui::InputText("Name", m_saveMaterialDialog.name, sizeof(m_saveMaterialDialog.name),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
  if (!m_saveMaterialDialog.error.empty())
    ImGui::TextColored(ImVec4(0.9f, 0.4f, 0.3f, 1.0f), "%s", m_saveMaterialDialog.error.c_str());

  const bool empty = m_saveMaterialDialog.name[0] == '\0';
  ImGui::BeginDisabled(empty);
  const bool save = ImGui::Button("Save");
  ImGui::EndDisabled();
  if ((save || entered) && !empty) {
    const std::string written =
        savePartAsMaterialFile(engine, m_saveMaterialDialog.entity, m_saveMaterialDialog.part, m_saveMaterialDialog.name);
    if (!written.empty()) {
      m_assets.refresh();
      m_assets.reveal(written);
      setStatus("Saved " + written);
      ImGui::CloseCurrentPopup();
    } else {
      m_saveMaterialDialog.error = "Could not write the material file";
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void EditorUISystem::applyTextureSetToPart(Engine &engine, Entity entity, int part, const TextureSet &set) {
  auto *model = engine.tryGet<Model>(entity);
  if (!model || part < 0 || static_cast<size_t>(part) >= model->materialHandles.size())
    return;
  auto &resourceSystem = engine.getSystemManager().getSystem<ResourceSystem>();
  auto &renderSystem = engine.getSystemManager().getSystem<RenderSystem>();
  // Files from outside the project are copied in first, so the scene and the material file keep project paths
  const PreparedTextureSet prep = prepareTextureSet(copyTextureSetIntoAssets(set));
  const std::string file = resourceSystem.materialFilePath(model->materialHandles[static_cast<size_t>(part)]);

  if (file.empty()) {
    engine.beginCheckpoint();
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
  } else {
    // One undo step in AssetHistory for the whole fill
    AssetHistory::Step step;
    step.kind = "material";
    step.asset = file;
    step.before = resourceSystem.materialFileJson(file);
    step.dirtyBefore = m_materialDirty.count(file) > 0;
    applyPreparedTextureSet(resourceSystem, entity, part, prep);
    resourceSystem.setMaterialFileValues(file, model->materialHandles[static_cast<size_t>(part)]);
    resourceSystem.setMaterial(entity, part, file);
    m_materialDirty.insert(file);
    step.after = resourceSystem.materialFileJson(file);
    step.dirtyAfter = true;
    m_assetHistory.push(std::move(step), engine.undoSequence());
    engine.clearRedo();
  }
  renderSystem.markBatchesDirty();

  std::string status = "Filled textures from set \"" + (prep.setName.empty() ? std::string("default") : prep.setName) + "\"";
  if (prep.flippedDirectXNormal)
    status += " (flipped DirectX normal)";
  if (prep.packedMetallicRoughness)
    status += " (packed _mr.png)";
  if (!prep.warnings.empty()) {
    status += ": " + prep.warnings.front();
    if (prep.warnings.size() > 1)
      status += " (+" + std::to_string(prep.warnings.size() - 1) + " more in the log)";
  }
  setStatus(status);
}

void EditorUISystem::renderTextureSetPicker(Engine &engine) {
  constexpr const char *kTitle = "Choose texture set";
  if (m_textureSetPicker.request) {
    m_textureSetPicker.request = false;
    if (!engine.isTesting())
      ImGui::OpenPopup(kTitle);
  }
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    return;

  ImGui::TextDisabled("Several texture sets were found in that folder:");
  for (const TextureSet &s : m_textureSetPicker.sets) {
    const std::string label = s.name.empty() ? std::string("(unnamed)") : s.name;
    if (ImGui::Selectable(label.c_str())) {
      applyTextureSetToPart(engine, m_textureSetPicker.entity, m_textureSetPicker.part, s);
      ImGui::CloseCurrentPopup();
    }
  }
  if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

namespace {
// The surface in the middle of the view, where something new made from a menu goes
std::optional<RayHit> viewCenterSurface(Engine &engine) {
  if (const Camera *camera = engine.getActiveCamera())
    return engine.raycastModels(camera->position, glm::normalize(camera->front), 100.0f);
  return std::nullopt;
}

glm::vec3 spawnPositionFor(Engine &engine, Entity parent) {
  if (parent != -1)
    return glm::vec3(0.0f);
  if (const Camera *camera = engine.getActiveCamera())
    return camera->position + glm::normalize(camera->front) * 5.0f;
  return glm::vec3(0.0f);
}

std::string normalizePickedAssetPath(const std::string &picked) {
  std::error_code ec;
  const std::filesystem::path abs = std::filesystem::weakly_canonical(picked, ec);
  if (ec)
    return picked;
  auto tryRoot = [&](const std::string &rootStr) -> std::optional<std::string> {
    if (rootStr.empty())
      return std::nullopt;
    std::error_code rootEc;
    const std::filesystem::path root = std::filesystem::weakly_canonical(rootStr, rootEc);
    if (rootEc)
      return std::nullopt;
    const std::filesystem::path rel = std::filesystem::relative(abs, root, rootEc);
    if (rootEc || rel.empty())
      return std::nullopt;
    const std::string relStr = rel.generic_string();
    if (relStr.rfind("..", 0) == 0)
      return std::nullopt;
    return std::string(EngineConfig::ASSETS_PREFIX) + relStr;
  };
  if (auto r = tryRoot(EngineConfig::resolvePath("../assets")))
    return *r;
  if (auto r = tryRoot(EngineConfig::extraAssetsDir()))
    return *r;
  return picked;
}

void attachOrPlaceInScene(Engine &engine, SystemManager &systemManager, ComponentManager &componentManager,
                          Entity entity, Entity parent, const std::string &scenePath) {
  if (entity == -1)
    return;
  if (parent != -1) {
    auto &transformSystem = systemManager.getSystem<TransformSystem>();
    transformSystem.setParent(componentManager, entity, parent);
    transformSystem.setLocalTransform(componentManager, entity, Transform{});
  } else if (!scenePath.empty()) {
    engine.moveToScene(entity, scenePath);
  }
}
} // namespace

void EditorUISystem::pollPendingFileCreate(Engine &engine, SystemManager &systemManager,
                                           ComponentManager &componentManager) {
  if (m_pendingFileCreate.kind == PendingFileCreate::Kind::None)
    return;
  std::string path;
  {
    PickedFile &picked = pickedFile();
    std::lock_guard<std::mutex> lock(picked.mutex);
    if (picked.age >= 0 && picked.id == "create_entity_file") {
      path = picked.path;
      picked.age = -1;
    }
  }
  if (path.empty())
    return;

  const PendingFileCreate req = m_pendingFileCreate;
  m_pendingFileCreate = {};
  if (engine.isTesting())
    return;

  const std::string assetPath = normalizePickedAssetPath(path);
  if (req.kind == PendingFileCreate::Kind::AttachModel) {
    if (req.parent != -1 && engine.getEntityManager().isAlive(req.parent)) {
      engine.beginCheckpoint();
      if (!componentManager.has<Transform>(req.parent))
        componentManager.addInPlace<Transform>(req.parent);
      auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
      const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
      auto modelData = resourceSystem.loadModel(assetPath, shader);
      if (Model *existing = componentManager.tryGet<Model>(req.parent)) {
        existing->meshHandle = modelData.meshHandle;
        existing->materialHandles = std::move(modelData.materialHandles);
      } else {
        componentManager.addInPlace<Model>(req.parent, modelData.meshHandle, std::move(modelData.materialHandles),
                                           1.0f);
      }
      systemManager.getSystem<RenderSystem>().markBatchesDirty();
      engine.endCheckpoint();
    }
    return;
  }

  const glm::vec3 pos = spawnPositionFor(engine, req.parent);
  engine.beginCheckpoint();
  Entity created = -1;
  if (req.kind == PendingFileCreate::Kind::Prefab) {
    created = engine.instantiate(assetPath, pos);
  } else if (req.kind == PendingFileCreate::Kind::Model) {
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
    const std::string name = std::filesystem::path(assetPath).stem().string();
    created = engine.entities()
                  .create(name.empty() ? std::string("Model") : name)
                  .withModel(assetPath, pos, glm::vec3(0.0f), glm::vec3(1.0f), shader)
                  .build();
    systemManager.getSystem<RenderSystem>().markBatchesDirty();
  }
  if (created != -1 && req.parent == -1)
    if (const auto surface = viewCenterSurface(engine))
      restOnSurface(engine, created, surface->point, surface->normal);
  attachOrPlaceInScene(engine, systemManager, componentManager, created, req.parent, req.scenePath);
  engine.endCheckpoint();
  if (created != -1) {
    selectOnly(created);
    m_scrollToSelection = true;
  }
}

Transform EditorUISystem::newDecalPlace(Engine &engine) {
  Transform place;
  place.position = spawnPositionFor(engine, -1);
  if (const Camera *camera = engine.getActiveCamera())
    if (const auto hit = engine.raycastModels(camera->position, glm::normalize(camera->front), 100.0f)) {
      place.position = hit->point;
      place.rotation = eulerOf(surfacePlacement::pictureRotation(hit->normal, 0.0f));
    }
  return place;
}

void EditorUISystem::restOnSurface(Engine &engine, Entity entity, const glm::vec3 &point, const glm::vec3 &normal) {
  SystemManager &systemManager = engine.getSystemManager();
  ComponentManager &componentManager = engine.getComponentManager();
  Transform *transform = componentManager.tryGet<Transform>(entity);
  if (!transform)
    return;
  const float length = glm::length(normal);
  const glm::vec3 up = length > 1e-6f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
  const bool lean = m_scatter.leanPlaced && !componentManager.has<CharacterController>(entity);
  // The box first, while its children are still where the hierarchy last put them relative to it
  glm::vec3 low, high;
  const bool bounded = hierarchyBounds(systemManager, componentManager, entity, low, high);
  const glm::quat rotation = surfacePlacement::restingRotation(up, rotationOf(*transform), lean);
  const float height = bounded ? surfacePlacement::supportDistance(low, high, transform->scale, rotation, up) : 0.0f;
  transform->rotation = eulerOf(rotation);
  transform->position = point + up * height;
}

bool EditorUISystem::farModelGroupAllowed(Engine &engine, Entity group) const {
  // A Far Model is a scene entity (it is baked and saved): never under one the running game made, nor in another
  return engine.isAlive(group) && !engine.has<FarModel>(group) && engine.getEntityManager().sceneOf(group) != -1;
}

Entity EditorUISystem::farModelGroupForSelection(Engine &engine, SystemManager &systemManager) const {
  if (m_selection.size() != 1 || !engine.isAlive(m_selection[0]))
    return -1;
  const Entity picked = m_selection[0];
  ComponentManager &components = engine.getComponentManager();
  Entity group = -1;
  if (!components.has<FarModel>(picked) &&
      !systemManager.getSystem<TransformSystem>().getChildren(components, picked).empty())
    group = picked;
  else if (const Parent *parent = components.tryGet<Parent>(picked))
    group = parent->entity;
  return group != -1 && farModelGroupAllowed(engine, group) ? group : -1;
}

// A new Far Model in `group` (it joins the group's scene), or at the root of `scenePath` (empty: the active scene);
// one undo step, and selected
void EditorUISystem::createFarModel(Engine &engine, SystemManager &systemManager, Entity group,
                                    const std::string &scenePath) {
  engine.beginCheckpoint();
  const Entity e = engine.entities().create("Far Model").withTransform(glm::vec3(0.0f)).withComponent<FarModel>().build();
  attachOrPlaceInScene(engine, systemManager, engine.getComponentManager(), e, group, scenePath);
  engine.endCheckpoint();
  selectOnly(e);
  m_scrollToSelection = true;
}

void EditorUISystem::renderCreateEntityMenuItems(Engine &engine, SystemManager &systemManager,
                                                 ComponentManager &componentManager, Entity parent,
                                                 const std::string &scenePath) {
  const glm::vec3 pos = spawnPositionFor(engine, parent);
  auto *window = systemManager.getSystem<WindowSystem>().getWindow();

  auto finish = [&](Entity e) {
    attachOrPlaceInScene(engine, systemManager, componentManager, e, parent, scenePath);
    engine.endCheckpoint();
    if (e != -1) {
      selectOnly(e);
      m_scrollToSelection = true;
    }
  };

  auto createPrimitive = [&](const char *name, const char *modelPath) {
    engine.beginCheckpoint();
    auto &resourceSystem = systemManager.getSystem<ResourceSystem>();
    const uint32_t shader = resourceSystem.getMaterial(0).getShaderHandle();
    Entity e = engine.entities().create(name).withModel(modelPath, pos, glm::vec3(0.0f), glm::vec3(1.0f), shader).build();
    if (parent == -1)
      if (const auto surface = viewCenterSurface(engine))
        restOnSurface(engine, e, surface->point, surface->normal);
    systemManager.getSystem<RenderSystem>().markBatchesDirty();
    finish(e);
  };

  auto createLight = [&](const char *name, const Light &light) {
    engine.beginCheckpoint();
    Entity e = engine.entities().create(name).withTransform(pos).withComponent<Light>(light).build();
    systemManager.getSystem<LightSystem>().createLight(e);
    finish(e);
  };

  if (ImGui::MenuItem("Empty")) {
    engine.beginCheckpoint();
    Entity e = engine.entities().create("Empty").withTransform(pos).build();
    finish(e);
  }

  if (ImGui::MenuItem("Character")) {
    engine.beginCheckpoint();
    Entity root = engine.entities().create("Character").withTransform(pos).withComponent<CharacterController>().build();
    attachOrPlaceInScene(engine, systemManager, componentManager, root, parent, scenePath);
    Entity visual = engine.entities().create("Model").withTransform(glm::vec3(0.0f)).build();
    auto &transformSystem = systemManager.getSystem<TransformSystem>();
    transformSystem.setParent(componentManager, visual, root);
    transformSystem.setLocalTransform(componentManager, visual, Transform{});
    engine.endCheckpoint();
    selectOnly(root);
    m_scrollToSelection = true;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Root with CharacterController + child Model slot for a player, enemy or NPC");

  ImGui::Separator();

  if (ImGui::BeginMenu("3D Object")) {
    if (ImGui::MenuItem("Box"))
      createPrimitive("Box", "../assets/models/box/box.obj");
    if (ImGui::MenuItem("Sphere"))
      createPrimitive("Sphere", "../assets/models/sphere/sphere.obj");
    if (ImGui::MenuItem("Cylinder"))
      createPrimitive("Cylinder", "../assets/models/cylinder/cylinder.obj");
    if (ImGui::MenuItem("Grid / Floor"))
      createPrimitive("Grid", "../assets/models/grid/grid.obj");
    if (ImGui::MenuItem("Far Model")) {
      const Entity group = parent != -1 || !scenePath.empty() ? parent : farModelGroupForSelection(engine, systemManager);
      createFarModel(engine, systemManager, group, scenePath);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("One simple model drawn instead of many that are far away. It stands for the models of its\n"
                        "group: made with an entity selected, it goes into that entity's group. Outside any group it\n"
                        "stands for all of the scene. Properties > Bake Far Model makes it.");
    if (ImGui::MenuItem("Terrain")) {
      engine.beginCheckpoint();
      // As wide as what is seen of it, so it is level with the world rather than wherever the view is
      const Entity e = engine.createTerrain("Terrain", glm::vec3(std::round(pos.x), 0.0f, std::round(pos.z)));
      auto &cameraSystem = systemManager.getSystem<CameraSystem>();
      if (const Entity eye = cameraSystem.getActiveCamera(); e != -1 && eye != -1)
        if (Camera *camera = componentManager.tryGet<Camera>(eye))
        {
          camera->viewDistance = std::max(camera->viewDistance, componentManager.get<Terrain>(e).size * 1.5f);
          camera->shadowDistance = std::max(camera->shadowDistance, 160.0f);
        }
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Ground to sculpt and paint (Properties > Terrain)");
    ImGui::Separator();
    if (ImGui::MenuItem("Model...")) {
      m_pendingFileCreate = {PendingFileCreate::Kind::Model, parent, scenePath};
      static const SDL_DialogFileFilter filters[] = {{"3D Models", "glb;gltf;obj;fbx"}};
      SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1, nullptr,
                             false);
    }
    ImGui::EndMenu();
  }

  if (ImGui::BeginMenu("Light")) {
    if (ImGui::MenuItem("Point Light"))
      createLight("Point Light", Light::point(glm::vec3(1.0f), 2.0f));
    if (ImGui::MenuItem("Spot Light"))
      createLight("Spot Light", Light::spot(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f), 3.0f, 15.0f, 25.0f));
    if (ImGui::MenuItem("Directional Light"))
      createLight("Directional Light", Light::directional(glm::vec3(-0.3f, -1.0f, -0.3f), glm::vec3(1.0f), 1.0f));
    ImGui::EndMenu();
  }

  if (ImGui::MenuItem("Camera")) {
    engine.beginCheckpoint();
    Entity e = engine.entities().create("Camera").withTransform(pos).withComponent<Camera>().build();
    auto &cam = componentManager.get<Camera>(e);
    cam.position = pos;
    finish(e);
  }

  if (ImGui::BeginMenu("Effects")) {
    if (ImGui::MenuItem("Particle Emitter")) {
      engine.beginCheckpoint();
      Entity e = engine.entities().create("Particle Emitter").withTransform(pos).withComponent<ParticleEmitter>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Decal")) {
      engine.beginCheckpoint();
      const Transform place = parent == -1 ? newDecalPlace(engine) : Transform(pos, glm::vec3(0.0f), glm::vec3(1.0f));
      Entity e = engine.entities().create("Decal").withTransform(place.position, place.rotation).withComponent<Decal>().build();
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("A picture on the ground and the models below it: dirt, cracks, posters");
    if (ImGui::MenuItem("Cubemap")) {
      engine.beginCheckpoint();
      Entity e = engine.entities().create("Cubemap").withTransform(pos).withComponent<Cubemap>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Lightmap")) {
      engine.beginCheckpoint();
      Entity e = engine.entities().create("Lightmap").withComponent<Lightmap>().build();
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Bakes the scene's light into textures for its static models. One per scene.");
    if (ImGui::MenuItem("Light Probe Volume")) {
      engine.beginCheckpoint();
      Entity e = engine.entities().create("Light Probe Volume").withTransform(pos).withComponent<LightProbeVolume>().build();
      finish(e);
    }
    if (ImGui::MenuItem("Cubemap + Light Probes")) {
      engine.beginCheckpoint();
      Entity e = engine.entities().create("Room Lighting").withTransform(pos).withComponent<Cubemap>().withComponent<LightProbeVolume>().build();
      componentManager.get<LightProbeVolume>(e).size = componentManager.get<Cubemap>(e).size;
      finish(e);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("One entity with both, over the same box: a room's reflections and its baked light");
    ImGui::EndMenu();
  }

  ImGui::Separator();

  if (ImGui::MenuItem("Prefab...")) {
    m_pendingFileCreate = {PendingFileCreate::Kind::Prefab, parent, scenePath};
    static const SDL_DialogFileFilter filters[] = {{"Prefabs", "json"}};
    SDL_ShowOpenFileDialog(fileDialogCallback, new std::string("create_entity_file"), window, filters, 1, nullptr,
                           false);
  }
}

void EditorUISystem::renderAddEntityPopup(Engine &engine, SystemManager &systemManager,
                                          ComponentManager &componentManager) {
  if (!ImGui::BeginPopup("AddEntityPopup"))
    return;
  renderCreateEntityMenuItems(engine, systemManager, componentManager);
  ImGui::EndPopup();
}

void EditorUISystem::setStatus(const std::string &message, bool isError) {
  m_statusMessage = message;
  m_statusError = isError;
  m_statusTimer = 6.0f;
}

bool EditorUISystem::moveEntityToScene(Engine &engine, Entity entity, const std::string &targetPath) {
  if (targetPath.empty()) {
    setStatus("Cannot move entity: target layer has no file path", true);
    return false;
  }
  const EntityManager &entities = engine.getEntityManager();
  if (!entities.isAlive(entity))
    return false;
  if (const PrefabPart *part = engine.tryGet<PrefabPart>(entity)) {
    if (!engine.has<PrefabInstance>(entity) || part->outer != -1) {
      setStatus("Cannot move a prefab part alone; move the prefab instance root instead", true);
      return false;
    }
  }
  const int targetId = entities.findAnySceneByKey(SceneSerializer::sceneKey(targetPath));
  if (targetId == -1)
    return false;
  const EntityManager::Scene *targetScene = entities.findScene(targetId);
  const int activeId = entities.activeScene();
  const int sourceId = entities.sceneOf(entity);
  const bool movingIntoArea =
      targetScene && (targetScene->kind == "area" || (targetId != activeId && targetId != entities.gameSceneId()));

  bool warnOnlyEnv = false;
  if (movingIntoArea && sourceId == activeId) {
    auto &transformSystem = engine.getSystemManager().getSystem<TransformSystem>();
    std::unordered_set<Entity> moving;
    moving.insert(entity);
    for (Entity d : transformSystem.getDescendants(engine.getComponentManager(), entity))
      moving.insert(d);

    int totalSkies = 0, movedSkies = 0;
    int totalSuns = 0, movedSuns = 0;
    for (Entity e : entities.entitiesOf(activeId)) {
      if (engine.has<Skybox>(e)) {
        ++totalSkies;
        if (moving.count(e))
          ++movedSkies;
      }
      if (const Light *light = engine.tryGet<Light>(e); light && light->type == LightType::Directional) {
        ++totalSuns;
        if (moving.count(e))
          ++movedSuns;
      }
    }
    if ((totalSkies > 0 && movedSkies == totalSkies) || (totalSuns > 0 && movedSuns == totalSuns))
      warnOnlyEnv = true;
  }

  if (!engine.moveToScene(entity, targetPath))
    return false;
  if (warnOnlyEnv)
    setStatus("Moved the active scene's only Sun/Skybox into an area; Environment only comes from the active scene",
              false);
  return true;
}
