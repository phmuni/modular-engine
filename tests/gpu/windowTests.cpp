// What only happens with a window: gpu_tests --window

#include "gpuTests.h"
#include <SDL3/SDL.h>

using namespace gpuTests;

namespace {

void showFrame(glm::vec4 color) {
  gpu::beginPass({{{gpu::screen(), 0, 0, gpu::Load::Clear, color}}, {}, "window"});
  gpu::endPass();
  gpu::endFrame();
}

} // namespace

GPU_TEST(a_window_changes_size_while_frames_are_shown) {
  SDL_Window *shown = window();
  if (!shown)
    return;
  for (int i = 0; i < 24; ++i) {
    if (i % 4 == 0) {
      SDL_SetWindowSize(shown, 200 + i * 10, 150 + i * 5);
      SDL_SyncWindow(shown);
    }
    SDL_PumpEvents();
    showFrame({0, 1, 0, 1});
  }
  gpu::screen();
  glm::ivec2 size{0};
  SDL_GetWindowSizeInPixels(shown, &size.x, &size.y);
  CHECK_EQ(gpu::screenSize().x, size.x);
  CHECK_EQ(gpu::screenSize().y, size.y);
  gpu::endFrame(); // an image that nothing was drawn into
}

GPU_TEST(vsync_and_presenting_change_between_frames) {
  if (!window())
    return;
  for (const bool vsync : {false, true, false}) {
    gpu::setVsync(vsync);
    for (int i = 0; i < 4; ++i)
      showFrame({0, 0, 1, 1});
  }
  gpu::setPresenting(false);
  const gpu::Texture hidden = gpu::screen();
  for (int i = 0; i < 4; ++i)
    showFrame({1, 0, 0, 1});
  CHECK(gpu::screen() == hidden); // not the window's
  CHECK_EQ(pixel(hidden, 0, 0), (Color{255, 0, 0, 255}));
  gpu::setPresenting(true);
  gpu::beginPass({{{gpu::screen(), 0, 0, gpu::Load::Clear, {0, 1, 0, 1}}}, {}, "window"});
  gpu::endPass();
  CHECK_EQ(pixel(gpu::screen(), 0, 0), (Color{0, 255, 0, 255})); // a screenshot, before it is shown
  gpu::endFrame();
}

GPU_TEST(a_copy_is_all_a_frame_shows) {
  if (!window())
    return;
  gpu::Texture picture = target(8, 8);
  gpu::beginPass({{{picture, 0, 0, gpu::Load::Clear, {0, 1, 0, 1}}}, {}, "picture"});
  gpu::endPass();
  for (int i = 0; i < 4; ++i) {
    gpu::copy(picture, gpu::screen(), gpu::Filter::Linear);
    if (i == 3)
      CHECK_EQ(pixel(gpu::screen(), 0, 0), (Color{0, 255, 0, 255}));
    gpu::endFrame();
  }
  gpu::destroy(picture);
}
