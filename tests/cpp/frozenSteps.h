#pragma once
// Steps of a test while the editor has the game frozen: the app does not update then, so testing::Steps stand still.
// These run from the event queue, on the main thread, each once the editor drew a few frames after the one before
// (which it has to be shown for). The last one has to unfreeze the game (engine.editing().resume()), and the test then
// goes on with its own steps, waiting for `done`.

#include <SDL3/SDL.h>
#include <functional>
#include <imgui/imgui.h>
#include <memory>
#include <utility>
#include <vector>

namespace testing {

class FrozenSteps {
public:
  static std::shared_ptr<FrozenSteps> make() { return std::make_shared<FrozenSteps>(); }
  FrozenSteps &step(std::function<void()> work) {
    m_work.push_back(std::move(work));
    return *this;
  }
  // Keeps itself alive until the last step ran. The event queue is asked from a timer, as SDL runs a call made on the
  // main thread at once.
  static void start(const std::shared_ptr<FrozenSteps> &steps) {
    steps->m_lastFrame = ImGui::GetFrameCount();
    SDL_AddTimer(2, tick, new std::shared_ptr<FrozenSteps>(steps));
  }
  bool done() const { return m_next == m_work.size(); }

private:
  static constexpr int kFrames = 4;
  static Uint32 SDLCALL tick(void *data, SDL_TimerID, Uint32 interval) {
    auto *held = static_cast<std::shared_ptr<FrozenSteps> *>(data);
    // Waits for it, so the last one is over before what it uses goes
    bool finished = false;
    std::pair<FrozenSteps *, bool *> call{held->get(), &finished};
    SDL_RunOnMainThread(
        [](void *argument) {
          auto &[steps, over] = *static_cast<std::pair<FrozenSteps *, bool *> *>(argument);
          steps->runNext();
          *over = steps->done();
        },
        &call, true);
    if (finished)
      delete held;
    return finished ? 0 : interval;
  }
  void runNext() {
    if (done() || ImGui::GetFrameCount() - m_lastFrame < kFrames)
      return;
    m_lastFrame = ImGui::GetFrameCount();
    m_work[m_next]();
    ++m_next;
  }

  std::vector<std::function<void()>> m_work;
  size_t m_next = 0;
  int m_lastFrame = 0;
};

} // namespace testing
