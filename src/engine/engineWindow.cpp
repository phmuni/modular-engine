// Engine: the window, mouse capture, size and place.

#include "engine/engine.h"

#include "components/animationStateMachine.h"
#include "components/camera.h"
#include "components/cameraRig.h"
#include "components/collision.h"
#include "components/hidden.h"
#include "components/model.h"
#include "components/name.h"
#include "components/parent.h"
#include "components/particleEmitter.h"
#include "components/tags.h"
#include "editor/editorUISystem.h"
#include "engine/loadingScreen.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "foundation/random.h"
#include "foundation/typeName.h"
#include "rendering/resources/material.h"
#include "rendering/resources/textureProcessing.h"
#include "scripting/scriptSystem.h"
#include "systems/animation/animationGraph.h"
#include "systems/animation/animationSystem.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/timeSystem.h"
#include "systems/app/windowSystem.h"
#include "systems/audio/audioSystem.h"
#include "systems/physics/collisionSystem.h"
#include "systems/physics/modelQueries.h"
#include "systems/render/lightSystem.h"
#include "systems/render/particleSystem.h"
#include "systems/render/renderSystem.h"
#include "systems/render/resourceSystem.h"
#include "systems/scene/navigationSystem.h"
#include "systems/scene/saveData.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/sceneSystem.h"
#include "systems/scene/transformSystem.h"
#include "systems/ui/gameUISystem.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <utility>

void Engine::setMouseCaptured(bool captured) {
  auto &menus = m_systemManager.getSystem<MenuSystem>();
  if (menus.showsCursor())
    menus.setCursorLockOnClose(captured); // a menu has the mouse now; the game gets what it asked for after
  else
    setToggle(Toggle::CursorLock, captured);
}

bool Engine::isMouseCaptured() { return isToggled(Toggle::CursorLock); }

void Engine::setWindowTitle(std::string_view title) {
  SDL_SetWindowTitle(m_systemManager.getSystem<WindowSystem>().getWindow(), std::string(title).c_str());
}

namespace {
// Where the window's size and place are kept in the save data
constexpr const char *KEY_WINDOW_X = "engine.window.x";
constexpr const char *KEY_WINDOW_Y = "engine.window.y";
constexpr const char *KEY_WINDOW_WIDTH = "engine.window.width";
constexpr const char *KEY_WINDOW_HEIGHT = "engine.window.height";
} // namespace

void Engine::configureWindow(const WindowConfig &requested) {
  if (m_deterministic || s_deterministicRun)
    return;
  WindowConfig config = requested;
  config.renderScale = std::clamp(config.renderScale, Renderer::kMinRenderScale, Renderer::kMaxRenderScale);
  const bool sized = config.width > 0 && config.height > 0;
  if (m_initialized) {
    if (sized)
      setWindowSize(config.width, config.height);
    setFullscreen(config.fullscreen);
    graphics().setRenderScale(config.renderScale);
    return;
  }
  m_windowConfig = config;
  if (sized) {
    m_screenWidth = static_cast<float>(config.width);
    m_screenHeight = static_cast<float>(config.height);
    WindowSystem::setSizeRequested(true);
  }
}

void Engine::setWindowSize(int width, int height) {
  auto &window = m_systemManager.getSystem<WindowSystem>();
  if (!window.setWindowSize(width, height))
    return;
  // The framebuffer follows from the event the system sends, which is read at the next frame: the scene's size is
  // right from here instead
  int pixelWidth = 0, pixelHeight = 0;
  SDL_GetWindowSizeInPixels(window.getWindow(), &pixelWidth, &pixelHeight);
  m_systemManager.getSystem<RenderSystem>().getRenderer().setViewportSize(pixelWidth, pixelHeight);
}

glm::ivec2 Engine::windowSize() { return m_systemManager.getSystem<WindowSystem>().getWindowSize(); }
std::vector<glm::ivec2> Engine::resolutions() { return m_systemManager.getSystem<WindowSystem>().getResolutions(); }

int Engine::addDecal(const DecalOptions &options) {
  return m_systemManager.getSystem<RenderSystem>().decals().add(
      options, m_componentManager, m_systemManager.getSystem<ResourceSystem>(), m_time.elapsed());
}
bool Engine::removeDecal(int id) { return m_systemManager.getSystem<RenderSystem>().decals().remove(id); }
void Engine::clearDecals() { m_systemManager.getSystem<RenderSystem>().decals().clear(); }
int Engine::decalCount() { return m_systemManager.getSystem<RenderSystem>().decals().count(); }
void Engine::setSsaoDebugView(bool enabled) { m_systemManager.getSystem<RenderSystem>().setSsaoDebugView(enabled); }
bool Engine::ssaoDebugView() { return m_systemManager.getSystem<RenderSystem>().ssaoDebugView(); }
void Engine::setSsrDebugView(bool enabled) { m_systemManager.getSystem<RenderSystem>().setSsrDebugView(enabled); }
bool Engine::ssrDebugView() { return m_systemManager.getSystem<RenderSystem>().ssrDebugView(); }
void Engine::setOcclusionDebugView(bool enabled) {
  m_systemManager.getSystem<RenderSystem>().setOcclusionDebugView(enabled);
}
bool Engine::occlusionDebugView() { return m_systemManager.getSystem<RenderSystem>().occlusionDebugView(); }
void Engine::setLightHeatMap(bool enabled) { m_systemManager.getSystem<RenderSystem>().setLightHeatMap(enabled); }
bool Engine::lightHeatMap() { return m_systemManager.getSystem<RenderSystem>().lightHeatMap(); }
void Engine::setFullscreen(bool enabled) { m_systemManager.getSystem<WindowSystem>().setFullscreen(enabled); }
bool Engine::isFullscreen() { return m_systemManager.getSystem<WindowSystem>().isFullscreen(); }

void Engine::startWindow() {
  auto &window = m_systemManager.getSystem<WindowSystem>();
  // A player's own size and place beat the game's. Not in deterministic runs, whose window is the same every time.
  if (!m_deterministic) {
    SaveData &save = m_save.values();
    if (save.has(KEY_WINDOW_WIDTH) && save.has(KEY_WINDOW_HEIGHT)) {
      WindowSystem::Placement placement;
      placement.width = static_cast<int>(save.getNumber(KEY_WINDOW_WIDTH));
      placement.height = static_cast<int>(save.getNumber(KEY_WINDOW_HEIGHT));
      placement.x = static_cast<int>(save.getNumber(KEY_WINDOW_X));
      placement.y = static_cast<int>(save.getNumber(KEY_WINDOW_Y));
      window.restorePlacement(placement);
    }
  }
  window.show();
  int pixelWidth = 0, pixelHeight = 0;
  SDL_GetWindowSizeInPixels(window.getWindow(), &pixelWidth, &pixelHeight);
  m_systemManager.getSystem<RenderSystem>().getRenderer().setViewportSize(pixelWidth, pixelHeight);
  m_windowShown = true;
}

void Engine::rememberWindow() {
  if (!m_windowShown || m_deterministic)
    return;
  const auto placement = m_systemManager.getSystem<WindowSystem>().getPlacement();
  if (!placement) // fullscreen: what was kept from the last time in a window stays
    return;
  SaveData &save = m_save.values();
  save.set(KEY_WINDOW_X, placement->x);
  save.set(KEY_WINDOW_Y, placement->y);
  save.set(KEY_WINDOW_WIDTH, placement->width);
  save.set(KEY_WINDOW_HEIGHT, placement->height);
}

void Engine::captureScreenshot(std::string path, float delaySeconds, bool quitAfter) {
  m_screenshot = ScreenshotRequest{std::move(path), delaySeconds, quitAfter};
}
