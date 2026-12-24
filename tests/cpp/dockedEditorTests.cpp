// The editor's docked layout: with it open the game is drawn into the Game panel (its rectangle is the game view for
// picking, the camera's aspect, the render size and the mouse position), closed or maximized it fills the window.

#include "components/camera.h"
#include "components/decal.h"
#include "components/farModel.h"
#include "components/hitbox.h"
#include "components/hurtboxes.h"
#include "components/light.h"
#include "components/lightPlacement.h"
#include "components/model.h"
#include "components/navLink.h"
#include "components/terrain.h"
#include "components/transform.h"
#include "describe.h"
#include "editor/editorUISystem.h"
#include "editorWidgets.h"
#include "engine/engine.h"
#include "foundation/config.h"
#include "rendering/renderer.h"
#include "systems/app/cameraSystem.h"
#include "systems/app/inputSystem.h"
#include "systems/app/stateSystem.h"
#include "systems/physics/ragdollSystem.h"
#include "systems/scene/sceneSerializer.h"
#include "systems/scene/transformSystem.h"
#include "testing.h"
#include "uiHelpers.h"
#include <ImGuizmo.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <imgui/imgui_internal.h>
#include <memory>
#include <optional>
#include <random>

using namespace testing::ui;

namespace {
void checkRect(const glm::vec4 &actual, const glm::vec4 &expected, float epsilon) {
  CHECK_NEAR(actual.x, expected.x, epsilon);
  CHECK_NEAR(actual.y, expected.y, epsilon);
  CHECK_NEAR(actual.z, expected.z, epsilon);
  CHECK_NEAR(actual.w, expected.w, epsilon);
}

void showEditor(Engine &engine, bool shown) {
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, shown);
}

EditorUISystem &editorOf(Engine &engine) { return engine.getSystemManager().getSystem<EditorUISystem>(); }

glm::vec2 windowOf(Engine &engine) { return glm::vec2(engine.windowSize()); }

// The window's framebuffer, which is larger than its size on a high density display
glm::ivec2 pixelsOf() {
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(SDL_GetWindowFromID(windowId()), &width, &height);
  return {width, height};
}

// A key with Shift held, as ImGui reads the modifier from the event
void pressWithShift(SDL_Scancode key, bool down) {
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.windowID = windowId();
  event.key.scancode = key;
  event.key.key = SDL_GetKeyFromScancode(key, SDL_KMOD_NONE, false); // ImGui maps keys by their keycode
  event.key.down = down;
  event.key.mod = down ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
  SDL_PushEvent(&event);
}
} // namespace

TEST_CASE(docked_editor_game_view_follows_the_game_panel) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0)); // in front of the test camera, at its center
  showEditor(engine, true);
  steps.step(6, [&engine, target]() {
    auto &editor = editorOf(engine);
    const glm::vec4 rect = editor.gameViewRect();
    const glm::vec2 window = windowOf(engine);
    CHECK(editor.gameViewPixels().active);
    // Inside the window and smaller than it: the panels take the rest
    CHECK(rect.x >= 0.0f && rect.y >= 0.0f);
    CHECK(rect.x + rect.z <= window.x + 0.01f && rect.y + rect.w <= window.y + 0.01f);
    CHECK(rect.z < window.x && rect.w < window.y);
    CHECK(rect.z > 8.0f && rect.w > 8.0f);

    // It is the content of the Game panel
    const ImGuiWindow *panel = ImGui::FindWindowByName("Game");
    CHECK(panel != nullptr);
    if (panel) {
      CHECK_NEAR(rect.x, panel->InnerRect.Min.x, 1.0f);
      CHECK_NEAR(rect.y, panel->InnerRect.Min.y, 1.0f);
      CHECK_NEAR(rect.z, panel->InnerRect.GetWidth(), 1.0f);
      CHECK_NEAR(rect.w, panel->InnerRect.GetHeight(), 1.0f);
    }

    // The picture is made at the panel's size, and the camera's aspect follows it
    const ViewRect &pixels = editor.gameViewPixels();
    CHECK_EQ(engine.graphics().renderResolution().x, pixels.width);
    CHECK_EQ(engine.graphics().renderResolution().y, pixels.height);
    auto &cameras = engine.getSystemManager().getSystem<CameraSystem>();
    CHECK_NEAR(cameras.viewAspect(), rect.z / rect.w, 0.02f);

    // A ray through the panel's center (positions are measured from its corner) hits what is at the camera's center
    const glm::vec2 center(rect.z * 0.5f, rect.w * 0.5f);
    const auto hit = engine.pickModel(center);
    CHECK(hit.has_value());
    if (hit)
      CHECK_EQ(hit->entity, target.id());
    // ... and projecting that entity lands at the panel's center
    const Camera *camera = engine.activeCamera();
    CHECK(camera != nullptr);
    if (camera) {
      const glm::vec4 clip =
          cameras.getProjectionMatrix(*camera) * cameras.getViewMatrix(*camera) * glm::vec4(target.position(), 1.0f);
      CHECK_NEAR(clip.x / clip.w, 0.0f, 1e-3f);
      CHECK_NEAR(clip.y / clip.w, 0.0f, 1e-3f);
    }
    // A point off the center: the ray's direction follows the panel's shape, not the window's
    const auto corner = engine.screenRay(glm::vec2(rect.z, rect.w * 0.5f)); // the middle of the right edge
    CHECK(corner.has_value());
    if (corner && camera) {
      const float tanHalf = std::tan(glm::radians(camera->fov) * 0.5f);
      const glm::vec3 forward = camera->front;
      const glm::vec3 right = glm::normalize(glm::cross(forward, camera->up));
      const float across = glm::dot(corner->direction, right) / glm::dot(corner->direction, forward);
      CHECK_NEAR(across, tanHalf * rect.z / rect.w, 0.02f);
    }
  });
}

TEST_CASE(docked_editor_closed_is_the_whole_window) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0));
  showEditor(engine, true);
  steps.step(4, [&engine]() { CHECK(editorOf(engine).gameViewPixels().active); });
  steps.step(1, [&engine]() { showEditor(engine, false); });
  steps.step(4, [&engine, target]() {
    auto &editor = editorOf(engine);
    const glm::vec2 window = windowOf(engine);
    const glm::vec4 rect = editor.gameViewRect();
    CHECK(!editor.gameViewPixels().active);
    checkRect(rect, glm::vec4(0.0f, 0.0f, window.x, window.y), 0.01f);
    CHECK_NEAR(engine.getSystemManager().getSystem<CameraSystem>().viewAspect(), 0.0f, 1e-6f);
    CHECK_EQ(engine.graphics().renderResolution().x, pixelsOf().x); // render scale 1: the whole framebuffer
    CHECK_EQ(engine.graphics().renderResolution().y, pixelsOf().y);
    const auto hit = engine.pickModel(window * 0.5f);
    CHECK(hit.has_value());
    if (hit)
      CHECK_EQ(hit->entity, target.id());
  });
}

TEST_CASE(docked_editor_maximize_and_restore) {
  showEditor(engine, true);
  auto before = std::make_shared<glm::vec4>(0.0f);
  steps.step(4, [&engine, before]() {
    *before = editorOf(engine).gameViewRect();
    CHECK(editorOf(engine).gameViewPixels().active);
    editorOf(engine).setMaximized(true);
  });
  steps.step(3, [&engine]() {
    auto &editor = editorOf(engine);
    const glm::vec2 window = windowOf(engine);
    CHECK(editor.isMaximized());
    CHECK(editor.m_renderUI); // the editor is still on
    CHECK(!editor.gameViewPixels().active);
    checkRect(editor.gameViewRect(), glm::vec4(0.0f, 0.0f, window.x, window.y), 0.01f);
    editor.setMaximized(false);
  });
  steps.step(4, [&engine, before]() {
    auto &editor = editorOf(engine);
    CHECK(!editor.isMaximized());
    CHECK(editor.gameViewPixels().active);
    // The layout came back as it was
    checkRect(editor.gameViewRect(), *before, 0.01f);
  });
}

TEST_CASE(docked_editor_shift_space_toggles_the_maximized_view) {
  showEditor(engine, true);
  steps.step(4, []() { pressWithShift(SDL_SCANCODE_SPACE, true); });
  steps.step(3, [&engine]() {
    CHECK(editorOf(engine).isMaximized());
    pressWithShift(SDL_SCANCODE_SPACE, false);
  });
  steps.step(3, [&engine]() {
    CHECK(editorOf(engine).isMaximized()); // released: still maximized
    pressWithShift(SDL_SCANCODE_SPACE, true);
  });
  steps.step(3, [&engine]() {
    CHECK(!editorOf(engine).isMaximized());
    pressWithShift(SDL_SCANCODE_SPACE, false);
  });
}

TEST_CASE(docked_editor_mouse_position_is_measured_from_the_panel) {
  showEditor(engine, true);
  steps.step(4, [&engine]() {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.windowID = windowId();
    event.motion.x = rect.x + 30.0f;
    event.motion.y = rect.y + 20.0f;
    SDL_PushEvent(&event);
  });
  steps.step(2, [&engine]() { CHECK_NEAR(engine.input().mousePosition(), glm::vec2(30.0f, 20.0f), 0.5f); });
}

TEST_CASE(docked_editor_reset_layout_rebuilds_the_default) {
  showEditor(engine, true);
  auto first = std::make_shared<glm::vec4>(0.0f);
  steps.step(4, [&engine, first]() {
    *first = editorOf(engine).gameViewRect();
    editorOf(engine).resetLayout();
  });
  steps.step(4, [&engine, first]() {
    CHECK(editorOf(engine).gameViewPixels().active);
    checkRect(editorOf(engine).gameViewRect(), *first, 0.5f);
  });
}

// Clicks in the middle of the Game panel, where a box is drawn: while the game is paused (or being edited) they select
// it (measured from the panel's corner, as pickModel takes it: with the window's coordinates the click would land a
// panel's width off); while the game plays they are the game's; with Alt held they select and the game does not see
// them. "input": run alone.
namespace {
constexpr SDL_MouseID kTestMouse = 77; // tells the moves pushed here from the system's

// While the button is held, only the pushed moves count: the system reports the real pointer late and in whole pixels
// (a warp's echo on Windows can come many frames after it), and one after the last pushed move would take a drag back
bool SDLCALL keepsEvent(void *held, SDL_Event *event) {
  return !*static_cast<bool *>(held) || event->type != SDL_EVENT_MOUSE_MOTION || event->motion.which == kTestMouse;
}

void mouseEvent(glm::vec2 at, Uint32 type) {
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

void altKey(bool down) {
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.windowID = windowId();
  event.key.scancode = SDL_SCANCODE_LALT;
  event.key.key = SDLK_LALT;
  event.key.down = down;
  event.key.mod = down ? SDL_KMOD_LALT : SDL_KMOD_NONE;
  SDL_PushEvent(&event);
}

// Clicks the panel's middle; `selects`: whether the box ends up selected, `gameSees`: whether the game saw the press
void clickTheBox(Engine &engine, testing::Steps &steps, bool paused, bool alt, bool selects, bool gameSees) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0)); // at the test camera's center
  showEditor(engine, true);
  engine.time().setPaused(paused); // Editing works the same, but a test's frames do not run in it
  auto center = std::make_shared<glm::vec2>(0.0f);
  steps.step(6, [&engine, center, alt]() {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    *center = glm::vec2(rect.x + rect.z * 0.5f, rect.y + rect.w * 0.5f);
    CHECK(rect.x > 1.0f); // the left panel is there: the two ways of measuring differ
    mouseEvent(*center, SDL_EVENT_MOUSE_MOTION);
    if (alt)
      altKey(true);
  });
  steps.step(2, [center]() { mouseEvent(*center, SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [&engine, gameSees, paused]() {
    if (!paused) // paused, the game sees it too: its UI (a pause menu) still takes clicks
      CHECK_EQ(engine.input().isMouseButtonDown(MouseButton::Left), gameSees);
  });
  steps.step(1, [center, alt]() {
    mouseEvent(*center, SDL_EVENT_MOUSE_BUTTON_UP);
    if (alt)
      altKey(false);
  });
  steps.step(2, [&engine, target, selects]() { CHECK_EQ(editorOf(engine).selectedEntity == target.id(), selects); });
}
} // namespace

// While the right button flies the editor's camera the mouse turns it and nothing else: the cursor stays where the
// button went down, for the game and for ImGui (the panels would light up as it went by)
TEST_CASE(docked_editor_flight_keeps_the_cursor_in_place_input) {
  showEditor(engine, true);
  engine.setToggle(Toggle::FreeCamera, true); // as while editing, when a test's frames do not run
  auto center = std::make_shared<glm::vec2>(0.0f);
  auto before = std::make_shared<glm::vec2>(0.0f);
  auto pitchYaw = std::make_shared<glm::vec3>(0.0f);
  const auto frontOf = [&engine]() { return engine.get<Camera>(engine.find("TestCamera").id()).front; };
  const auto button = [center](bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.windowID = windowId();
    event.button.button = SDL_BUTTON_RIGHT;
    event.button.down = down;
    event.button.clicks = 1;
    event.button.x = center->x;
    event.button.y = center->y;
    SDL_PushEvent(&event);
  };
  steps.step(6, [&engine, center]() {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    *center = glm::vec2(rect.x + rect.z * 0.5f, rect.y + rect.w * 0.5f);
    mouseEvent(*center, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(2, [button]() { button(true); });
  steps.step(2, [&engine, before, pitchYaw, frontOf]() {
    CHECK(engine.getSystemManager().getSystem<InputSystem>().isEditorFlying());
    *before = engine.input().mousePosition();
    *pitchYaw = frontOf();
    SDL_Event move{};
    move.type = SDL_EVENT_MOUSE_MOTION;
    move.motion.windowID = windowId();
    move.motion.which = kTestMouse;
    move.motion.x = 5.0f; // over the left panel
    move.motion.y = 60.0f;
    move.motion.xrel = 80.0f;
    move.motion.yrel = 20.0f;
    SDL_PushEvent(&move);
  });
  const auto stays = [&engine, center, before]() {
    CHECK_NEAR(engine.input().mousePosition(), *before, 1.0f);
    CHECK_NEAR(ImGui::GetIO().MousePos.x, center->x, 1.0f);
    CHECK_NEAR(ImGui::GetIO().MousePos.y, center->y, 1.0f);
  };
  steps.step(2, [stays, pitchYaw, frontOf, button]() {
    CHECK(glm::length(frontOf() - *pitchYaw) > 0.01f); // it did turn the camera
    stays();
    button(false);
  });
  steps.step(2, [&engine, stays]() {
    CHECK(!engine.getSystemManager().getSystem<InputSystem>().isEditorFlying());
    stays();
  });
}

TEST_CASE(docked_editor_click_selects_while_paused_input) { clickTheBox(engine, steps, true, false, true, false); }
TEST_CASE(docked_editor_click_is_the_games_while_playing_input) {
  clickTheBox(engine, steps, false, false, false, true);
}
TEST_CASE(docked_editor_alt_click_selects_while_playing_input) { clickTheBox(engine, steps, false, true, true, false); }

// The gizmo takes the mouse over the Game panel (ImGuizmo only does over its draw list's window, or one it is told of)
TEST_CASE(docked_editor_gizmo_is_grabbable_input) {
  GameEntity target = engine.create("Target", Desc("box").at(0, 2, 0)); // at the test camera's center
  showEditor(engine, true);
  engine.time().setPaused(true);
  auto center = std::make_shared<glm::vec2>(0.0f);
  steps.step(6, [&engine, center]() {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    *center = glm::vec2(rect.x + rect.z * 0.5f, rect.y + rect.w * 0.5f);
    mouseEvent(*center, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(2, [center]() { mouseEvent(*center, SDL_EVENT_MOUSE_BUTTON_DOWN); }); // selects it: the gizmo appears
  steps.step(1, [center]() { mouseEvent(*center, SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [&engine, target]() {
    CHECK_EQ(editorOf(engine).selectedEntity, target.id());
    CHECK(ImGuizmo::IsOver()); // its center handle is under the cursor
  });
}

// Dragging a model by its body: the spot grabbed stays under the cursor, the model resting on the surface the cursor
// points at (a tall pillar grabbed near its base keeps to the floor, not jumping onto the wall behind it). With Align
// to surface off it moves like the gizmo's center, on the screen's plane.
namespace {
// Where a world point is on the screen (window units), through the active camera and the Game panel
glm::vec2 screenOf(Engine &engine, const glm::vec3 &world) {
  auto &cameraSystem = engine.getSystemManager().getSystem<CameraSystem>();
  const Camera *camera = engine.tryGet<Camera>(cameraSystem.getActiveCamera());
  const glm::vec4 clip =
      cameraSystem.getProjectionMatrix(*camera) * cameraSystem.getViewMatrix(*camera) * glm::vec4(world, 1.0f);
  const glm::vec4 rect = editorOf(engine).gameViewRect();
  return glm::vec2(rect.x + (clip.x / clip.w * 0.5f + 0.5f) * rect.z,
                   rect.y + (0.5f - clip.y / clip.w * 0.5f) * rect.w);
}

// A floor (top at y = 0), a wall behind it (front face at z = -2.5) and a pillar 3 high on the floor at (0, 1.5, 1)
struct Pillar {
  GameEntity pillar;
};
Pillar pillarScene(Engine &engine, std::optional<bool> align = true) { // nullopt: the editor's default
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(20, 1, 20));
  engine.create("Wall", Desc("box").at(0, 2.5f, -3).size(20, 5, 1));
  Pillar scene{engine.create("Pillar", Desc("box").at(0, 1.5f, 1).size(1, 3, 1))};
  // From above and in front, looking down at the floor: from the test camera's own height the floor is a few pixels
  // of the view and a drag across it hardly moves the cursor
  engine.tryGet<Camera>(engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera())
      ->lookAt(glm::vec3(0, 7, 7), glm::vec3(0, 0, -1));
  // Smaller panels leave the view more of the little test window: pixels too coarse make a drag miss its spot
  editorOf(engine).setUiScale(0.75f);
  showEditor(engine, true);
  engine.time().setPaused(true);
  if (align)
    editorOf(engine).setAlignToSurface(*align);
  return scene;
}

// Presses on `grab` (a world point of the pillar), moves the cursor in steps to where `to` is on the screen, releases
void dragFrom(Engine &engine, testing::Steps &steps, const glm::vec3 &grab, const glm::vec3 &to) {
  steps.step(6, [&engine, grab]() { mouseEvent(screenOf(engine, grab), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine, grab]() { mouseEvent(screenOf(engine, grab), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  // Out to the side first: the view is small, and the way from the grab to the target alone may be under the few
  // pixels that make a press a drag
  const glm::vec3 aside = to + glm::vec3(2.0f, 0.0f, 1.0f);
  for (int part = 1; part <= 3; ++part)
    steps.step(2, [&engine, grab, aside, part]() {
      mouseEvent(glm::mix(screenOf(engine, grab), screenOf(engine, aside), part / 3.0f), SDL_EVENT_MOUSE_MOTION);
    });
  for (int part = 1; part <= 3; ++part)
    steps.step(2, [&engine, aside, to, part]() {
      mouseEvent(glm::mix(screenOf(engine, aside), screenOf(engine, to), part / 3.0f), SDL_EVENT_MOUSE_MOTION);
    });
  // Held at the target a few frames before letting go, so the drag has settled there before the release
  steps.step(2, [&engine, to]() { mouseEvent(screenOf(engine, to), SDL_EVENT_MOUSE_MOTION); });
  steps.step(4, [&engine, to]() { mouseEvent(screenOf(engine, to), SDL_EVENT_MOUSE_BUTTON_UP); });
}
} // namespace

TEST_CASE(docked_editor_body_drag_base_grab_stays_on_the_floor_input) {
  Pillar scene = pillarScene(engine);
  // The cursor goes to where the spot grabbed (0.3 above the floor) would be at z = -1
  dragFrom(engine, steps, glm::vec3(0, 0.3f, 1.5f), glm::vec3(0, 0.3f, -1));
  steps.step(3, [&engine, scene]() {
    CHECK_EQ(editorOf(engine).selectedEntity, scene.pillar.id());
    const glm::vec3 at = scene.pillar.position();
    CHECK_NEAR(at.y, 1.5f, 0.05f);                              // still on the floor
    CHECK_NEAR(scene.pillar.rotation(), glm::vec3(0.0f), 0.5f); // upright
    CHECK(at.z < 0.0f);                                         // it went towards the wall
    CHECK(at.z > -2.0f);                                        // and is not on it
    CHECK_NEAR(at.z, -1.5f, 0.15f); // the grabbed spot (0.5 in front of the center) went to z = -1
  });
}

// Something new (dropped in the view, or made from the Create menu) rests on the surface it lands on as Align to
// surface leaves what it drags: leaning with it, or upright with the Scatter tab's "Lean with the surface" off, and
// never through it (on a wall too). A character stands upright whatever the toggle says.
TEST_CASE(docked_editor_new_objects_rest_on_the_surface) {
  pillarScene(engine);
  EditorUISystem &editor = editorOf(engine);
  const float s = std::sqrt(0.5f);
  const glm::vec3 slope(-s, s, 0.0f), at(5.0f, 0.0f, 5.0f);
  const auto upOf = [&engine](GameEntity entity) {
    return glm::vec3(TransformSystem::calculateModelMatrix(engine.get<Transform>(entity.id()))[1]) / entity.scale().y;
  };

  // A box 1 x 2 x 1, leaning on a 45 degree slope: its up along the normal, its base on the surface
  CHECK(editor.scatter().leanPlaced); // on by default
  GameEntity leaning = engine.create("Leaning", Desc("box").size(1, 2, 1));
  editor.restOnSurface(engine, leaning.id(), at, slope);
  CHECK_NEAR(upOf(leaning), slope, 1e-3f);
  CHECK_NEAR(leaning.position(), at + slope * 1.0f, 1e-3f);

  // Upright on the same slope: its lowest corner touches it (the one 1.5 * sqrt(0.5) below its center along the normal)
  editor.scatter().leanPlaced = false;
  GameEntity upright = engine.create("Upright", Desc("box").size(1, 2, 1));
  editor.restOnSurface(engine, upright.id(), at, slope);
  CHECK_NEAR(upright.rotation(), glm::vec3(0.0f), 1e-3f);
  CHECK_NEAR(upright.position(), at + slope * (1.5f * s), 1e-3f);

  // Upright on a wall facing +Z: against it, not into it
  GameEntity onWall = engine.create("OnWall", Desc("box").size(1, 2, 1));
  editor.restOnSurface(engine, onWall.id(), glm::vec3(0.0f, 2.0f, -2.5f), glm::vec3(0.0f, 0.0f, 1.0f));
  CHECK_NEAR(onWall.rotation(), glm::vec3(0.0f), 1e-3f);
  CHECK_NEAR(onWall.position(), glm::vec3(0.0f, 2.0f, -2.0f), 1e-3f);

  // A character, with leaning on: upright, its capsule on the floor
  editor.scatter().leanPlaced = true;
  GameEntity character = engine.create("Walker", Desc().character());
  editor.restOnSurface(engine, character.id(), at, slope);
  CHECK_NEAR(character.rotation(), glm::vec3(0.0f), 1e-3f);

  // A model without one of its own: the box of its children is what rests (a child 1 below the root, 1 tall)
  GameEntity root = engine.create("Root", Desc().at(0.0f, 0.0f, 0.0f));
  GameEntity part = engine.create("Part", Desc("box").at(0.0f, -1.0f, 0.0f));
  part.setParent(root);
  editor.restOnSurface(engine, root.id(), at, glm::vec3(0.0f, 1.0f, 0.0f));
  CHECK_NEAR(root.position(), at + glm::vec3(0.0f, 1.5f, 0.0f), 1e-3f);
  CHECK_NEAR(root.rotation(), glm::vec3(0.0f), 1e-3f);
}

// A decal has no body: by the gizmo's center it goes over the floor and up the wall, upright there
TEST_CASE(docked_editor_decal_drag_aligns_to_surfaces_input) {
  pillarScene(engine);
  GameEntity decal = engine.create("Decal", Desc().at(3, 0, 1));
  engine.getComponentManager().addInPlace<Decal>(decal.id());
  // A new one goes where the camera looks
  const Transform fresh = EditorUISystem::newDecalPlace(engine);
  CHECK_NEAR(fresh.position.z, 1.5f, 1e-2f); // the pillar's side, upright
  CHECK_NEAR(fresh.rotation, glm::vec3(90, 0, 0), 1e-2f);
  editorOf(engine).selectOnly(decal.id());
  dragFrom(engine, steps, glm::vec3(3, 0, 1), glm::vec3(-2, 0, -1));
  steps.step(2, [decal]() {
    CHECK_NEAR(decal.position(), glm::vec3(-2, 0, -1), 0.4f); // the view is so small that a pixel is this much
    CHECK_NEAR(decal.position().y, 0.0f, 1e-3f);
    CHECK_NEAR(decal.rotation(), glm::vec3(0.0f), 0.1f);
  });
  dragFrom(engine, steps, glm::vec3(-2, 0, -1), glm::vec3(-3, 1.5f, -2.5f));
  steps.step(2, [&engine, decal]() {
    CHECK_NEAR(decal.position(), glm::vec3(-3, 1.5f, -2.5f), 0.4f);
    const glm::mat4 world = TransformSystem::calculateModelMatrix(engine.get<Transform>(decal.id()));
    CHECK_NEAR(glm::vec3(world[1]), glm::vec3(0, 0, 1), 1e-2f);  // off the wall
    CHECK_NEAR(glm::vec3(world[2]), glm::vec3(0, -1, 0), 1e-2f); // its top is up
  });
}

// A press on its picture picks the decal, not the floor under it, and drags it by that spot
TEST_CASE(docked_editor_decal_body_drag_input) {
  pillarScene(engine);
  GameEntity decal = engine.create("Decal", Desc().at(3, 0, 1));
  engine.getComponentManager().addInPlace<Decal>(decal.id()).size = glm::vec2(2.0f);
  editorOf(engine).selectOnly(-1);
  dragFrom(engine, steps, glm::vec3(3.5f, 0, 1.5f), glm::vec3(-2, 0, -1));
  steps.step(2, [&engine, decal]() {
    CHECK_EQ(editorOf(engine).selectedEntity, decal.id());
    CHECK_NEAR(decal.position(), glm::vec3(-2.5f, 0, -1.5f), 0.4f); // the spot pressed went to the cursor
    CHECK_NEAR(decal.position().y, 0.0f, 1e-3f);
    CHECK_EQ(engine.find("Floor").position(), glm::vec3(0, -0.5f, 0));
  });
}

// Something with no model, a lamp, goes on surfaces too, keeping its rotation
TEST_CASE(docked_editor_lamp_drag_aligns_to_surfaces_input) {
  pillarScene(engine);
  const Entity lamp = engine.entities()
                          .create("Lamp")
                          .withTransform(glm::vec3(3, 0, 1), glm::vec3(10, 20, 0))
                          .withLight(Light::point(glm::vec3(1.0f), 1.0f))
                          .build();
  editorOf(engine).selectOnly(lamp);
  dragFrom(engine, steps, glm::vec3(3, 0, 1), glm::vec3(-3, 1.5f, -2.5f));
  steps.step(2, [&engine, lamp]() {
    const Transform &transform = engine.get<Transform>(lamp);
    CHECK_NEAR(transform.position, glm::vec3(-3, 1.5f, -2.5f), 0.4f);
    CHECK_NEAR(transform.position.z, -2.5f, 1e-3f); // on the wall's face
    CHECK_NEAR(transform.rotation, glm::vec3(10, 20, 0), 1e-3f);
  });
}

TEST_CASE(docked_editor_body_drag_is_one_undo_step_input) {
  Pillar scene = pillarScene(engine);
  dragFrom(engine, steps, glm::vec3(0, 0.3f, 1.5f), glm::vec3(0, 0.3f, -1));
  steps.step(3, [&engine, scene]() {
    CHECK(scene.pillar.position().z < 0.0f);
    engine.editing().undo();
  });
  steps.step(2, [&engine]() {
    GameEntity pillar = engine.find("Pillar");
    CHECK_NEAR(pillar.position(), glm::vec3(0, 1.5f, 1), 1e-3f); // the whole drag undone at once
  });
}

// "Edit in viewport" of a Nav Link: each end has a handle, the other end stays in its place in the world, and a drag is
// one undo step
TEST_CASE(docked_editor_nav_link_ends_are_dragged_input) {
  pillarScene(engine);
  GameEntity entity = engine.create("Link", Desc().at(-3, 0, 1));
  entity.setRotation(glm::vec3(0, 90, 0));
  NavLink link;
  link.to = glm::vec3(0, 0, 5); // turned: at (2, 0, 1) in the world
  entity.setNavLink(link);
  const auto farEnd = [&engine]() {
    const Entity at = engine.find("Link").id();
    return glm::vec3(TransformSystem::calculateModelMatrix(engine.get<Transform>(at)) *
                     glm::vec4(engine.get<NavLink>(at).to, 1.0f));
  };
  CHECK_NEAR(farEnd(), glm::vec3(2, 0, 1), 1e-3f);
  steps.step(2, [&engine, entity]() {
    editorOf(engine).setSelection({entity.id()});
    editorOf(engine).editNavLink(true, true);
  });
  dragFrom(engine, steps, glm::vec3(2, 0, 1), glm::vec3(3, 0.5f, 2));
  steps.step(3, [&engine, entity, farEnd]() {
    CHECK_EQ(editorOf(engine).selectedEntity, entity.id());
    CHECK_NEAR(entity.position(), glm::vec3(-3, 0, 1), 1e-3f);
    CHECK(glm::distance(farEnd(), glm::vec3(2, 0, 1)) > 0.5f);
    CHECK(glm::distance(screenOf(engine, farEnd()), screenOf(engine, glm::vec3(3, 0.5f, 2))) <
          4.0f); // under the cursor
    engine.editing().undo();
  });
  steps.step(2, [&engine, farEnd]() {
    CHECK_NEAR(farEnd(), glm::vec3(2, 0, 1), 1e-3f);
    editorOf(engine).setSelection({engine.find("Link").id()});
    editorOf(engine).editNavLink(true, false);
  });
  dragFrom(engine, steps, glm::vec3(-3, 0, 1), glm::vec3(-2, 0.5f, 2));
  steps.step(3, [&engine, farEnd]() {
    CHECK(glm::distance(engine.find("Link").position(), glm::vec3(-3, 0, 1)) > 0.5f);
    CHECK_NEAR(farEnd(), glm::vec3(2, 0, 1), 1e-2f);
  });
}

// "Edit in viewport" of a light kept off its entity: the handle moves the light alone, under the cursor, in one step
TEST_CASE(docked_editor_light_offset_is_dragged_input) {
  Pillar scene = pillarScene(engine);
  const Entity id = scene.pillar.id();
  scene.pillar.setRotation(glm::vec3(0, 90, 0));
  Light lamp = Light::point(glm::vec3(1.0f), 2.0f);
  lamp.position = glm::vec3(0, 0, 2); // turned: at (2, 1.5, 1) in the world, out of the pillar
  engine.getComponentManager().addInPlace<Light>(id, lamp);
  const auto lampAt = [&engine, id]() {
    return lightWorldPosition(engine.get<Light>(id), engine.tryGet<Transform>(id));
  };
  CHECK_NEAR(lampAt(), glm::vec3(2, 1.5f, 1), 1e-3f);
  steps.step(2, [&engine, id]() {
    editorOf(engine).setSelection({id});
    editorOf(engine).editOffset(OffsetHandle::LightOffset);
  });
  dragFrom(engine, steps, glm::vec3(2, 1.5f, 1), glm::vec3(3, 2, 2));
  steps.step(3, [&engine, id, scene, lampAt]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK_NEAR(scene.pillar.position(), glm::vec3(0, 1.5f, 1), 1e-3f);
    CHECK(glm::distance(lampAt(), glm::vec3(2, 1.5f, 1)) > 0.5f);
    CHECK(glm::distance(screenOf(engine, lampAt()), screenOf(engine, glm::vec3(3, 2, 2))) < 4.0f);
    engine.editing().undo();
  });
  steps.step(2, [lampAt]() { CHECK_NEAR(lampAt(), glm::vec3(2, 1.5f, 1), 1e-3f); });
}

namespace {
const glm::vec3 kBladeStart(2, -1.0f / 3.0f, 0), kBladeTip(2, 2.0f / 3.0f, 0);

// The pillar (its scale is (1, 3, 1)) with a thick blade beside it, from (2, 0.5, 1) to (2, 3.5, 1) and 0.6 thick in
// the world, its Tip picked (in this small view the Start is a few pixels from the radius dot)
Entity bladeScene(Engine &engine, testing::Steps &steps) {
  const Entity id = pillarScene(engine).pillar.id();
  Hitbox blade;
  blade.start = kBladeStart;
  blade.tip = kBladeTip;
  blade.radius = 0.2f;
  engine.getComponentManager().addInPlace<Hitbox>(id, blade);
  steps.step(2, [&engine, id]() {
    editorOf(engine).setSelection({id});
    editorOf(engine).editOffset(OffsetHandle::HitboxTip);
  });
  return id;
}
} // namespace

// A press on another point's dot picks it and drags it in the same go; the middle's takes the whole blade
TEST_CASE(docked_editor_dot_is_picked_and_dragged_input) {
  const Entity id = bladeScene(engine, steps);
  dragFrom(engine, steps, glm::vec3(2, 2, 1), glm::vec3(3, 2, 2));
  steps.step(3, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::HitboxCenter);
    const Hitbox &blade = engine.get<Hitbox>(id);
    CHECK_NEAR(blade.tip - blade.start, kBladeTip - kBladeStart, 1e-3f);
    CHECK(glm::distance(blade.start, kBladeStart) > 0.5f);
    const glm::vec3 middle = glm::vec3(TransformSystem::calculateModelMatrix(engine.get<Transform>(id)) *
                                       glm::vec4((blade.start + blade.tip) * 0.5f, 1.0f));
    CHECK(glm::distance(screenOf(engine, middle), screenOf(engine, glm::vec3(3, 2, 2))) < 4.0f);
    CHECK_NEAR(engine.get<Transform>(id).position, glm::vec3(0, 1.5f, 1), 1e-3f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() { CHECK_NEAR(engine.get<Hitbox>(id).start, kBladeStart, 1e-3f); });
}

// Snap on: whole steps of these handles' own, not of the gizmo for whole objects
TEST_CASE(docked_editor_handles_snap_by_their_own_step_input) {
  const Entity id = bladeScene(engine, steps);
  steps.step(1, [&engine]() {
    editorOf(engine).setGizmoSnap(true);
    editorOf(engine).componentHandles().setSteps(0.3f, 15.0f);
  });
  const glm::vec3 from(2.0f, 1.25f, 1.0f);
  const glm::vec3 side = glm::normalize(glm::cross(glm::vec3(0, 1, 0), glm::vec3(0, 7, 7) - from));
  dragFrom(engine, steps, from + side * 0.6f, from + side * 1.15f);
  steps.step(3, [&engine, id]() {
    const float taken = engine.get<Hitbox>(id).radius * 3.0f / 0.3f; // steps, in the world
    CHECK_NEAR(taken, std::round(taken), 1e-3f);
    CHECK(taken > 2.5f); // it was at 2
    editorOf(engine).setGizmoSnap(false);
    editorOf(engine).componentHandles().setSteps(0.05f, 15.0f);
  });
}

// The dot on the capsule's side makes it thicker and nothing else
TEST_CASE(docked_editor_radius_dot_is_dragged_input) {
  const Entity id = bladeScene(engine, steps);
  // A quarter of the way up, across the blade and the view from the camera at (0, 7, 7)
  const glm::vec3 from(2, 1.25f, 1);
  const glm::vec3 side = glm::normalize(glm::cross(glm::vec3(0, 1, 0), glm::vec3(0, 7, 7) - from));
  dragFrom(engine, steps, from + side * 0.6f, from + side * 1.1f);
  steps.step(3, [&engine, id]() {
    const Hitbox &blade = engine.get<Hitbox>(id);
    CHECK_NEAR(blade.radius * 3.0f, 1.1f, 0.15f); // a pixel of this small view is about 0.1
    CHECK_NEAR(blade.start, kBladeStart, 1e-4f);
    CHECK_NEAR(blade.tip, kBladeTip, 1e-4f);
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() { CHECK_NEAR(engine.get<Hitbox>(id).radius, 0.2f, 1e-4f); });
}

namespace {
void clickAt(testing::Steps &steps, const std::function<glm::vec2()> &at) {
  steps.step(6, [at]() { mouseEvent(at(), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [at]() { mouseEvent(at(), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(3, [at]() { mouseEvent(at(), SDL_EVENT_MOUSE_BUTTON_UP); });
}

// The pillar as a directional light along +X, its direction being edited
Entity sunScene(Engine &engine, testing::Steps &steps) {
  const Entity id = pillarScene(engine).pillar.id();
  engine.getComponentManager().addInPlace<Light>(id, Light::directional(glm::vec3(1, 0, 0)));
  steps.step(2, [&engine, id]() {
    editorOf(engine).setSelection({id});
    editorOf(engine).editOffset(OffsetHandle::LightDirection);
  });
  return id;
}
} // namespace

// The body of the capsule itself drags the whole blade, whichever point is picked; a click alone changes nothing
TEST_CASE(docked_editor_blade_is_dragged_by_its_body_input) {
  const Entity id = bladeScene(engine, steps);
  steps.step(1, [&engine]() { editorOf(engine).editOffset(OffsetHandle::HitboxStart); });
  // From nearer, for the blade to be longer than its dots are wide
  engine.tryGet<Camera>(engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera())
      ->lookAt(glm::vec3(2, 2, 4.2f), glm::vec3(2, 2, 1));
  const glm::vec3 grab(2, 2.6f, 1.6f); // on its front, between the dots of its middle and its tip
  clickAt(steps, [&engine, grab]() { return screenOf(engine, grab); });
  steps.step(2, [&engine, id]() {
    CHECK_NEAR(engine.get<Hitbox>(id).start, kBladeStart, 1e-6f);
    CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::HitboxStart);
  });
  dragFrom(engine, steps, grab, grab - glm::vec3(1, 0, 0));
  steps.step(3, [&engine, id]() {
    const Hitbox &blade = engine.get<Hitbox>(id);
    CHECK_NEAR(blade.tip - blade.start, kBladeTip - kBladeStart, 1e-3f);
    CHECK_NEAR(blade.start.x, kBladeStart.x - 1.0f, 0.15f);
    CHECK_NEAR(blade.start.z, kBladeStart.z, 1e-3f); // on the plane that faces the camera
    CHECK_NEAR(blade.radius, 0.2f, 1e-5f);
    CHECK_NEAR(engine.get<Transform>(id).position, glm::vec3(0, 1.5f, 1), 1e-3f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() {
    CHECK_NEAR(engine.get<Hitbox>(id).start, kBladeStart, 1e-3f);
    editorOf(engine).stopViewportEdit(); // the blade is nothing to press on now
  });
  dragFrom(engine, steps, grab, grab - glm::vec3(1, 0, 0));
  steps.step(3, [&engine, id]() { CHECK_NEAR(engine.get<Hitbox>(id).start, kBladeStart, 1e-3f); });
}

// How far a light reaches, by its dot
TEST_CASE(docked_editor_light_range_is_dragged_input) {
  const Entity id = pillarScene(engine).pillar.id();
  engine.getComponentManager().addInPlace<Light>(id, Light::point().withRange(2.0f));
  steps.step(2, [&engine, id]() {
    editorOf(engine).setSelection({id});
    editorOf(engine).editOffset(OffsetHandle::LightOffset);
  });
  const glm::vec3 at(0, 1.5f, 1), right(1, 0, 0); // across the view of the camera at x = 0
  dragFrom(engine, steps, at + right * 2.0f, at + right * 3.0f);
  steps.step(3, [&engine, id]() {
    CHECK_NEAR(engine.get<Light>(id).range, 3.0f, 0.3f);
    CHECK_NEAR(engine.get<Light>(id).position, glm::vec3(0.0f), 1e-6f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() { CHECK_NEAR(engine.get<Light>(id).range, 2.0f, 1e-4f); });
}

// The dot of a direction already picked is away from its gizmo: a press on it is still not for what is behind it
TEST_CASE(docked_editor_picked_direction_dot_keeps_the_selection_input) {
  const Entity id = sunScene(engine, steps);
  clickAt(steps, [&engine, id]() {
    const Light &light = engine.get<Light>(id);
    const Transform &transform = engine.get<Transform>(id);
    return screenOf(engine, lightWorldPosition(light, &transform) +
                                lightWorldDirection(light, &transform) * lightArrowLength(light));
  });
  steps.step(2, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::LightDirection);
    CHECK_NEAR(engine.get<Light>(id).direction, glm::vec3(1, 0, 0), 1e-6f);
  });
}

// A direction turned with Snap on lands on whole steps, and gets past the first
TEST_CASE(docked_editor_direction_is_turned_in_steps_input) {
  const Entity id = sunScene(engine, steps);
  const auto at = std::make_shared<glm::vec2>(0.0f);
  const auto found = std::make_shared<bool>(false);
  const auto center = [&engine, id]() { return screenOf(engine, engine.get<Transform>(id).position); };
  steps.step(1, [&engine]() { editorOf(engine).setGizmoSnap(true); });
  for (int reach = 4; reach < 48; ++reach) // out from the middle to the first ring
    steps.step(2, [at, found, center, reach]() {
      *found = *found || (reach > 5 && ImGuizmo::IsOver());
      if (!*found) {
        *at = center() + glm::vec2(0.0f, -static_cast<float>(reach));
        mouseEvent(*at, SDL_EVENT_MOUSE_MOTION);
      }
    });
  steps.step(2, [at, found]() {
    CHECK(*found);
    mouseEvent(*at, SDL_EVENT_MOUSE_BUTTON_DOWN);
  });
  for (int part = 1; part <= 6; ++part)
    steps.step(2, [at, center, part]() {
      const float angle = glm::radians(12.0f * static_cast<float>(part));
      const glm::vec2 arm = *at - center();
      mouseEvent(center() + glm::vec2(arm.x * std::cos(angle) - arm.y * std::sin(angle),
                                      arm.x * std::sin(angle) + arm.y * std::cos(angle)),
                 SDL_EVENT_MOUSE_MOTION);
    });
  steps.step(3, [center]() { mouseEvent(center(), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(2, [&engine, id]() {
    const glm::vec3 now = glm::normalize(engine.get<Light>(id).direction);
    CHECK(glm::degrees(std::acos(glm::clamp(now.x, -1.0f, 1.0f))) > 20.0f);
    CHECK_NEAR(snappedDirection(now, 15.0f), now, 1e-3f);
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    editorOf(engine).setGizmoSnap(false);
  });
}

// A press that does not move the mouse only picks: with Snap on it would round the radius
TEST_CASE(docked_editor_click_on_the_radius_dot_changes_nothing_input) {
  const Entity id = bladeScene(engine, steps);
  steps.step(1, [&engine]() {
    editorOf(engine).setGizmoSnap(true);
    editorOf(engine).componentHandles().setSteps(0.25f, 15.0f); // 0.6 is not on a step
  });
  const glm::vec3 from(2.0f, 1.25f, 1.0f);
  const glm::vec3 dot = from + glm::normalize(glm::cross(glm::vec3(0, 1, 0), glm::vec3(0, 7, 7) - from)) * 0.6f;
  clickAt(steps, [&engine, dot]() { return screenOf(engine, dot); });
  steps.step(2, [&engine, id]() {
    CHECK_NEAR(engine.get<Hitbox>(id).radius, 0.2f, 1e-7f);
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    editorOf(engine).setGizmoSnap(false);
    editorOf(engine).componentHandles().setSteps(0.05f, 15.0f);
  });
}

TEST_CASE(docked_editor_handle_steps_are_kept_with_the_settings) {
  pillarScene(engine);
  steps.step(3, [&engine]() {
    ComponentHandles &handles = editorOf(engine).componentHandles();
    handles.setSteps(0.125f, 7.5f);
    const std::string saved = ImGui::SaveIniSettingsToMemory();
    handles.setSteps(1.0f, 45.0f);
    ImGui::LoadIniSettingsFromMemory(saved.c_str(), saved.size());
    CHECK_NEAR(handles.step(), 0.125f, 1e-4f);
    CHECK_NEAR(handles.angle(), 7.5f, 1e-4f);
    handles.setSteps(0.05f, 15.0f);
  });
}

namespace {
// A knight twice its size with thicker hurtboxes, which are being edited (no bone picked yet)
Entity knightScene(Engine &engine, testing::Steps &steps) {
  pillarScene(engine);
  GameEntity body = engine.create("Knight", Desc().at(3, 1.9f, 1).character());
  GameEntity model = engine.create("Knight Model", Desc("models/knight/knight.glb").at(3, 0.1f, 1).size(1.6f));
  model.setParent(body);
  model.setAnimator("../tests/fixtures/animators/footik_none.json");
  body.setHurtboxes();
  const Entity id = body.id();
  engine.get<Hurtboxes>(id).scale = 1.5f;
  steps.step(5, [&engine, id]() {
    editorOf(engine).setSelection({id});
    editorOf(engine).editOffset(OffsetHandle::HurtboxStart);
  });
  return id;
}

RagdollSystem::HurtCapsule hurtboxOf(Engine &engine, Entity id, const std::string &bone) {
  std::vector<RagdollSystem::HurtCapsule> capsules;
  engine.getSystemManager().getSystem<RagdollSystem>().hurtCapsules(id, capsules);
  for (const RagdollSystem::HurtCapsule &capsule : capsules)
    if (capsule.bone == bone)
      return capsule;
  CHECK(false);
  return {};
}
} // namespace

// With "Edit in viewport" on, a click on a bone's capsule picks that bone, the first one included; one on a dot picks
// the dot. Neither changes the capsule
TEST_CASE(docked_editor_click_picks_a_hurtbox_input) {
  const Entity id = knightScene(engine, steps);
  const auto middle = [&engine, id]() {
    const RagdollSystem::HurtCapsule head = hurtboxOf(engine, id, "head");
    return screenOf(engine, (head.a + head.b) * 0.5f);
  };
  steps.step(2, [&engine]() { CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::None); });
  clickAt(steps, middle);
  steps.step(2, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK_EQ(editorOf(engine).hurtboxBone(), std::string("head"));
    CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::HurtboxStart);
    CHECK(engine.get<Hurtboxes>(id).bones.empty()); // picked, not changed
  });
  clickAt(steps, middle);
  steps.step(2, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK(engine.get<Hurtboxes>(id).bones.empty());
  });
}

// What the drags write, through the bone's space, the model's size and the thickness of all: what the world shows
TEST_CASE(hurtbox_center_and_radius_are_set_in_the_world) {
  const Entity id = knightScene(engine, steps);
  steps.step(2, [&engine, id]() {
    EditorUISystem &editor = editorOf(engine);
    ComponentManager &components = engine.getComponentManager();
    SystemManager &systems = engine.getSystemManager();
    editor.pickHurtboxBone("head");
    const RagdollSystem::HurtCapsule before = hurtboxOf(engine, id, "head");
    const std::optional<glm::mat4> place = editor.hurtboxHandleMatrix(systems, components, OffsetHandle::HurtboxCenter);
    CHECK(place.has_value());
    if (!place)
      return;
    CHECK_NEAR(glm::vec3((*place)[3]), (before.a + before.b) * 0.5f, 1e-4f);
    const glm::vec3 moved(0.2f, -0.1f, 0.3f);
    editor.setHurtboxHandle(systems, components, OffsetHandle::HurtboxCenter, glm::vec3((*place)[3]) + moved);
    editor.setHurtboxRadius(systems, components, 0.42f);
    const RagdollSystem::HurtCapsule after = hurtboxOf(engine, id, "head");
    CHECK_NEAR(after.a, before.a + moved, 1e-3f);
    CHECK_NEAR(after.b, before.b + moved, 1e-3f);
    CHECK_NEAR(after.radius, 0.42f, 1e-3f);
  });
}

TEST_CASE(docked_editor_body_drag_top_grab_holds_the_spot_in_the_air_input) {
  // The trade-off of grabbing high: the cursor holds a spot 2.8 above the floor, so for the same cursor as the base
  // grab (over the floor at z = -1) the pillar comes out nearer the camera, where the ray is that high; still on the
  // floor
  Pillar scene = pillarScene(engine);
  dragFrom(engine, steps, glm::vec3(0, 2.8f, 1.5f), glm::vec3(0, 0.3f, -1));
  steps.step(3, [scene]() {
    const glm::vec3 at = scene.pillar.position();
    CHECK_NEAR(at.y, 1.5f, 0.05f);
    CHECK(at.z > 1.4f); // it moved (it was at 1)
  });
}

TEST_CASE(docked_editor_press_without_a_drag_only_selects_input) {
  Pillar scene = pillarScene(engine);
  steps.step(6, [&engine]() { mouseEvent(screenOf(engine, glm::vec3(0, 0.3f, 1.5f)), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine]() { mouseEvent(screenOf(engine, glm::vec3(0, 0.3f, 1.5f)), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [&engine]() { mouseEvent(screenOf(engine, glm::vec3(0, 0.3f, 1.5f)), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(2, [&engine, scene]() {
    CHECK_EQ(editorOf(engine).selectedEntity, scene.pillar.id());
    CHECK_NEAR(scene.pillar.position(), glm::vec3(0, 1.5f, 1), 1e-4f);
  });
}

TEST_CASE(docked_editor_body_drag_without_align_moves_on_the_screen_plane_input) {
  // Align off: like the gizmo's center, the grabbed spot moves on the plane through it facing the camera, the rotation
  // kept: sent one unit along the camera's up (which lies in that plane), the pillar goes one unit along it too
  Pillar scene = pillarScene(engine, false);
  const glm::vec3 grab(0, 0.3f, 1.5f);
  // pillarScene's camera looks from (0, 7, 7) at (0, 0, -1); its up
  const glm::vec3 forward = glm::normalize(glm::vec3(0, 0, -1) - glm::vec3(0, 7, 7));
  const glm::vec3 up = glm::normalize(glm::cross(glm::cross(forward, glm::vec3(0, 1, 0)), forward));
  dragFrom(engine, steps, grab, grab + up);
  steps.step(3, [&engine, scene, up]() {
    CHECK_EQ(editorOf(engine).selectedEntity, scene.pillar.id());
    CHECK_NEAR(scene.pillar.position(), glm::vec3(0, 1.5f, 1) + up, 0.1f);
    CHECK(scene.pillar.position().y > 2.0f); // lifted, as the gizmo's center would
    CHECK_NEAR(scene.pillar.rotation(), glm::vec3(0.0f), 1e-3f);
  });
}

// By default (Align to surface on) a body drag down the screen, towards the camera, keeps the model on the floor: on
// the screen's plane (Align off) the same drag would take it through the floor
TEST_CASE(docked_editor_body_drag_keeps_to_the_floor_by_default_input) {
  Pillar scene = pillarScene(engine, std::nullopt);
  CHECK(editorOf(engine).alignsToSurface());
  dragFrom(engine, steps, glm::vec3(0, 0.3f, 1.5f), glm::vec3(0, 0.3f, 4.0f));
  steps.step(3, [&engine, scene]() {
    CHECK_EQ(editorOf(engine).selectedEntity, scene.pillar.id());
    const glm::vec3 at = scene.pillar.position();
    CHECK_NEAR(at.y, 1.5f, 0.05f); // standing on the floor, not sunk into it
    CHECK(at.z > 2.5f);            // it came towards the camera
  });
}

namespace {
// A character as the games build one: an empty root (where the physics and the script would be) with the mesh as its
// child, and a sword under the mesh (low and to the side, off the gizmo); placed where pillarScene's pillar is, the
// pillar itself moved out of the way
struct Character {
  GameEntity root, body, sword;
};
Character characterScene(Engine &engine) {
  Pillar scene = pillarScene(engine);
  scene.pillar.setPosition(glm::vec3(8, 1.5f, 1));
  Character character{engine.create("Character", Desc().at(0, 1.5f, 1)),
                      engine.create("Body", Desc("box").at(0, 1.5f, 1).size(1, 3, 1)),
                      engine.create("Sword", Desc("box").at(-1.6f, 0.3f, 1.5f).size(2, 0.4f, 0.4f))};
  CHECK(character.body.setParent(character.root));
  CHECK(character.sword.setParent(character.body));
  return character;
}

void clickAt(Engine &engine, testing::Steps &steps, const glm::vec3 &point) {
  steps.step(4, [&engine, point]() { mouseEvent(screenOf(engine, point), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine, point]() { mouseEvent(screenOf(engine, point), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(4, [&engine, point]() { mouseEvent(screenOf(engine, point), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(4, []() {}); // the release reaches the editor a few frames later
}
} // namespace

// As in Unity: the first click on a model picks the whole object (its hierarchy's root), each next click on it goes one
// level down towards the model clicked, and stays there
TEST_CASE(docked_editor_click_picks_the_root_then_steps_down_input) {
  Character character = characterScene(engine);
  const glm::vec3 onSword(-2.2f, 0.3f, 1.7f); // away from the gizmo, which sits on the root
  clickAt(engine, steps, onSword);
  steps.step(1, [&engine, character]() { CHECK_EQ(editorOf(engine).selectedEntity, character.root.id()); });
  clickAt(engine, steps, onSword);
  steps.step(1, [&engine, character]() { CHECK_EQ(editorOf(engine).selectedEntity, character.body.id()); });
  clickAt(engine, steps, onSword);
  steps.step(1, [&engine, character]() { CHECK_EQ(editorOf(engine).selectedEntity, character.sword.id()); });
  clickAt(engine, steps, onSword);
  steps.step(1, [&engine, character]() { CHECK_EQ(editorOf(engine).selectedEntity, character.sword.id()); });
  // Another object starts over at its own root
  clickAt(engine, steps, glm::vec3(8, 0.3f, 1.5f));
  steps.step(1, [&engine]() { CHECK_EQ(engine.entity(editorOf(engine).selectedEntity).name(), "Pillar"); });
  clickAt(engine, steps, glm::vec3(0, 0.3f, 1.5f));
  steps.step(1, [&engine, character]() { CHECK_EQ(editorOf(engine).selectedEntity, character.root.id()); });
}

// Every step down is shown in the Scene Explorer too: the list opens the group and scrolls to the entity, here the last
// of many
TEST_CASE(docked_editor_step_down_scrolls_the_explorer_input) {
  Character character = characterScene(engine);
  engine.setWindowSize(1500, 1100); // room for the list
  for (int i = 0; i < 300; ++i)
    engine.create("Sibling").setParent(character.root);
  character.sword.destroy(); // the last one takes its place
  GameEntity last = engine.create("Last", Desc("box").at(-1.6f, 0.3f, 1.5f).size(2, 0.4f, 0.4f));
  CHECK(last.setParent(character.root));
  const glm::vec3 onLast(-2.2f, 0.3f, 1.7f); // away from the gizmo, which sits on the root
  auto scrolled = [] {
    const ImGuiWindow *list = testing::widgets::window("/Hierarchy");
    return list ? list->Scroll.y : 0.0f;
  };
  clickAt(engine, steps, onLast);
  steps.step(1, [&engine, character, scrolled]() {
    CHECK_EQ(editorOf(engine).selectedEntity, character.root.id());
    CHECK(scrolled() < 1000.0f); // the group's own row is near the top
  });
  clickAt(engine, steps, onLast);
  steps.step(1, [&engine, last, scrolled]() {
    CHECK_EQ(editorOf(engine).selectedEntity, last.id());
    CHECK(scrolled() > 2000.0f); // past the 300 rows before it
  });
}

// The Assets panel: a model's arrow opens it on its materials, and one is dragged from there. Let go over nothing, no
// file is made.
TEST_CASE(docked_editor_drags_a_material_out_of_a_model_input) {
  showEditor(engine, true);
  engine.setWindowSize(1500, 1100);
  engine.time().setPaused(true);
  const std::string oak = "models/tree/oak_b.glb";
  steps.step(4, [&engine, oak]() { editorOf(engine).revealAsset(oak); });
  steps.step(4, [oak]() {
    const ImGuiWindow *panel = ImGui::FindWindowByName("Assets");
    CHECK(panel != nullptr);
    if (!panel)
      return;
    ImGuiID arrow = panel->ID;
    for (const std::string &id : {std::string("##assetRows"), oak, std::string("##open")})
      arrow = ImHashStr(id.c_str(), 0, arrow);
    ImGui::ActivateItemByID(arrow);
  });
  // The rows: the header, "..", oak_a, oak_b and, once it is read, its bark and leaves
  auto leaves = std::make_shared<glm::vec2>(0.0f);
  steps.step(60, [leaves]() {
    const ImGuiWindow *rows = testing::widgets::window("##assetRows");
    if (!rows)
      return;
    const float height = ImGui::GetTextLineHeight() + 2.0f * ImGui::GetStyle().CellPadding.y;
    *leaves = {rows->InnerRect.Min.x + 80.0f, rows->InnerRect.Min.y + height * 5.5f - rows->Scroll.y};
    mouseEvent(*leaves, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(2, [leaves]() { mouseEvent(*leaves, SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [&engine]() {
    const glm::vec4 view = editorOf(engine).gameViewRect();
    mouseEvent({view.x + view.z * 0.5f, view.y + view.w * 0.5f}, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(3, [&engine, oak]() {
    const ImGuiPayload *payload = ImGui::GetDragDropPayload();
    CHECK(payload != nullptr);
    if (payload)
      CHECK_EQ(std::string(static_cast<const char *>(payload->Data)), oak + "#1");
    const glm::vec4 view = editorOf(engine).gameViewRect();
    mouseEvent({view.x + view.z * 0.5f, view.y + view.w * 0.5f}, SDL_EVENT_MOUSE_BUTTON_UP);
  });
  steps.step(2, [&engine]() {
    CHECK_EQ(editorOf(engine).statusMessage(), std::string("Drop it on a model"));
    CHECK(!std::filesystem::exists(EngineConfig::resolveAsset("models/tree/oak_b_materials")));
  });
}

// A drag by the body of an unselected character moves the whole character, the mesh kept on its root
TEST_CASE(docked_editor_body_drag_moves_the_root_of_the_model_input) {
  Character character = characterScene(engine);
  const glm::vec3 grab(0, 0.3f, 1.5f);
  dragFrom(engine, steps, grab, grab + glm::vec3(-2, 0, 0));
  steps.step(3, [&engine, character]() {
    CHECK_EQ(editorOf(engine).selectedEntity, character.root.id());
    CHECK(character.root.position().x < -1.0f);
    CHECK_NEAR(character.body.position() - character.root.position(), glm::vec3(0.0f), 1e-3f);
  });
}

// With the root selected, a drag on the mesh still moves the root (the step down is only for a click)
TEST_CASE(docked_editor_body_drag_of_a_selected_root_keeps_it_input) {
  Character character = characterScene(engine);
  const glm::vec3 grab(0, 0.3f, 1.5f);
  clickAt(engine, steps, grab);
  dragFrom(engine, steps, grab, grab + glm::vec3(-2, 0, 0));
  steps.step(3, [&engine, character]() {
    CHECK_EQ(editorOf(engine).selectedEntity, character.root.id());
    CHECK(character.root.position().x < -1.0f);
    CHECK_NEAR(character.body.position() - character.root.position(), glm::vec3(0.0f), 1e-3f);
  });
}

// Solid with a character selected by its root (which has no model of its own): its mesh stops against what is in the
// way. The body (1 wide) at x = 0 is dragged towards the pillar moved to x = 3: the body's face stops at the pillar's.
TEST_CASE(docked_editor_solid_drag_of_a_root_stops_at_a_wall_input) {
  Character character = characterScene(engine);
  engine.find("Pillar").setPosition(glm::vec3(3, 1.5f, 1));
  character.sword.destroy(); // only the body: its faces are what the check measures
  editorOf(engine).setGizmoSolid(true);
  editorOf(engine).setAlignToSurface(false); // with it, the cursor over the pillar would put the character on top
  const glm::vec3 grab(0, 0.3f, 1.5f);
  dragFrom(engine, steps, grab, grab + glm::vec3(5, 0, 0));
  steps.step(3, [&engine, character]() {
    CHECK_EQ(editorOf(engine).selectedEntity, character.root.id());
    CHECK(character.root.position().x > 1.0f);         // it moved
    CHECK(character.root.position().x < 2.0f + 1e-3f); // and stopped against the pillar (its face at 2.5)
    CHECK_NEAR(character.root.position().y, 1.5f, 1e-3f);
    CHECK_NEAR(character.body.position() - character.root.position(), glm::vec3(0.0f), 1e-3f);
  });
}

// Resize with a character selected by its root: the handles are on the faces of its mesh, and dragging the top one
// grows the root (so the mesh with it) upwards, its bottom staying on the floor
TEST_CASE(docked_editor_resize_handles_of_a_root_input) {
  Character character = characterScene(engine);
  character.sword.destroy();
  const glm::vec3 grab(0, 0.3f, 1.5f);
  clickAt(engine, steps, grab);
  steps.step(1, [&engine]() { editorOf(engine).setResizeTool(); });
  // The top face's center (the body is 3 high, standing on the floor), dragged 1 up
  const glm::vec3 top(0, 3, 1), to(0, 4, 1);
  steps.step(4, [&engine, top]() { mouseEvent(screenOf(engine, top), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine, top]() { mouseEvent(screenOf(engine, top), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  for (int part = 1; part <= 3; ++part)
    steps.step(2, [&engine, top, to, part]() {
      mouseEvent(screenOf(engine, glm::mix(top, to, part / 3.0f)), SDL_EVENT_MOUSE_MOTION);
    });
  steps.step(1, [&engine, top]() { // the system's late report of where the real pointer was
    SDL_Event late{};
    late.type = SDL_EVENT_MOUSE_MOTION;
    late.motion.windowID = windowId();
    late.motion.x = screenOf(engine, top).x;
    late.motion.y = screenOf(engine, top).y;
    SDL_PushEvent(&late);
  });
  steps.step(4, [&engine, to]() { mouseEvent(screenOf(engine, to), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [&engine, character]() {
    CHECK_EQ(editorOf(engine).selectedEntity, character.root.id());
    CHECK_NEAR(character.root.scale().y, 4.0f / 3.0f, 0.05f);
    CHECK_NEAR(character.root.position().y, 2.0f, 0.05f); // the bottom at 0: half of 4 up
    CHECK_NEAR(character.body.position().y, 2.0f, 0.05f);
  });
}

// The scatter brush (View > Terrain > Scatter): a drag in the view paints instances on the floor, as one undo step;
// Shift+drag removes them. A floor (top at y = 0) and the camera above and in front, as for the body drags.
namespace {
EditorUISystem::Scatter &scatterSetup(Engine &engine) {
  engine.create("Floor", Desc("box").at(0, -0.5f, 0).size(20, 1, 20));
  engine.tryGet<Camera>(engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera())
      ->lookAt(glm::vec3(0, 7, 7), glm::vec3(0, 0, -1));
  showEditor(engine, true);
  engine.time().setPaused(true);
  auto &editor = editorOf(engine);
  editor.showTerrainWindow(EditorUISystem::TerrainTab::Scatter);
  auto &scatter = editor.scatter();
  scatter.painting = true;
  scatter.assets = {"models/cylinder/cylinder.obj"}; // 1 wide, 1 high, centered on its origin
  scatter.settings.radius = 2.0f;
  scatter.settings.density = 50.0f; // 6 in a circle of radius 2
  scatter.settings.spacing = 1.0f;
  scatter.settings.scaleMin = scatter.settings.scaleMax = 1.0f;
  scatter.settings.randomYaw = false;
  return scatter;
}

// A stroke: presses at `from`, moves to `to` in steps, lets go
void stroke(Engine &engine, testing::Steps &steps, const glm::vec3 &from, const glm::vec3 &to) {
  steps.step(6, [&engine, from]() { mouseEvent(screenOf(engine, from), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine, from]() { mouseEvent(screenOf(engine, from), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  for (int part = 1; part <= 4; ++part)
    steps.step(2, [&engine, from, to, part]() {
      mouseEvent(glm::mix(screenOf(engine, from), screenOf(engine, to), part / 4.0f), SDL_EVENT_MOUSE_MOTION);
    });
  steps.step(3, [&engine, to]() { mouseEvent(screenOf(engine, to), SDL_EVENT_MOUSE_BUTTON_UP); });
}

std::vector<GameEntity> scattered(Engine &engine) {
  std::vector<GameEntity> found;
  for (const GameEntity &group : engine.findTagged("scatter"))
    for (const GameEntity &child : group.children())
      found.push_back(child);
  return found;
}
} // namespace

TEST_CASE(docked_editor_scatter_paints_on_the_floor_input) {
  scatterSetup(engine);
  stroke(engine, steps, glm::vec3(-1, 0, 0), glm::vec3(1, 0, 0));
  steps.step(2, [&engine]() {
    const std::vector<GameEntity> placed = scattered(engine);
    CHECK(placed.size() >= 6); // the first dab fills its circle, the moves add more beside it
    CHECK(engine.findTagged("scatter").size() == 1);
    for (size_t i = 0; i < placed.size(); ++i) {
      const glm::vec3 at = placed[i].position();
      CHECK_NEAR(at.y, 0.5f, 0.02f); // standing on the floor
      CHECK_NEAR(placed[i].rotation(), glm::vec3(0.0f), 0.01f);
      CHECK(std::abs(at.x) <= 3.5f && std::abs(at.z) <= 2.5f);
      for (size_t j = i + 1; j < placed.size(); ++j) {
        const glm::vec3 other = placed[j].position();
        CHECK(glm::distance(glm::vec2(at.x, at.z), glm::vec2(other.x, other.z)) >= 1.0f - 1e-3f);
      }
    }
    CHECK_EQ(editorOf(engine).selectedEntity, -1); // the clicks painted, they did not select the floor
    engine.editing().undo();
  });
  steps.step(2, [&engine]() {
    CHECK(scattered(engine).empty()); // the stroke is one undo step
    CHECK(engine.findTagged("scatter").empty());
    CHECK(engine.find("Floor").valid());
  });
}

TEST_CASE(docked_editor_scatter_shift_drag_erases_input) {
  scatterSetup(engine);
  stroke(engine, steps, glm::vec3(-1, 0, 0), glm::vec3(1, 0, 0));
  size_t *before = new size_t(0);
  steps.step(2, [&engine, before]() {
    *before = scattered(engine).size();
    CHECK(*before >= 6);
    pressWithShift(SDL_SCANCODE_LSHIFT, true);
  });
  // A small brush at the left end: only what is near it goes
  steps.step(1, [&engine]() { editorOf(engine).scatter().settings.radius = 1.5f; });
  stroke(engine, steps, glm::vec3(-1, 0, 0), glm::vec3(-1, 0, 0.01f));
  steps.step(2, [&engine, before]() {
    pressWithShift(SDL_SCANCODE_LSHIFT, false);
    const std::vector<GameEntity> left = scattered(engine);
    CHECK(left.size() < *before);
    for (const GameEntity &entity : left) {
      const glm::vec3 at = entity.position();
      CHECK(glm::distance(glm::vec2(at.x, at.z), glm::vec2(-1, 0)) >
            1.5f - 0.1f); // the brush is where a pixel points, a few cm off
    }
    CHECK(engine.find("Floor").valid()); // only the brush's instances are removed
    delete before;
  });
}

TEST_CASE(docked_editor_scatter_off_clicks_select_again_input) {
  scatterSetup(engine).painting = false;
  stroke(engine, steps, glm::vec3(0, 0, 0), glm::vec3(0, 0, 0.01f));
  steps.step(2, [&engine]() {
    CHECK(scattered(engine).empty());
    CHECK_EQ(editorOf(engine).selectedEntity, engine.find("Floor").id());
  });
}

// The terrain brush: a drag in the view raises the ground under it as one undo step, and neither selects nor moves
// anything
TEST_CASE(docked_editor_terrain_brush_raises_the_ground_input) {
  const Entity ground = engine.editing().createTerrain("Ground", glm::vec3(0.0f), 64.0f, 40.0f, 129);
  engine.tryGet<Camera>(engine.getSystemManager().getSystem<CameraSystem>().getActiveCamera())
      ->lookAt(glm::vec3(0, 7, 7), glm::vec3(0, 0, -1));
  showEditor(engine, true);
  engine.time().setPaused(true);
  auto &editor = editorOf(engine);
  editor.selectOnly(ground);
  editor.showTerrainWindow(EditorUISystem::TerrainTab::Sculpt);
  steps.step(3, [&engine]() {
    auto &editor = editorOf(engine);
    editor.terrainTool().tool = terrainBrush::Tool::Raise;
    editor.terrainTool().radius = 2.0f;
  });
  stroke(engine, steps, glm::vec3(-1, 0, 0), glm::vec3(1, 0, 0));
  auto raised = std::make_shared<float>(0.0f);
  steps.step(3, [&engine, ground, raised]() {
    *raised = *engine.terrainHeight(0.0f, 0.0f);
    CHECK(*raised > 0.002f); // the brush follows real time, of which a test frame takes little
    CHECK_NEAR(*engine.terrainHeight(8.0f, 0.0f), 0.0f, 1e-3f);
    CHECK_NEAR(engine.get<Transform>(ground).position, glm::vec3(0.0f), 1e-6f);
    CHECK_EQ(editorOf(engine).selectedEntity, ground);
    CHECK(!engine.get<Terrain>(ground).data->busy);
    engine.editing().undo();
  });
  steps.step(2, [&engine]() {
    CHECK_NEAR(*engine.terrainHeight(0.0f, 0.0f), 0.0f, 1e-3f);
    engine.editing().redo();
  });
  steps.step(2, [&engine, ground, raised]() {
    CHECK_NEAR(*engine.terrainHeight(0.0f, 0.0f), *raised, 1e-3f);
    auto &editor = editorOf(engine);
    editor.selectOnly(ground);
    editor.terrainTool().tool = terrainBrush::Tool::None;
  });
  // Off: a drag is the gizmo's or the selection's, and leaves the ground alone
  stroke(engine, steps, glm::vec3(-3, 0, 0), glm::vec3(-3, 0, 0.01f));
  steps.step(2, [&engine, raised]() { CHECK_NEAR(*engine.terrainHeight(0.0f, 0.0f), *raised, 1e-3f); });
}

// The Far Model section shows, baked or not
// A Far Model made from the Create menu goes into the group of the selection: into a selected entity with children,
// beside a selected one without; with nothing selected, or a group the running game made, nowhere
TEST_CASE(docked_editor_far_model_goes_into_the_selected_group) {
  engine.getEntityManager().setCreatingRuntime(false); // scene entities, as the editor makes them
  const Entity village = engine.entities().create("Village").withTransform(glm::vec3(0.0f)).build();
  const Entity house =
      engine.entities().create("House").withModel("models/box/box.obj", glm::vec3(0.0f)).withParent(village).build();
  const Entity tower = engine.entities().create("Tower").withModel("models/box/box.obj", glm::vec3(9, 0, 0)).build();
  engine.getEntityManager().setCreatingRuntime(true);
  const Entity camp = engine.entities().create("Camp").withTransform(glm::vec3(20, 0, 0)).build();
  engine.entities().create("Tent").withModel("models/box/box.obj", glm::vec3(20, 0, 0)).withParent(camp).build();
  showEditor(engine, true);
  steps.step(2, [&engine, village, house, tower, camp]() {
    EditorUISystem &editor = editorOf(engine);
    SystemManager &systems = engine.getSystemManager();
    editor.selectOnly(village);
    CHECK_EQ(editor.farModelGroupForSelection(engine, systems), village);
    editor.selectOnly(house);
    CHECK_EQ(editor.farModelGroupForSelection(engine, systems), village);
    editor.selectOnly(tower);
    CHECK_EQ(editor.farModelGroupForSelection(engine, systems), Entity(-1));
    editor.selectOnly(camp);
    CHECK_EQ(editor.farModelGroupForSelection(engine, systems), Entity(-1));
    editor.selectOnly(-1);
    CHECK_EQ(editor.farModelGroupForSelection(engine, systems), Entity(-1));
  });
}

TEST_CASE(docked_editor_far_model_section_shows) {
  const GameEntity box = engine.create("Box", Desc("box").at(0, 0, 0));
  engine.get<Model>(box.id()).staticMode = StaticMode::Yes;
  const Entity far = engine.entities().create("Far").withTransform(glm::vec3(0.0f)).withComponent<FarModel>().build();
  engine.get<FarModel>(far).bakedPath = testing::tempDir("far_panel") + "/far_1_0000.glb";
  showEditor(engine, true);
  steps.step(3, [&engine, far]() { editorOf(engine).selectOnly(far); });
  steps.step(3, [&engine, far]() { CHECK(engine.editing().startFarModelBake(far)); });
  steps.until([&engine]() { return !engine.editing().isBakingFarModel(); }, "the bake", 600,
              [&engine, far]() { CHECK(engine.has<Model>(far)); });
  steps.step(3, [&engine, far]() { CHECK(!engine.editing().isFarModelStale(far)); });
}

// The knight's root dragged by the gizmo (Alt held, as while the game plays) while the game runs, Solid on then off.
// Solid tests the triangles of everything moved against those it reaches: all of the character's against all of the
// floor's froze the editor for seconds a frame (2.4 s in a Debug build); only the parts that can touch are tested now
TEST_CASE(docked_editor_gizmo_on_the_playing_knight_stays_quick_input) {
  engine.loadGameLayer("../assets/games/knight/game.json");
  engine.loadScene("../assets/games/knight/scenes/character.json");
  steps.until([&engine]() { return !engine.isLoadingScene() && engine.find("Knight Model").valid(); }, "the scene",
              300);
  steps.step(2, [&engine]() {
    showEditor(engine, true);
    engine.editing().play();
  });
  struct State {
    std::chrono::steady_clock::time_point last{};
    std::vector<double> solidMs, plainMs; // the frames of the drags, Solid on and off
    bool solid = true;
    std::mt19937 rng{7};
    glm::vec2 cursor{0.0f};
    glm::vec3 start{0.0f};
    float farthest = 0.0f;
  };
  auto state = std::make_shared<State>();
  // Each frame of a drag: how long since the last, and how far the knight has been moved
  const auto tick = [&engine, state]() {
    const auto now = std::chrono::steady_clock::now();
    if (state->last.time_since_epoch().count() != 0)
      (state->solid ? state->solidMs : state->plainMs)
          .push_back(std::chrono::duration<double, std::milli>(now - state->last).count());
    state->last = now;
    state->farthest = std::max(state->farthest, glm::distance(engine.find("Knight").position(), state->start));
  };
  steps.step(10, [&engine, state]() {
    CHECK(engine.editing().isTesting());
    state->start = engine.find("Knight").position();
    // Selected once: an Alt press that misses the gizmo picks what is under it (the floor, a wall), as by hand
    editorOf(engine).selectOnly(engine.find("Knight").id());
  });
  for (int round = 0; round < 2; ++round) {
    steps.step(1, [&engine, state, round]() {
      editorOf(engine).setGizmoSolid(round == 0);
      state->solid = round == 0;
      state->last = {}; // not the frame across the switch
    });
    for (int drag = 0; drag < 12; ++drag) {
      // Onto the gizmo's center (the root, wherever it is now), press, wander, let go
      steps.step(2, [&engine, state, tick]() {
        tick();
        state->cursor = screenOf(engine, engine.find("Knight").position());
        mouseEvent(state->cursor, SDL_EVENT_MOUSE_MOTION);
        altKey(true);
      });
      steps.step(2, [state, tick]() {
        tick();
        mouseEvent(state->cursor, SDL_EVENT_MOUSE_BUTTON_DOWN);
      });
      for (int move = 0; move < 20; ++move)
        steps.step(1, [&engine, state, tick]() {
          tick();
          std::uniform_real_distribution<float> step(-25.0f, 25.0f);
          const glm::vec4 rect = editorOf(engine).gameViewRect();
          state->cursor =
              glm::clamp(state->cursor + glm::vec2(step(state->rng), step(state->rng)),
                         glm::vec2(rect.x + 5, rect.y + 5), glm::vec2(rect.x + rect.z - 5, rect.y + rect.w - 5));
          mouseEvent(state->cursor, SDL_EVENT_MOUSE_MOTION);
        });
      steps.step(1, [state, tick]() {
        tick();
        mouseEvent(state->cursor, SDL_EVENT_MOUSE_BUTTON_UP);
        altKey(false);
      });
    }
  }
  steps.step(1, [state]() {
    CHECK(state->farthest > 1.0f); // the gizmo had it
    // No Solid frame anywhere near the seconds they took, measured against the same drags without Solid (a slow
    // software renderer slows both)
    std::vector<double> plain = state->plainMs;
    CHECK(!plain.empty() && !state->solidMs.empty());
    if (plain.empty() || state->solidMs.empty())
      return;
    std::nth_element(plain.begin(), plain.begin() + plain.size() / 2, plain.end());
    const double median = plain[plain.size() / 2];
    const double worst = *std::max_element(state->solidMs.begin(), state->solidMs.end());
    CHECK(worst < std::max(1000.0, 20.0 * median));
  });
}

// Going to another tab of the Terrain window puts the brush down, and the tab asked for is the one shown
TEST_CASE(docked_editor_terrain_window_tabs) {
  engine.editing().createTerrain("Ground", glm::vec3(0.0f), 64.0f, 40.0f, 129);
  showEditor(engine, true);
  auto &editor = editorOf(engine);
  steps.step(3, [&editor]() { // as from the menu, with the panels already there
    editor.showTerrainWindow(EditorUISystem::TerrainTab::Scatter);
    editor.scatter().painting = true;
  });
  steps.step(5, [&editor]() {
    CHECK(editor.terrainTab() == EditorUISystem::TerrainTab::Scatter);
    CHECK(editor.scatter().painting); // asking for the tab keeps its brush
    const ImGuiWindow *window = ImGui::FindWindowByName("Terrain");
    CHECK(window && window->DockTabIsVisible);
    editor.showTerrainWindow(EditorUISystem::TerrainTab::Paint);
  });
  steps.step(3, [&editor]() {
    CHECK(editor.terrainTab() == EditorUISystem::TerrainTab::Paint);
    CHECK(!editor.scatter().painting);
  });
}

// The Environment panel has the whole fog, its mode too
TEST_CASE(docked_editor_environment_panel_picks_the_mode_of_the_fog_input) {
  auto at = std::make_shared<glm::vec2>(0.0f);
  const std::string level = testing::tempDir("environment_panel") + "/level.json";
  std::ofstream(level) << R"({"format":"keep-scene","version":3,"entities":[
    {"name":"Sky","components":{"Transform":{},"Skybox":{"fog":{"enabled":true}}}},
    {"name":"Eye","components":{"Transform":{"position":[0,0,5]},"Camera":{"active":true}}}]})";
  steps.step(0, [&engine, level] { engine.loadScene(level); });
  steps.until([&engine] { return !engine.isLoadingScene() && engine.find("Sky").id() != -1; }, "the level to load",
              300);
  steps.step(0, [&engine] {
    engine.setWindowSize(1500, 1100);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  });
  // Pressed by its id the row only closes, but ImGui then knows where it is, to click it
  steps.step(6, [&engine, level] {
    const int scene = engine.getEntityManager().findSceneByKey(SceneSerializer::sceneKey(level));
    testing::widgets::press("/Hierarchy", {"Scene: level###scene" + std::to_string(scene), "Environment##sceneEnv"});
  });
  steps.step(4, [at] {
    ImGuiWindow *list = testing::widgets::window("/Hierarchy");
    const ImRect row = ImGui::WindowRectRelToAbs(list, list->NavRectRel[0]);
    *at = {row.Min.x + 60.0f, row.GetCenter().y};
    mouseEvent(*at, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(2, [at] { mouseEvent(*at, SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(2, [at] { mouseEvent(*at, SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [] {});
  steps.step(1, [] { testing::widgets::press("Properties", {std::string("fog"), std::string("Mode")}); });
  steps.step(4, [] { testing::widgets::press("##Combo_", {1, std::string("Exponential")}); });
  steps.step(4, [] {});
  steps.step(0, [&engine] {
    CHECK(engine.graphics().fog().mode == FogMode::Exponential);
    engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, false);
  });
}

// A light with no model: its marker selects it and moves it, as a model's body does (Align to surface: see
// docked_editor_lamp_drag_aligns_to_surfaces_input)
TEST_CASE(docked_editor_marker_selects_and_moves_a_light_input) {
  pillarScene(engine, false);
  GameEntity lamp = engine.create("Lamp", Desc().at(-2, 2, 1));
  const Entity id = lamp.id();
  engine.getComponentManager().addInPlace<Light>(id, Light::point());
  dragFrom(engine, steps, glm::vec3(-2, 2, 1), glm::vec3(-3, 3, 1));
  steps.step(3, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    const glm::vec3 now = engine.get<Transform>(id).position;
    CHECK(glm::distance(screenOf(engine, now), screenOf(engine, glm::vec3(-3, 3, 1))) < 4.0f);
    // On the plane that faces the camera, which looks from (0, 7, 7) at (0, 0, -1)
    CHECK_NEAR(glm::dot(now - glm::vec3(-2, 2, 1), glm::normalize(glm::vec3(0, 7, 8))), 0.0f, 0.05f);
    engine.editing().undo();
  });
  steps.step(3, [&engine]() {
    CHECK_NEAR(engine.find("Lamp").position(), glm::vec3(-2, 2, 1), 1e-3f);
    editorOf(engine).setSelection({});
    editorOf(engine).m_showMarkers = false;
  });
  clickAt(steps, [&engine]() { return screenOf(engine, glm::vec3(-2, 2, 1)); });
  steps.step(2, [&engine]() {
    CHECK(editorOf(engine).selectedEntity != engine.find("Lamp").id()); // hidden, there is nothing to click
    editorOf(engine).m_showMarkers = true;
  });
}

// What is behind a model is not what a click there means
TEST_CASE(docked_editor_marker_behind_a_wall_is_not_clicked_input) {
  pillarScene(engine);
  GameEntity lamp = engine.create("Lamp", Desc().at(-2, 1, -6)); // the wall is at z = -3
  engine.getComponentManager().addInPlace<Light>(lamp.id(), Light::point());
  clickAt(steps, [&engine]() { return screenOf(engine, glm::vec3(-2, 1, -6)); });
  steps.step(2, [&engine]() {
    CHECK(editorOf(engine).selectedEntity != -1);
    CHECK(editorOf(engine).selectedEntity != engine.find("Lamp").id());
  });
}

// But the sun is wherever it was left, in the floor as often as not: nothing hides it
TEST_CASE(docked_editor_marker_of_the_sun_is_never_hidden_input) {
  pillarScene(engine);
  GameEntity sun = engine.create("Sun", Desc().at(-2, -0.5f, 1)); // inside the floor
  engine.getComponentManager().addInPlace<Light>(sun.id(), Light::directional(glm::vec3(0, -1, 0)));
  clickAt(steps, [&engine]() { return screenOf(engine, glm::vec3(-2, -0.5f, 1)); });
  steps.step(2, [&engine]() {
    CHECK_EQ(editorOf(engine).selectedEntity, engine.find("Sun").id());
    CHECK_NEAR(engine.find("Sun").position(), glm::vec3(-2, -0.5f, 1), 1e-5f);
  });
}

// A light kept off the model it is on: its marker moves the light alone, by its handles
TEST_CASE(docked_editor_marker_moves_a_light_off_its_model_input) {
  const Entity id = pillarScene(engine).pillar.id();
  Light lamp = Light::point();
  lamp.position = glm::vec3(-2, 1, 0); // (-2, 2.5, 1) in the world
  engine.getComponentManager().addInPlace<Light>(id, lamp);
  dragFrom(engine, steps, glm::vec3(-2, 2.5f, 1), glm::vec3(-3, 3, 1));
  steps.step(3, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK(editorOf(engine).offsetHandle(engine) == OffsetHandle::LightOffset);
    CHECK_NEAR(engine.get<Transform>(id).position, glm::vec3(0, 1.5f, 1), 1e-4f);
    const glm::vec3 now = lightWorldPosition(engine.get<Light>(id), engine.tryGet<Transform>(id));
    CHECK(glm::distance(screenOf(engine, now), screenOf(engine, glm::vec3(-3, 3, 1))) < 4.0f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() { CHECK_NEAR(engine.get<Light>(id).position, glm::vec3(-2, 1, 0), 1e-3f); });
}

// A camera is placed by its own component, which has no gizmo: its marker moves that
TEST_CASE(docked_editor_marker_moves_a_camera_input) {
  pillarScene(engine);
  GameEntity shot = engine.create("Shot", Desc());
  const Entity id = shot.id();
  engine.getComponentManager().addInPlace<Camera>(id);
  engine.get<Camera>(id).lookAt(glm::vec3(-2, 2, 1), glm::vec3(0, 1, -2));
  dragFrom(engine, steps, glm::vec3(-2, 2, 1), glm::vec3(-3, 3, 1));
  steps.step(3, [&engine, id]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    const glm::vec3 now = engine.get<Camera>(id).position;
    CHECK(glm::distance(screenOf(engine, now), screenOf(engine, glm::vec3(-3, 3, 1))) < 4.0f);
    engine.editing().undo();
  });
  steps.step(2, [&engine, id]() { CHECK_NEAR(engine.get<Camera>(id).position, glm::vec3(-2, 2, 1), 1e-3f); });
}

// What was being dragged goes away with the button still down: the other markers answer to the next click
TEST_CASE(docked_editor_marker_dragged_and_deleted_input) {
  pillarScene(engine, false);
  for (const auto &[name, x] : {std::pair{"Shot", -2.0f}, std::pair{"Shot 2", 2.0f}}) {
    GameEntity shot = engine.create(name, Desc());
    engine.getComponentManager().addInPlace<Camera>(shot.id());
    engine.get<Camera>(shot.id()).lookAt(glm::vec3(x, 2, 1), glm::vec3(0, 1, -2));
  }
  const glm::vec3 first(-2, 2, 1), second(2, 2, 1);
  steps.step(6, [&engine, first]() { mouseEvent(screenOf(engine, first), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [&engine, first]() { mouseEvent(screenOf(engine, first), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  steps.step(3,
             [&engine, first]() { mouseEvent(screenOf(engine, first + glm::vec3(-1, 1, 0)), SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [&engine]() {
    CHECK_EQ(editorOf(engine).selectedEntity, engine.find("Shot").id());
    engine.find("Shot").destroy();
  });
  steps.step(3, [&engine, first]() { mouseEvent(screenOf(engine, first), SDL_EVENT_MOUSE_BUTTON_UP); });
  clickAt(steps, [&engine, second]() { return screenOf(engine, second); });
  steps.step(2, [&engine]() { CHECK_EQ(editorOf(engine).selectedEntity, engine.find("Shot 2").id()); });
}

// A box takes the markers too, and a camera in it is not the one whose gizmo moves them all
TEST_CASE(docked_editor_box_takes_markers_input) {
  const Entity pillar = pillarScene(engine, false).pillar.id();
  engine.find("Floor").destroy(); // for the box to start over nothing
  engine.find("Wall").destroy();
  GameEntity lamp = engine.create("Lamp", Desc().at(-2, 2, 1)), shot = engine.create("Shot", Desc());
  engine.getComponentManager().addInPlace<Light>(lamp.id(), Light::point());
  engine.getComponentManager().addInPlace<Camera>(shot.id());
  engine.get<Camera>(shot.id()).lookAt(glm::vec3(2, 2, 1), glm::vec3(0, 1, -2));
  steps.step(2, [&engine]() { editorOf(engine).setSelection({}); });
  const auto at = [&engine](float x, float y) {
    const glm::vec4 rect = editorOf(engine).gameViewRect();
    return glm::vec2(rect.x + rect.z * x, rect.y + rect.w * y);
  };
  const glm::vec2 from(0.04f, 0.94f), to(0.96f, 0.30f);
  steps.step(4, [at, from]() { mouseEvent(at(from.x, from.y), SDL_EVENT_MOUSE_MOTION); });
  steps.step(2, [at, from]() { mouseEvent(at(from.x, from.y), SDL_EVENT_MOUSE_BUTTON_DOWN); });
  for (const float part : {0.5f, 1.0f})
    steps.step(3, [at, from, to, part]() {
      const glm::vec2 now = glm::mix(from, to, part);
      mouseEvent(at(now.x, now.y), SDL_EVENT_MOUSE_MOTION);
    });
  steps.step(4, [at, to]() { mouseEvent(at(to.x, to.y), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [&engine, pillar]() {
    EditorUISystem &editor = editorOf(engine);
    CHECK_EQ(editor.selection().size(), size_t(3));
    CHECK(editor.isSelected(pillar));
    CHECK(editor.isSelected(engine.find("Lamp").id()));
    CHECK(editor.isSelected(engine.find("Shot").id()));
    CHECK(editor.selectedEntity != engine.find("Shot").id());
  });
}

// A bone's capsule is dragged by its body, in one go with picking it, and one undo puts it back
TEST_CASE(docked_editor_hurtbox_is_dragged_by_its_body_input) {
  const Entity id = knightScene(engine, steps);
  auto before = std::make_shared<RagdollSystem::HurtCapsule>();
  auto from = std::make_shared<glm::vec2>();
  steps.step(6, [&engine, id, before, from]() {
    *before = hurtboxOf(engine, id, "head");
    *from = screenOf(engine, (before->a + before->b) * 0.5f);
    mouseEvent(*from, SDL_EVENT_MOUSE_MOTION);
  });
  steps.step(2, [from]() { mouseEvent(*from, SDL_EVENT_MOUSE_BUTTON_DOWN); });
  for (const float part : {0.5f, 1.0f})
    steps.step(3, [from, part]() { mouseEvent(*from + glm::vec2(-14, 0) * part, SDL_EVENT_MOUSE_MOTION); });
  steps.step(3, [from]() { mouseEvent(*from + glm::vec2(-14, 0), SDL_EVENT_MOUSE_BUTTON_UP); });
  steps.step(3, [&engine, id, before]() {
    CHECK_EQ(editorOf(engine).selectedEntity, id);
    CHECK_EQ(editorOf(engine).hurtboxBone(), std::string("head"));
    const RagdollSystem::HurtCapsule after = hurtboxOf(engine, id, "head");
    CHECK(after.a.x < before->a.x - 0.5f);
    CHECK_NEAR(after.b - after.a, before->b - before->a, 2e-2f); // whole
    CHECK_NEAR(after.radius, before->radius, 2e-2f);
    CHECK_NEAR(engine.find("Knight").position().x, 3.0f, 1e-3f);
    engine.editing().undo();
  });
  steps.step(3, [&engine]() { CHECK(engine.get<Hurtboxes>(engine.find("Knight").id()).bones.empty()); });
}

// The angles of a spot light: pushed past the other, a cone takes it along
TEST_CASE(light_sliders_set_the_range_and_the_angles) {
  const Entity id = pillarScene(engine).pillar.id();
  engine.getComponentManager().addInPlace<Light>(id, Light::point());
  Light &light = engine.get<Light>(id);
  light.type = LightType::Spot;
  light.range = 5.0f;
  light.cutOff = std::cos(glm::radians(20.0f));
  light.outerCutOff = std::cos(glm::radians(30.0f));
  steps.step(2, [&engine, id]() {
    EditorUISystem &editor = editorOf(engine);
    ComponentManager &components = engine.getComponentManager();
    Light &light = engine.get<Light>(id);
    editor.setSelection({id});
    const std::vector<ComponentHandles::Slider> sliders = editor.lightSliders(components);
    CHECK_EQ(sliders.size(), size_t(3));
    if (sliders.size() != 3)
      return;
    CHECK_NEAR(sliders[0].value, 5.0f, 1e-5f);
    const float ahead = sliders[1].value / std::tan(glm::radians(30.0f)); // how far along the light the angles are read
    const auto angle = [](float cosine) { return glm::degrees(std::acos(cosine)); };
    const auto rim = [ahead](float degrees) { return ahead * std::tan(glm::radians(degrees)); };
    CHECK_NEAR(sliders[2].value, rim(20.0f), 1e-3f);
    editor.setLightSlider(components, {1, sliders[1].value}); // to where it is: the same angle
    CHECK_NEAR(angle(light.outerCutOff), 30.0f, 0.05f);
    editor.setLightSlider(components, {2, rim(40.0f)});
    CHECK_NEAR(angle(light.cutOff), 40.0f, 0.05f);
    CHECK_NEAR(angle(light.outerCutOff), 40.0f, 0.05f);
    editor.setLightSlider(components, {1, rim(10.0f)});
    CHECK_NEAR(angle(light.cutOff), 10.0f, 0.05f);
    CHECK_NEAR(angle(light.outerCutOff), 10.0f, 0.05f);
    editor.setLightSlider(components, {0, 7.0f});
    CHECK_NEAR(light.range, 7.0f, 1e-5f);
    light.type = LightType::Point;
    CHECK_EQ(editor.lightSliders(components).size(), size_t(1));
    light.type = LightType::Directional;
    CHECK(editor.lightSliders(components).empty());
  });
}

TEST_CASE(docked_editor_markers_option_is_kept_with_the_settings) {
  pillarScene(engine);
  steps.step(3, [&engine]() {
    editorOf(engine).m_showMarkers = false;
    const std::string saved = ImGui::SaveIniSettingsToMemory();
    editorOf(engine).m_showMarkers = true;
    ImGui::LoadIniSettingsFromMemory(saved.c_str(), saved.size());
    CHECK(!editorOf(engine).m_showMarkers);
    editorOf(engine).m_showMarkers = true;
  });
}
