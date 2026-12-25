
// Window system implementation for managing the SDL window, starting the GPU layer in it, and window-related events

#include "systems/app/windowSystem.h"
#include "foundation/config.h"
#include "foundation/fileCache.h"
#include "foundation/logger.h"
#include "gpu/gpu.h"
#include "imgui/imgui.h"
#include "rendering/renderer.h"
#include "rendering/resources/shaderCache.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstdio>
#include <stb_image/stb_image.h>

WindowSystem::WindowSystem(float screenWidth, float screenHeight) { initialize(screenWidth, screenHeight); }

bool WindowSystem::initialize(float screenWidth, float screenHeight) {
  if (s_unattended)
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
    LOG_E("[Window System] Failed to initialize SDL: %s", SDL_GetError());
    return false;
  }

  // Hidden until Engine::run has put it where it was last time (show), so it never opens at one size to jump to another
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
  if (s_highDensity)
    flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
  m_window = createWindow("Keep", static_cast<int>(screenWidth), static_cast<int>(screenHeight), flags);
  if (!m_window)
    return false;
  setIcon(m_window);

  // Where window units are pixels on a scaled display (Windows at 150 %), the default size would be a small window
  // there: grow it by the scale, but keep it inside the screen. Not when the game asked for a size of its own.
  const float autoScale = getAutoUiScale();
  if (s_highDensity && !s_sizeRequested && autoScale > 1.01f) {
    int width = static_cast<int>(screenWidth * autoScale), height = static_cast<int>(screenHeight * autoScale);
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(m_window), &usable) && usable.w > 0 && usable.h > 0) {
      width = std::min(width, usable.w * 9 / 10);
      height = std::min(height, usable.h * 9 / 10);
    }
    SDL_SetWindowSize(m_window, width, height);
    SDL_SetWindowPosition(m_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }

  if (!startGpu(m_window, m_vsync))
    return false;
  SDL_SetWindowRelativeMouseMode(m_window, true);

  m_ready = true;
  return true;
}

SDL_Window *WindowSystem::createWindow(const char *title, int width, int height, SDL_WindowFlags flags) {
  // SDL has to make the window for the same Vulkan that the GPU layer starts. Without one the window still opens, for
  // startGpu to say what is missing.
  if (SDL_Vulkan_LoadLibrary(gpu::libraryPath()))
    flags |= SDL_WINDOW_VULKAN;
  SDL_Window *window = SDL_CreateWindow(title, width, height, flags);
  if (!window)
    LOG_E("[Window System] Failed to create the window: %s", SDL_GetError());
  return window;
}

void WindowSystem::showError(const std::string &message, SDL_Window *window) {
  if (s_dialogs)
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Keep", message.c_str(), window);
  else
    std::fprintf(stderr, "[Keep] %s\n", message.c_str());
}

bool WindowSystem::startGpu(SDL_Window *window, bool vsync) {
  gpu::StartOptions options;
  options.window = window;
  options.vsync = vsync;
  options.validation = s_validation;
  gpu::setPipelineCachePath(ShaderCache::enabled() ? FileCache::cacheRoot() + "pipelines.bin" : std::string());
  if (gpu::start(options))
    return true;
  if (!s_unattended) {
    const std::string message = gpu::startError() + ".\n\nIt needs a graphics card and a driver with Vulkan 1.3"
#ifdef __APPLE__
                                                    " (a Mac with Apple silicon, on macOS 26 or newer)"
#endif
                                                    ".";
    showError(message, window);
  }
  return false;
}

void WindowSystem::onResize(Renderer &renderer) { renderer.setScreenSize(gpu::screenSize()); }

SDL_Window *WindowSystem::getWindow() const { return m_window; }

void WindowSystem::setVSync(bool enabled) {
  if (enabled == m_vsync)
    return;
  m_vsync = enabled;
  gpu::setVsync(enabled);
}

void WindowSystem::setCursor(bool boolean) { SDL_SetWindowRelativeMouseMode(m_window, boolean); }

void WindowSystem::setCursorVisible(bool visible) {
  if (visible == m_cursorVisible)
    return;
  m_cursorVisible = visible;
  // ImGui shows the cursor again every frame, unless it is told to leave it alone
  if (ImGui::GetCurrentContext()) {
    ImGuiConfigFlags &flags = ImGui::GetIO().ConfigFlags;
    flags = visible ? flags & ~ImGuiConfigFlags_NoMouseCursorChange : flags | ImGuiConfigFlags_NoMouseCursorChange;
  }
  if (visible)
    SDL_ShowCursor();
  else
    SDL_HideCursor();
}

void WindowSystem::setFullscreen(bool enabled) {
  if (enabled != isFullscreen() && !SDL_SetWindowFullscreen(m_window, enabled))
    LOG_W("[Window System] Failed to change fullscreen: %s", SDL_GetError());
}

bool WindowSystem::isFullscreen() const { return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0; }

namespace {
// The usable area of the display a window is on, or of the primary one; false if SDL knows of none
bool usableBoundsOf(SDL_Window *window, SDL_Rect &bounds) {
  SDL_DisplayID display = window ? SDL_GetDisplayForWindow(window) : 0;
  if (!display)
    display = SDL_GetPrimaryDisplay();
  return display && SDL_GetDisplayUsableBounds(display, &bounds) && bounds.w > 0 && bounds.h > 0;
}

bool insideOf(const SDL_Rect &outer, int x, int y, int width, int height) {
  return x >= outer.x && y >= outer.y && x + width <= outer.x + outer.w && y + height <= outer.y + outer.h;
}
} // namespace

glm::ivec2 WindowSystem::getWindowSize() const {
  int width = 0, height = 0;
  SDL_GetWindowSize(m_window, &width, &height);
  return {width, height};
}

bool WindowSystem::setWindowSize(int width, int height) {
  if (width <= 0 || height <= 0)
    return false;
  if (!SDL_SetWindowSize(m_window, width, height))
    LOG_W("[Window System] Failed to resize the window: %s", SDL_GetError());
  // The system may answer later (X11, Wayland); wait for it so the size is what was asked for from here on
  SDL_SyncWindow(m_window);

  if (!isFullscreen() && !(SDL_GetWindowFlags(m_window) & SDL_WINDOW_MAXIMIZED)) {
    SDL_Rect usable;
    int x = 0, y = 0;
    SDL_GetWindowPosition(m_window, &x, &y);
    if (usableBoundsOf(m_window, usable) && !insideOf(usable, x, y, width, height)) {
      SDL_SetWindowPosition(m_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
      SDL_SyncWindow(m_window);
    }
  }
  return true;
}

std::vector<glm::ivec2> WindowSystem::getResolutions() const {
  // Room kept for a title bar the system does not report (macOS's is 28 to 32 points)
  constexpr int kTitleBarAllowance = 40;
  // 16:9 sizes, the ones games and monitors use
  static constexpr glm::ivec2 kCommon[] = {{960, 540},   {1280, 720},  {1600, 900},
                                           {1920, 1080}, {2560, 1440}, {3840, 2160}};
  std::vector<glm::ivec2> sizes;
  SDL_Rect usable;
  if (!usableBoundsOf(m_window, usable)) {
    // No display to measure: the window as it is is the one size known to be possible
    sizes.push_back(getWindowSize());
    return sizes;
  }
  // The usable area holds the whole window, its title bar and frame too: the content gets what is left. Some systems
  // report no frame (macOS), so a decorated window keeps room for a title bar anyway; offered a size the content cannot
  // have, the system would shrink the window to another one.
  int top = 0, left = 0, bottom = 0, right = 0;
  if (!isFullscreen()) {
    if (!SDL_GetWindowBordersSize(m_window, &top, &left, &bottom, &right))
      top = left = bottom = right = 0;
    if (top == 0 && !(SDL_GetWindowFlags(m_window) & SDL_WINDOW_BORDERLESS))
      top = kTitleBarAllowance;
    usable.w -= left + right;
    usable.h -= top + bottom;
  }
  // Only the common sizes: the display's own is what fullscreen is for
  for (const glm::ivec2 &size : kCommon)
    if (size.x <= usable.w && size.y <= usable.h)
      sizes.push_back(size);
  if (sizes.empty()) // a display smaller than every common size: the window as it is
    sizes.push_back(getWindowSize());
  std::sort(sizes.begin(), sizes.end(),
            [](const glm::ivec2 &a, const glm::ivec2 &b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
  return sizes;
}

std::optional<WindowSystem::Placement> WindowSystem::getPlacement() const {
  if (isFullscreen() || (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED))
    return std::nullopt; // a minimized window's position is not a place
  Placement placement;
  SDL_GetWindowPosition(m_window, &placement.x, &placement.y);
  SDL_GetWindowSize(m_window, &placement.width, &placement.height);
  return placement;
}

bool WindowSystem::restorePlacement(const Placement &placement) {
  if (placement.width <= 0 || placement.height <= 0)
    return false;
  // Where it was is only good if all of it is still on one of the connected displays (a monitor may be gone, or the
  // resolution lower)
  bool fits = false;
  int count = 0;
  if (SDL_DisplayID *displays = SDL_GetDisplays(&count)) {
    for (int i = 0; i < count && !fits; ++i) {
      SDL_Rect usable;
      fits = SDL_GetDisplayUsableBounds(displays[i], &usable) &&
             insideOf(usable, placement.x, placement.y, placement.width, placement.height);
    }
    SDL_free(displays);
  }
  if (fits) {
    SDL_SetWindowSize(m_window, placement.width, placement.height);
    SDL_SetWindowPosition(m_window, placement.x, placement.y);
    SDL_SyncWindow(m_window);
  } else {
    // The size alone, if the primary display has room for it; centered either way
    SDL_Rect usable;
    if (usableBoundsOf(nullptr, usable) && placement.width <= usable.w && placement.height <= usable.h)
      SDL_SetWindowSize(m_window, placement.width, placement.height);
    SDL_SetWindowPosition(m_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SyncWindow(m_window);
  }
  return fits;
}

void WindowSystem::show() {
  SDL_ShowWindow(m_window);
  SDL_SyncWindow(m_window);
}

float WindowSystem::getPixelDensity() const {
  const float density = SDL_GetWindowPixelDensity(m_window);
  return density > 0.0f ? density : 1.0f;
}

float WindowSystem::getAutoUiScale() const {
  const float displayScale = SDL_GetWindowDisplayScale(m_window);
  return displayScale > 0.0f ? displayScale / getPixelDensity() : 1.0f;
}

void WindowSystem::setIcon(SDL_Window *window) {
  int width = 0, height = 0, channels = 0;
  stbi_set_flip_vertically_on_load_thread(0);
  unsigned char *pixels =
      stbi_load(EngineConfig::resolveAsset("brand/icon.png").c_str(), &width, &height, &channels, 4);
  if (!pixels)
    return; // a game may leave it out: the window has the system's icon
  if (SDL_Surface *icon = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4)) {
    SDL_SetWindowIcon(window, icon); // copied
    SDL_DestroySurface(icon);
  }
  stbi_image_free(pixels);
}
