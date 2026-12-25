#pragma once
// The mouse over the editor's window, as SDL's events: moves, presses and releases of the left button at a point of the
// window. A test that uses it is named "..._input", to be run alone.

#include "uiHelpers.h"
#include <SDL3/SDL.h>
#include <glm/glm.hpp>

namespace testing::mouse {
using testing::ui::windowId;

inline constexpr SDL_MouseID kTestMouse = 77; // tells the moves pushed here from the system's

// While the button is held, only the pushed moves count: the system reports the real pointer late and in whole pixels
// (a warp's echo on Windows can come many frames after it), and one after the last pushed move would take a drag back
inline bool SDLCALL keepsEvent(void *held, SDL_Event *event) {
  return !*static_cast<bool *>(held) || event->type != SDL_EVENT_MOUSE_MOTION || event->motion.which == kTestMouse;
}

inline void mouseEvent(glm::vec2 at, Uint32 type) {
  static bool held = false;
  SDL_EventFilter current = nullptr;
  if (!SDL_GetEventFilter(&current, nullptr) || current != keepsEvent)
    SDL_SetEventFilter(keepsEvent, &held);
  if (type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP)
    held = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
#if defined(__linux__) || defined(_WIN32)
  // ImGui's SDL backend reads the real pointer's place every frame while the window has the focus and no button is
  // down, over what the pushed events said: on Linux (Xvfb in CI) and on a Windows runner the window has it, so the
  // real pointer goes there too. Not on macOS, where it would move the user's own pointer (and the test window, in the
  // background, lacks the focus). Not while the button is held either: the backend does not read it then
  if (type == SDL_EVENT_MOUSE_MOTION && !held)
    SDL_WarpMouseInWindow(SDL_GetWindowFromID(windowId()), at.x, at.y);
  // The real pointer is on whole pixels (SDL rounds the warp, and the system's position is in pixels), and until the
  // button is down ImGui takes its place over the pushed one: a press would land up to half a pixel off `at`, which
  // in a small view is a good part of a unit. A move to the exact place just before the press is what ImGui has when
  // the button goes down, and from then on it no longer reads the real pointer
  if (type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    SDL_Event move{};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.windowID = windowId();
    move.motion.which = kTestMouse;
    move.motion.x = at.x;
    move.motion.y = at.y;
    SDL_PushEvent(&move);
  }
#endif
  SDL_Event event{};
  event.type = type;
  if (type == SDL_EVENT_MOUSE_MOTION) {
    event.motion.windowID = windowId();
    event.motion.which = kTestMouse;
    event.motion.x = at.x;
    event.motion.y = at.y;
  } else {
    event.button.windowID = windowId();
    event.button.button = SDL_BUTTON_LEFT;
    event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.clicks = 1;
    event.button.x = at.x;
    event.button.y = at.y;
  }
  SDL_PushEvent(&event);
}

} // namespace testing::mouse
