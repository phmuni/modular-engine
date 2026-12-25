// Menus used with a gamepad (src/engine/menuNavigation.h) and with the arrows: what has the focus, pressing it, going
// back, sliders, scrolling, Start and the pause menu, and that none of it reaches the game.

#include "engine/engine.h"
#include "engine/menu.h"
#include "engine/pauseMenu.h"
#include "engine/playerSettings.h"
#include "systems/app/inputSystem.h"
#include "testing.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace testing::ui;

namespace {
const char *kMenu = "../tests/fixtures/ui/menu_gamepad.rml";

// The id of what has the focus, with a * while it is lit (:focus-visible); empty for the document or nothing (which is
// the context's own root, outside any document)
std::string focus(Engine &engine) {
  Rml::Element *found = engine.uiContext()->GetFocusElement();
  if (!found || !found->GetOwnerDocument() || found == found->GetOwnerDocument() || !found->IsVisible(true))
    return "";
  return found->GetId() + (found->IsPseudoClassSet("focus-visible") ? "*" : "");
}

void tap(Engine &engine, const char *button) {
  CHECK(engine.input().simulateGamepad(button, 1.0f));
  CHECK(engine.input().simulateGamepad(button, 0.0f));
}

// Presses a button or a key in the next frame, then checks what has the focus once the document was updated
void tapThen(testing::Steps &steps, Engine *game, const char *button, const std::string &expected) {
  steps.step(1, [game, button] { tap(*game, button); });
  steps.step(4, [game, expected] { CHECK_EQ(focus(*game), expected); });
}
} // namespace

TEST_CASE(menu_gamepad_moves_presses_and_goes_back) {
  Engine *game = &engine;
  auto actions = std::make_shared<std::string>();
  engine.ui().onMenuAction([actions](const std::string &, const std::string &name) { *actions += name + ";"; });
  engine.input().bindAction("jump", {InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)});
  Menu *menu = &engine.ui().menu(kMenu);
  steps.step(3, [game] {
    CHECK_EQ(focus(*game), std::string("")); // nobody touched a gamepad
    game->input().simulateGamepad("leftshoulder", 1.0f);
    game->input().simulateGamepad("leftshoulder", 0.0f);
  });
  steps.step(3, [game] {
    CHECK_EQ(focus(*game), std::string("pad_first*"));
    CHECK(game->input().device() == InputDevice::Gamepad);
    CHECK(!SDL_CursorVisible());
  });
  tapThen(steps, game, "south", "pad_first*");
  steps.step(0, [game, actions] {
    CHECK_EQ(*actions, std::string("first;"));
    CHECK(!game->input().isActionDown("jump"));
  });
  tapThen(steps, game, "dpdown", "pad_slider*"); // over the disabled one
  tapThen(steps, game, "dpdown", "pad_second*");
  tapThen(steps, game, "south", "pad_auto*");  // the other screen, on its autofocus
  tapThen(steps, game, "east", "pad_second*"); // back where it was
  tapThen(steps, game, "dpdown", "pad_over*");
  steps.step(1, [game] { tap(*game, "south"); }); // another menu over it
  steps.step(4, [game] {
    CHECK_EQ(game->getSystemManager().getSystem<MenuSystem>().topName(), std::string("menu_options"));
    tap(*game, "east");
  });
  steps.step(4, [game, menu] {
    CHECK(menu->isOpen());
    CHECK_EQ(focus(*game), std::string("pad_over*"));
    game->input().simulateMouseMove(5.0f, 400.0f);
  });
  // simulateMouseMove has no movement of its own: the device changes with a click
  steps.step(1, [game] {
    game->input().simulateMouseButton(MouseButton::Left, true);
    game->input().simulateMouseButton(MouseButton::Left, false);
  });
  steps.step(3, [game] {
    CHECK(game->input().device() == InputDevice::Mouse);
    CHECK_EQ(focus(*game), std::string("")); // nothing stays lit
    CHECK(SDL_CursorVisible());
    tap(*game, "east"); // the first screen: out of the menu
  });
  steps.step(3, [game, menu] {
    CHECK(!menu->isOpen());
    CHECK(!game->input().isActionDown("jump"));
    game->input().simulateGamepad("south", 1.0f);
  });
  steps.step(2, [game] { CHECK(game->input().isActionDown("jump")); }); // the gamepad is the game's again
}

// Held, a direction moves once, waits, and goes on; one held since before the menu opened is not for it
TEST_CASE(menu_gamepad_stick_repeats) {
  Engine *game = &engine;
  engine.input().simulateGamepad("lefty", 1.0f);
  auto menu = std::make_shared<Menu *>(nullptr);
  steps.step(3, [game, menu] { *menu = &game->ui().menu(kMenu); });
  steps.seconds(1.0f, [game] {
    CHECK_EQ(focus(*game), std::string("pad_first*")); // did not run down the menu
    game->input().simulateGamepad("lefty", 0.0f);
  });
  steps.step(3, [game] { game->input().simulateGamepad("lefty", 1.0f); });
  steps.step(6, [game] { CHECK_EQ(focus(*game), std::string("pad_slider*")); });
  steps.seconds(1.0f, [game] {
    CHECK_EQ(focus(*game), std::string("pad_read*")); // the last one, where it stays
    game->input().simulateGamepad("lefty", 0.4f);     // not far enough to count
  });
  steps.step(3, [game] { game->input().simulateGamepad("lefty", 0.0f); });
}

// A slider moves by a twentieth of its range, not by its step of a hundredth
TEST_CASE(menu_gamepad_slider_and_settings) {
  Engine *game = &engine;
  engine.settings().set("masterVolume", 0.5);
  engine.ui().menu(kMenu);
  steps.step(2, [game] { tap(*game, "dpdown"); });
  steps.step(4, [game] { tap(*game, "dpdown"); });
  steps.step(4, [game] {
    CHECK_EQ(focus(*game), std::string("pad_slider*"));
    tap(*game, "dpright");
  });
  steps.step(4, [game] {
    CHECK_NEAR(std::get<double>(game->settings().get("masterVolume")), 0.55, 0.001);
    tap(*game, "dpleft");
  });
  steps.step(4, [game] { tap(*game, "dpleft"); });
  steps.step(4, [game] {
    CHECK_NEAR(std::get<double>(game->settings().get("masterVolume")), 0.45, 0.001);
    CHECK_EQ(focus(*game), std::string("pad_slider*"));
  });
}

// The list follows the focus, and the right stick moves a text with nothing to focus
TEST_CASE(menu_gamepad_scrolls) {
  Engine *game = &engine;
  Menu *menu = &engine.ui().menu(kMenu);
  menu->show("second");
  steps.step(2, [game] { tap(*game, "leftshoulder"); });
  steps.step(4, [game] {
    CHECK_EQ(focus(*game), std::string("pad_auto*"));
    element(*game, "pad_item1")->Focus(true);
  });
  for (int i = 0; i < 4; ++i)
    steps.step(4, [game] { tap(*game, "dpdown"); });
  steps.step(4, [game] {
    CHECK_EQ(focus(*game), std::string("pad_item5*"));
    CHECK(element(*game, "list")->GetScrollTop() > 0.0f);
  });
  tapThen(steps, game, "dpdown", "pad_item6*");
  tapThen(steps, game, "dpdown", "pad_auto*"); // out of the list, and into it again
  tapThen(steps, game, "dpup", "pad_item6*");
  steps.step(0, [menu] { menu->show("text"); });
  steps.step(4, [game] {
    CHECK_EQ(element(*game, "text")->GetScrollTop(), 0.0f);
    game->input().simulateGamepad("righty", 1.0f);
  });
  steps.step(12, [game] {
    CHECK(element(*game, "text")->GetScrollTop() > 20.0f);
    game->input().simulateGamepad("righty", 0.0f);
  });
}

// Start opens and closes the pause menu, unless the game reads that button
TEST_CASE(menu_gamepad_start_is_the_pause_menu) {
  Engine *game = &engine;
  steps.step(1, [game] { tap(*game, "start"); });
  steps.step(3, [game] {
    CHECK(!game->ui().pauseMenu().isOpen()); // not enabled
    game->ui().pauseMenu(true);
    tap(*game, "start");
  });
  steps.step(4, [game] {
    CHECK(game->ui().pauseMenu().isOpen());
    CHECK(!focus(*game).empty());
    game->ui().pauseMenu().show("options");
  });
  steps.step(3, [game] { tap(*game, "start"); }); // from any of its screens
  steps.step(3, [game] {
    CHECK(!game->ui().pauseMenu().isOpen());
    CHECK(!game->isToggled(Toggle::Paused));
    game->input().bindAction("map", {InputBinding::gamepad(SDL_GAMEPAD_BUTTON_START)});
    tap(*game, "start");
  });
  steps.step(3, [game] {
    CHECK(!game->ui().pauseMenu().isOpen());
    game->ui().pauseMenu().open(); // by the game's own hand, Start still closes it
  });
  steps.step(3, [game] { tap(*game, "start"); });
  steps.step(3, [game] {
    CHECK(!game->ui().pauseMenu().isOpen());
    game->input().bindAction("map", {});
    PauseMenuOptions options;
    options.escape = false;
    game->ui().pauseMenu(options);
    tap(*game, "start");
  });
  steps.step(3, [game] {
    CHECK(!game->ui().pauseMenu().isOpen()); // no Escape, no Start
    game->ui().pauseMenu().open();
  });
  steps.step(3, [game] { tap(*game, "start"); });
  steps.step(3, [game] { CHECK(game->ui().pauseMenu().isOpen()); });
}

// The keyboard moves the same focus, from nothing in focus too, and Enter presses
TEST_CASE(menu_arrows_and_enter) {
  Engine *game = &engine;
  auto actions = std::make_shared<std::string>();
  engine.ui().onMenuAction([actions](const std::string &, const std::string &name) { *actions += name + ";"; });
  engine.ui().menu(kMenu);
  const auto key = [&steps, game](const char *name, const char *expected) {
    steps.step(3, [game, name] {
      CHECK(game->input().simulateKey(name, true));
      CHECK(game->input().simulateKey(name, false));
    });
    steps.step(3, [game, expected] { CHECK_EQ(focus(*game), std::string(expected)); });
  };
  key("Down", "pad_first*");
  key("Return", "pad_first*");
  key("Down", "pad_slider*");
  key("Up", "pad_first*");
  steps.step(0, [actions] { CHECK_EQ(*actions, std::string("first;")); });
}

// A menu that leaves the input to the game leaves it the gamepad
TEST_CASE(menu_gamepad_not_for_a_menu_that_lets_the_game_play) {
  Engine *game = &engine;
  engine.input().bindAction("jump", {InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)});
  MenuOptions options;
  options.blockInput = false;
  options.pause = false;
  Menu *menu = &engine.ui().menu(kMenu, options);
  steps.step(3, [game] { game->input().simulateGamepad("south", 1.0f); });
  steps.step(2, [game] {
    CHECK(game->input().isActionDown("jump"));
    CHECK_EQ(focus(*game), std::string(""));
    tap(*game, "east");
    game->input().simulateKey("Down", true);
  });
  steps.step(3, [game, menu] {
    CHECK(menu->isOpen());
    CHECK(game->input().isKeyDown("Down"));
    CHECK_EQ(focus(*game), std::string(""));
    game->input().simulateKey("Down", false);
  });
}

// Unplugged with a direction held: nothing goes on moving
TEST_CASE(menu_gamepad_removed_while_held) {
  Engine *game = &engine;
  engine.ui().menu(kMenu);
  steps.step(3, [game] { tap(*game, "leftshoulder"); });
  steps.step(3, [game] { game->input().simulateGamepad("dpdown", 1.0f); });
  steps.step(4, [game] {
    CHECK_EQ(focus(*game), std::string("pad_slider*"));
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_REMOVED; // the simulated one is number 0
    SDL_PushEvent(&event);
  });
  steps.seconds(1.0f, [game] {
    CHECK_EQ(game->input().gamepadCount(), 0);
    CHECK_EQ(focus(*game), std::string("pad_slider*"));
  });
}

// A slider that stands up moves with up and down, and left and right leave it
TEST_CASE(menu_gamepad_vertical_slider) {
  Engine *game = &engine;
  engine.settings().set("masterVolume", 0.5);
  Menu *menu = &engine.ui().menu(kMenu);
  menu->show("vertical");
  steps.step(3, [game] { tap(*game, "leftshoulder"); });
  steps.step(3, [game] {
    CHECK_EQ(focus(*game), std::string("pad_vertical*"));
    tap(*game, "dpdown");
  });
  steps.step(4, [game] {
    CHECK_NEAR(std::get<double>(game->settings().get("masterVolume")), 0.55, 0.001);
    tap(*game, "dpright");
  });
  steps.step(4, [game] {
    CHECK_NEAR(std::get<double>(game->settings().get("masterVolume")), 0.55, 0.001);
    CHECK_EQ(focus(*game), std::string("pad_beside*"));
  });
}

// What a bindings file calls an input is what the input calls itself
TEST_CASE(input_binding_names_round_trip) {
  for (const char *name :
       {"Space", "Left Shift", "A/D", "mouse:left", "mouse:middle", "mouse:right", "gamepad:south", "gamepad:start",
        "gamepad:dpup", "gamepad:leftx", "gamepad:-lefty", "gamepad:righttrigger"}) {
    const auto binding = InputBinding::parse(name);
    CHECK(binding.has_value());
    if (binding)
      CHECK_EQ(binding->name(), std::string(name));
  }
  for (const char *name : {"", "Nonsense", "mouse:fourth", "gamepad:", "gamepad:nothing", "A/Nonsense"})
    CHECK(!InputBinding::parse(name).has_value());
}

// The Options of a new project: the pad reaches every control that is enabled. From each one found, all four ways.
TEST_CASE(menu_gamepad_reaches_all_of_the_template_options) {
  Engine *game = &engine;
  Menu *menu = &engine.ui().menu("../templates/lua/assets/ui/options.rml");
  struct Walk {
    std::vector<Rml::Element *> found; // the ones after `next` are still to be tried
    size_t next = 0;
    int direction = 0;
  };
  auto walk = std::make_shared<Walk>();
  const auto look = [game, walk] {
    Rml::Element *focused = game->uiContext()->GetFocusElement();
    if (focused && focused != focused->GetOwnerDocument() &&
        std::find(walk->found.begin(), walk->found.end(), focused) == walk->found.end())
      walk->found.push_back(focused);
  };
  steps.step(3, [game] {                                      // the window's own scale was set in its first frames
    game->uiContext()->SetDensityIndependentPixelRatio(0.4f); // the whole card in the tests' small window
    tap(*game, "leftshoulder");
  });
  steps.step(3, look);
  steps.until(
      [game, walk, look] {
        look(); // where the last press led
        if (walk->next >= walk->found.size())
          return true;
        Rml::Element *from = walk->found[walk->next];
        const bool slider = from->GetTagName() == "input"; // keeps left and right for itself
        from->Focus(true);
        const char *ways[] = {"dpup", "dpdown", "dpleft", "dpright"};
        tap(*game, ways[walk->direction]);
        if (++walk->direction == (slider ? 2 : 4)) {
          walk->direction = 0;
          ++walk->next;
        }
        return false;
      },
      "every control tried", 400);
  steps.step(0, [menu, walk] {
    CHECK(menu->isOpen());
    CHECK(walk->found.size() > 12);
    if (walk->found.empty())
      return;
    Rml::ElementDocument *document = walk->found[0]->GetOwnerDocument();
    for (Rml::Element *next = document->FindNextTabElement(document, true); next;
         next = document->FindNextTabElement(next, true, false))
      if (std::find(walk->found.begin(), walk->found.end(), next) == walk->found.end())
        testing::context().fail("not reached: " + next->GetTagName() + " " +
                                next->GetAttribute<Rml::String>("data-event-click", "") +
                                next->GetAttribute<Rml::String>("data-value", ""));
  });
}
