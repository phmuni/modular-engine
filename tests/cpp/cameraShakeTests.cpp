// Camera shake: the view turns and nothing else does, in real time, and it ends where it was.

#include "components/camera.h"
#include "foundation/core/engine.h"
#include "systems/cameraSystem.h"
#include "systems/gameCamera.h"
#include "systems/gameTime.h"
#include "testing.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace {
// How far the view is turned from where the camera looks, in degrees
float turned(Engine &engine) {
  const Camera &camera = *engine.getActiveCamera();
  const glm::mat4 view = engine.getSystemManager().getSystem<CameraSystem>().getViewMatrix(camera);
  const glm::mat4 still = glm::lookAt(camera.position, camera.position + camera.front, camera.viewUp());
  const glm::mat3 turn = glm::mat3(view) * glm::transpose(glm::mat3(still));
  return glm::degrees(std::acos(glm::clamp((turn[0][0] + turn[1][1] + turn[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f)));
}

CameraSystem &cameras(Engine &engine) { return engine.getSystemManager().getSystem<CameraSystem>(); }

// The most it is turned over some seconds, stepped here
float most(Engine &engine, float seconds) {
  float result = 0.0f;
  for (float time = 0.0f; time < seconds; time += 0.01f) {
    cameras(engine).updateShakes(0.01f);
    result = std::max(result, turned(engine));
  }
  return result;
}
constexpr float kStill = 0.05f; // degrees: what acos makes of rounding
} // namespace

TEST_CASE(camera_shake_turns_the_view_and_dies_away) {
  GameCamera camera = engine.camera();
  camera.lookAt(glm::vec3(0, 2, 10), glm::vec3(0));
  const glm::vec3 position = camera.position(), forward = camera.forward();
  camera.shake(2.0f, 1.0f);
  const float early = most(engine, 0.3f), late = most(engine, 0.6f);
  CHECK(early > 0.8f && early < 2.8f);
  CHECK(late > 0.0f && late < early);
  CHECK_NEAR(camera.position(), position, 1e-6f);
  CHECK_NEAR(camera.forward(), forward, 1e-6f);
  most(engine, 0.2f);
  CHECK(turned(engine) < kStill);
}

TEST_CASE(camera_shakes_add_up_to_a_limit) {
  GameCamera camera = engine.camera();
  for (int i = 0; i < 100; ++i)
    camera.shake(10.0f, 1.0f);
  CHECK(most(engine, 0.5f) <= CameraSystem::kMostShake * 1.2f);
  camera.stopShake();
  CHECK(turned(engine) < kStill);
  CHECK(most(engine, 0.2f) < kStill);
}

TEST_CASE(camera_shake_ignores_nonsense) {
  const float nan = std::numeric_limits<float>::quiet_NaN(), forever = std::numeric_limits<float>::infinity();
  GameCamera camera = engine.camera();
  camera.shake(0.0f);
  camera.shake(-2.0f);
  camera.shake(2.0f, 0.0f);
  camera.shake(nan);
  camera.shake(2.0f, forever);
  camera.shake(2.0f, 1.0f, nan);
  CHECK(most(engine, 0.3f) < kStill);
}

// A hit stop slows the game's time, not the shake; the pause holds it
TEST_CASE(camera_shake_runs_in_real_time_and_stops_with_the_pause) {
  Engine *game = &engine;
  auto held = std::make_shared<float>(0.0f);
  steps.step(1, [game] {
    game->time().setScale(0.01f);
    game->camera().shake(4.0f, 0.5f);
  });
  steps.step(3, [game, held] {
    CHECK(turned(*game) > 0.3f);
    game->time().setPaused(true);
  });
  steps.step(2, [game, held] { // (the frame that was under way went on)
    *held = turned(*game);
    CHECK(*held > kStill);
  });
  steps.step(20, [game, held] {
    CHECK_NEAR(turned(*game), *held, 0.01f);
    game->time().setPaused(false);
  });
  steps.seconds(0.8f, [game] {
    CHECK(turned(*game) < kStill);
    game->time().setScale(1.0f);
  });
}
