// The player's own keys and buttons: the map of what each action and axis reads (src/systems/app/controlMap.h), the
// wait for a press (InputSystem::rebind) from the keyboard, the mouse and a gamepad, a Controls screen over them, and
// what the save data keeps.

#include "engine/engine.h"
#include "engine/menu.h"
#include "systems/app/controlMap.h"
#include "systems/scene/saveData.h"
#include "testing.h"
#include "uiHelpers.h"
#include <RmlUi/Core.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>

namespace {
const std::string kMenu = "../tests/fixtures/ui/menu_controls.rml";

std::vector<InputBinding> named(std::initializer_list<const char *> names) {
  std::vector<InputBinding> bindings;
  for (const char *name : names) {
    const auto binding = InputBinding::parse(name);
    if (!binding)
      testing::context().fail(std::string("not a binding: ") + name);
    else
      bindings.push_back(*binding);
  }
  return bindings;
}

// What a control reads now, by name: "Space gamepad:south"
std::string reads(const ControlMap &map, const std::string &name) {
  std::string text;
  for (const auto *controls : {&map.actions(), &map.axes()})
    if (const auto found = controls->find(name); found != controls->end())
      for (const InputBinding &binding : found->second.now)
        text += (text.empty() ? "" : " ") + binding.name();
  return text;
}

ControlMap sample() {
  ControlMap map;
  map.bindAction("jump", named({"Space", "gamepad:south"}));
  map.bindAction("lock", named({"mouse:middle", "Tab", "gamepad:rightstick"}));
  map.bindAction("heavy_attack", named({"F", "gamepad:righttrigger"}));
  map.bindAxis("moveX", named({"A/D", "Left/Right", "gamepad:leftx"}));
  map.bindAxis("moveY", named({"S/W", "gamepad:-lefty"}));
  map.bindAxis("lookX", named({"gamepad:rightx"}));
  return map;
}

InputControl line(const std::vector<InputControl> &list, const std::string &id) {
  for (const InputControl &control : list)
    if (control.id == id)
      return control;
  testing::context().fail("no control " + id);
  return {};
}

std::string text(Engine &engine, const std::string &id) {
  Rml::Element *element = testing::ui::element(engine, id.c_str());
  return element ? element->GetInnerRML() : "(none)";
}

void tapKey(Engine &engine, const char *key) {
  CHECK(engine.input().simulateKey(key, true));
  CHECK(engine.input().simulateKey(key, false));
}

void tapPad(Engine &engine, const char *button) {
  CHECK(engine.input().simulateGamepad(button, 1.0f));
  CHECK(engine.input().simulateGamepad(button, 0.0f));
}
} // namespace

TEST_CASE(controls_list_what_can_be_chosen_in_order) {
  (void)engine;
  ControlMap map = sample();
  map.setLabel("lock", "Lock on");
  map.setLabels("moveX", "Left", "Right");
  std::string ids;
  const auto list = map.list(SDL_GAMEPAD_TYPE_XBOXONE);
  for (const InputControl &control : list)
    ids += control.id + "=" + control.label + ";";
  CHECK_EQ(ids, std::string("moveX-=Left;moveX+=Right;moveY-=Move y -;moveY+=Move y +;jump=Jump;lock=Lock on;"
                            "heavy_attack=Heavy attack;")); // lookX has no keys: nothing to choose
  CHECK_EQ(line(list, "jump").keyboard, std::string("Space"));
  CHECK_EQ(line(list, "jump").gamepad, std::string("A"));
  CHECK_EQ(line(map.list(SDL_GAMEPAD_TYPE_PS5), "jump").gamepad, std::string("Cross"));
  CHECK_EQ(line(list, "lock").keyboard, std::string("Middle mouse button"));
  CHECK_EQ(line(list, "heavy_attack").gamepad, std::string("Right trigger"));
  CHECK_EQ(line(list, "moveX-").keyboard, std::string("A"));
  CHECK_EQ(line(list, "moveX-").gamepad, std::string("Left stick left"));
  CHECK_EQ(line(list, "moveY+").gamepad, std::string("Left stick up"));

  CHECK_EQ(map.label("moveX", false, SDL_GAMEPAD_TYPE_XBOXONE), std::string("A / D"));
  CHECK_EQ(map.label("moveX", true, SDL_GAMEPAD_TYPE_XBOXONE), std::string("Left stick"));
  CHECK_EQ(map.label("lookX", false, SDL_GAMEPAD_TYPE_XBOXONE), std::string());
  CHECK_EQ(map.label("nothing", false, SDL_GAMEPAD_TYPE_XBOXONE), std::string());
}

TEST_CASE(controls_choosing_replaces_the_one_shown_and_swaps_the_one_taken) {
  (void)engine;
  ControlMap map = sample();
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_J)));
  CHECK_EQ(reads(map, "jump"), std::string("J gamepad:south"));
  // The key of another: it gets this one's, whatever that is
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_F)));
  CHECK_EQ(reads(map, "heavy_attack"), std::string("J gamepad:righttrigger"));
  CHECK(map.choose("jump", InputBinding::mouse(MouseButton::Middle)));
  CHECK_EQ(reads(map, "lock"), std::string("F Tab gamepad:rightstick"));
  // A second key of another, not shown: taken away only
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_TAB)));
  CHECK_EQ(reads(map, "lock"), std::string("F gamepad:rightstick"));
  // The gamepad's is apart from the keyboard's
  CHECK(map.choose("jump", InputBinding::gamepad(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)));
  CHECK_EQ(reads(map, "jump"), std::string("Tab gamepad:righttrigger"));
  CHECK_EQ(reads(map, "heavy_attack"), std::string("J gamepad:south"));
  // Its own again changes nothing
  const std::string before = map.player().dump();
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_TAB)));
  CHECK_EQ(map.player().dump(), before);

  map.reset();
  for (const char *name : {"jump", "lock", "heavy_attack", "moveX", "moveY"})
    CHECK_EQ(reads(map, name), reads(sample(), name));
  CHECK(map.player().is_null());
}

TEST_CASE(controls_an_axis_has_a_key_for_each_way) {
  (void)engine;
  ControlMap map = sample();
  CHECK(map.choose("moveX-", InputBinding::keyboard(SDL_SCANCODE_Q)));
  CHECK_EQ(reads(map, "moveX"), std::string("Q/D Left/Right gamepad:leftx"));
  // The other way's own key: they swap
  CHECK(map.choose("moveX-", InputBinding::keyboard(SDL_SCANCODE_D)));
  CHECK_EQ(reads(map, "moveX"), std::string("D/Q Left/Right gamepad:leftx"));
  // One of its second pair goes to an action: the pair keeps the other key
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_LEFT)));
  CHECK_EQ(reads(map, "moveX"), std::string("D/Q none/Right gamepad:leftx"));
  // An action's mouse button cannot go to an axis: with its key taken, that way has none left, and can get one again
  CHECK(map.choose("lock", InputBinding::keyboard(SDL_SCANCODE_W)));
  CHECK_EQ(reads(map, "moveY"), std::string("S/none gamepad:-lefty"));
  CHECK_EQ(line(map.list(SDL_GAMEPAD_TYPE_XBOXONE), "moveY+").keyboard, std::string());
  CHECK_EQ(map.label("moveY", false, SDL_GAMEPAD_TYPE_XBOXONE), std::string("S"));
  CHECK(map.choose("moveY+", InputBinding::keyboard(SDL_SCANCODE_UP)));
  CHECK_EQ(reads(map, "moveY"), std::string("S/Up gamepad:-lefty"));
  // Both keys gone: the pair too, and it is made again
  CHECK(map.choose("lock", InputBinding::mouse(MouseButton::Left)));
  CHECK(map.choose("lock", InputBinding::keyboard(SDL_SCANCODE_UP)));
  CHECK(map.choose("jump", InputBinding::mouse(MouseButton::Right)));
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_S)));
  CHECK_EQ(reads(map, "moveY"), std::string("gamepad:-lefty"));
  CHECK(map.choose("moveY-", InputBinding::keyboard(SDL_SCANCODE_K)));
  CHECK_EQ(reads(map, "moveY"), std::string("K/none gamepad:-lefty"));

  CHECK(!map.choose("moveX-", InputBinding::mouse(MouseButton::Left))); // keys only
  CHECK(!map.choose("moveX-", InputBinding::gamepad(SDL_GAMEPAD_BUTTON_SOUTH)));
  CHECK(!map.choose("moveX", InputBinding::keyboard(SDL_SCANCODE_Z)));
  CHECK(!map.choose("lookX-", InputBinding::keyboard(SDL_SCANCODE_Z)));
  CHECK(!map.choose("", InputBinding::keyboard(SDL_SCANCODE_Z)));
}

// A key that an axis reads alone, and one of a pair that an action reads, are not on two either
TEST_CASE(controls_choosing_takes_a_key_from_every_kind_of_binding) {
  (void)engine;
  ControlMap map = sample();
  map.bindAxis("throttle", named({"R", "gamepad:righttrigger"}));
  map.bindAction("any", named({"Z/X"}));
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_R)));
  CHECK_EQ(reads(map, "throttle"), std::string("Space gamepad:righttrigger"));
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_X)));
  CHECK_EQ(reads(map, "any"), std::string("Z/R"));
  // Two that the game has on the same key stay together when a third takes it
  map.reset();
  map.bindAction("use", named({"E"}));
  map.bindAction("talk", named({"E"}));
  CHECK(map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_E)));
  CHECK_EQ(reads(map, "use") + reads(map, "talk"), std::string("SpaceSpace")); // still the same for the two
  CHECK(map.choose("use", InputBinding::keyboard(SDL_SCANCODE_SPACE)));        // its own again: nothing changes
  CHECK_EQ(reads(map, "use") + reads(map, "talk"), std::string("SpaceSpace"));
  CHECK_EQ(reads(map, "jump"), std::string("E gamepad:south"));
}

TEST_CASE(controls_the_choices_go_to_the_save_and_back) {
  (void)engine;
  ControlMap map = sample();
  map.choose("jump", InputBinding::keyboard(SDL_SCANCODE_SLASH));
  map.choose("moveX+", InputBinding::keyboard(SDL_SCANCODE_SLASH)); // "A//", and jump gets D
  const nlohmann::json kept = nlohmann::json::parse(map.player().dump());
  // Before the game binds anything, as when it starts; and for a control it no longer has
  ControlMap later;
  later.setPlayer(kept);
  later.bindAction("jump", named({"Space", "gamepad:south"}));
  later.bindAxis("moveX", named({"A/D", "gamepad:leftx"}));
  CHECK_EQ(reads(later, "jump"), std::string("D gamepad:south"));
  CHECK_EQ(reads(later, "moveX"), std::string("A// Left/Right gamepad:leftx"));
  CHECK_EQ(later.axes().at("moveX").now[0].positiveKey, SDL_SCANCODE_SLASH);
  CHECK_EQ(later.player().dump(), kept.dump());

  // What is no choice at all, or damaged, leaves the game's
  for (const char *broken : {"null", "3", "[]", R"({"actions": 1})", R"({"actions": {"jump": "J"}, "axes": []})",
                             R"({"actions": {"jump": ["Not a key", 7]}})"}) {
    later.setPlayer(nlohmann::json::parse(broken));
    CHECK_EQ(reads(later, "jump"), std::string("Space gamepad:south"));
  }
  later.setPlayer(nlohmann::json::parse(R"({"actions": {"jump": []}})")); // chosen away: none
  CHECK_EQ(reads(later, "jump"), std::string());
  CHECK_EQ(line(later.list(SDL_GAMEPAD_TYPE_XBOXONE), "jump").keyboard, std::string());
  CHECK(later.choose("jump", InputBinding::keyboard(SDL_SCANCODE_J)));
  CHECK_EQ(reads(later, "jump"), std::string("J"));
}

// A Controls screen: a press on a line waits for a key, which nothing else hears, and the line shows it
TEST_CASE(controls_screen_chooses_a_key_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  Menu *menu = &engine.ui().menu(kMenu);
  menu->open();
  steps.step(3, [game] {
    CHECK_EQ(text(*game, "moveX-"), std::string("Left|A|Left stick left"));
    CHECK_EQ(text(*game, "jump"), std::string("Leap|Space|A"));
    game->ui().click("#jump");
  });
  steps.step(3, [game] {
    CHECK_EQ(game->input().rebinding(), std::string("jump"));
    CHECK_EQ(text(*game, "jump"), std::string("..."));
    tapKey(*game, "J");
  });
  steps.step(3, [game] {
    CHECK(game->input().rebinding().empty());
    CHECK_EQ(text(*game, "jump"), std::string("Leap|J|A"));
    game->ui().click("#jump");
  });
  // Escape gives up and leaves the menu open; then it closes it
  steps.step(3, [game] { tapKey(*game, "Escape"); });
  steps.step(3, [game, menu] {
    CHECK(game->input().rebinding().empty());
    CHECK(menu->isOpen());
    CHECK_EQ(text(*game, "jump"), std::string("Leap|J|A"));
    game->ui().click("#reset");
  });
  steps.step(3, [game] { CHECK_EQ(text(*game, "jump"), std::string("Leap|Space|A")); });
  // Closed while it waits: no key is taken after that
  steps.step(1, [game] { game->ui().click("#jump"); });
  steps.step(2, [game, menu] {
    CHECK_EQ(game->input().rebinding(), std::string("jump"));
    menu->close();
  });
  steps.step(2, [game] { CHECK(game->input().rebinding().empty()); });
}

// With the gamepad alone: the press that asks is not the one chosen, East and the pad can be, and a stick that moves
// the player cannot
TEST_CASE(controls_screen_chooses_a_gamepad_button_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  Menu *menu = &engine.ui().menu(kMenu);
  menu->open();
  steps.step(3, [game] { tapPad(*game, "leftshoulder"); });
  const auto pressLine = [&steps, game] { // jump is the third line, after the two of moveX
    steps.step(3, [game] { testing::ui::element(*game, "jump")->Focus(true); });
    steps.step(2, [game] { game->input().simulateGamepad("south", 1.0f); });
    steps.step(2, [game] { game->input().simulateGamepad("south", 0.0f); });
    steps.step(2, [game] { CHECK_EQ(game->input().rebinding(), std::string("jump")); });
  };
  pressLine();
  steps.step(1, [game] { game->input().simulateGamepad("leftx", 1.0f); }); // the player's own stick
  steps.step(2, [game] {
    CHECK_EQ(game->input().rebinding(), std::string("jump"));
    game->input().simulateGamepad("leftx", 0.0f);
    game->input().simulateGamepad("lefty", -1.0f);
  });
  steps.step(3, [game] { // nor does it move the focus
    CHECK_EQ(std::string(game->uiContext()->GetFocusElement()->GetId()), std::string("jump"));
    game->input().simulateGamepad("lefty", 0.0f);
    tapPad(*game, "east");
  });
  steps.step(3, [game, menu] {
    CHECK(menu->isOpen()); // East went to the line, not back
    CHECK_EQ(text(*game, "jump"), std::string("Leap|Space|B"));
  });
  // The pad: chosen, it does not move the focus
  pressLine();
  steps.step(2, [game] { tapPad(*game, "dpup"); });
  steps.step(3, [game] {
    CHECK_EQ(text(*game, "jump"), std::string("Leap|Space|D-pad up"));
    CHECK_EQ(std::string(game->uiContext()->GetFocusElement()->GetId()), std::string("jump"));
  });
  // A trigger held since before has to come back first
  steps.step(1, [game] { game->input().simulateGamepad("righttrigger", 1.0f); });
  pressLine();
  steps.step(1, [game] { game->input().simulateGamepad("righttrigger", 0.9f); });
  steps.step(2, [game] {
    CHECK_EQ(game->input().rebinding(), std::string("jump"));
    game->input().simulateGamepad("righttrigger", 0.0f);
  });
  steps.step(1, [game] { game->input().simulateGamepad("righttrigger", 1.0f); });
  steps.step(3, [game] { CHECK_EQ(text(*game, "jump"), std::string("Leap|Space|Right trigger")); });
  // Start gives up, and does not close the menu
  pressLine();
  steps.step(2, [game] { tapPad(*game, "start"); });
  steps.step(3, [game, menu] {
    CHECK(game->input().rebinding().empty());
    CHECK(menu->isOpen());
  });
}

// An axis takes keys only: with a gamepad alone, a button gives up, and the menu stays. Stop in the editor does too.
TEST_CASE(controls_a_button_gives_up_on_an_axis_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  Menu *menu = &engine.ui().menu(kMenu);
  menu->open();
  steps.step(3, [game] { CHECK(game->input().rebind("moveX-")); });
  steps.step(1, [game] { tapPad(*game, "east"); });
  steps.step(3, [game, menu] {
    CHECK(game->input().rebinding().empty());
    CHECK(menu->isOpen());
    CHECK_EQ(text(*game, "moveX-"), std::string("Left|A|Left stick left"));
    menu->close();
  });
  steps.step(1, [game] { game->editing().play(); });
  steps.step(2, [game] {
    CHECK(game->input().rebind("jump"));
    game->editing().stop();
  });
  steps.step(2, [game] { CHECK(game->input().rebinding().empty()); });
}

// A trigger chosen on a gamepad unplugged before it is let go works at once when it is back
TEST_CASE(controls_a_gamepad_unplugged_lets_go_of_what_was_chosen_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  steps.step(1, [game] { game->input().simulateGamepad("righttrigger", 0.0f); });
  steps.step(1, [game] {
    CHECK(game->input().rebind("jump"));
    game->input().simulateGamepad("righttrigger", 1.0f);
  });
  steps.step(2, [game] {
    CHECK_EQ(game->input().label("jump"), std::string("Right trigger"));
    CHECK(!game->input().isActionDown("jump")); // the press that chose it
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_REMOVED; // simulateGamepad's has the id 0
    SDL_PushEvent(&event);
  });
  steps.step(2, [game] { game->input().simulateGamepad("righttrigger", 1.0f); });
  steps.step(2, [game] {
    CHECK(game->input().isActionDown("jump"));
    game->input().simulateGamepad("righttrigger", 0.0f);
  });
}

// In the game, without a menu: what is chosen is not also played until it is pressed again
TEST_CASE(controls_the_press_chosen_is_not_played_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  auto jumps = std::make_shared<int>(0);
  steps.step(2, [game] { game->input().simulateKey("D", true); });
  steps.step(2, [game] {
    CHECK_NEAR(game->input().axis("moveX"), 1.0f, 1e-5f);
    CHECK(!game->input().rebind("nothing"));
    CHECK(game->input().rebind("jump"));
    CHECK_NEAR(game->input().axis("moveX"), 0.0f, 1e-5f); // idle while it waits
    game->input().simulateKey("J", true);
  });
  for (int i = 0; i < 4; ++i)
    steps.step(1, [game] {
      CHECK(!game->input().isActionDown("jump"));
      CHECK(!game->input().isKeyDown("J"));
    });
  steps.step(1, [game] {
    CHECK_NEAR(game->input().axis("moveX"), 1.0f, 1e-5f); // held all along
    game->input().simulateKey("J", false);
  });
  steps.step(1, [game] { game->input().simulateKey("J", true); });
  steps.step(2, [game] {
    CHECK(game->input().isActionDown("jump"));
    CHECK_EQ(game->input().label("jump"), std::string("J"));
    game->input().simulateKey("J", false);
    game->input().simulateKey("D", false);
    // A stick chosen for an action is let go of first
    CHECK(game->input().rebind("jump"));
    game->input().simulateGamepad("righty", -1.0f);
  });
  steps.step(2, [game] {
    CHECK(game->input().rebinding().empty());
    CHECK(!game->input().isActionDown("jump"));
    CHECK_EQ(game->input().label("jump"), std::string("Right stick up"));
    game->input().simulateGamepad("righty", 0.0f);
  });
  steps.step(2, [game] { game->input().simulateGamepad("righty", -1.0f); });
  steps.step(2, [game] {
    CHECK(game->input().isActionDown("jump"));
    game->input().simulateGamepad("righty", 0.0f);
    // The mouse, and a click is not also a shot
    CHECK(game->input().rebind("jump"));
    game->input().simulateMouseButton(MouseButton::Right, true);
  });
  steps.step(2, [game] {
    CHECK(game->input().rebinding().empty());
    CHECK(!game->input().isMouseButtonDown(MouseButton::Right));
    CHECK_EQ(game->input().label("jump"), std::string("Right mouse button"));
    game->input().simulateMouseButton(MouseButton::Right, false);
  });
}

// Kept in the save data, and there again when the game starts with it
TEST_CASE(controls_choices_are_saved_input) {
  Engine *game = &engine;
  CHECK(engine.input().loadBindings("../tests/fixtures/input_controls.json"));
  steps.step(1, [game] { CHECK(game->input().rebind("jump")); });
  steps.step(1, [game] { tapKey(*game, "J"); });
  steps.step(3, [game] {
    const nlohmann::json kept = game->save().values().getJson("engine.controls");
    CHECK_EQ(kept.dump(), std::string(R"({"actions":{"jump":["J","gamepad:south"]},"axes":{}})"));
    game->input().resetBindings();
  });
  steps.step(2, [game] {
    CHECK(!game->save().values().has("engine.controls"));
    CHECK_EQ(game->input().label("jump"), std::string("Space"));
    // As when the game starts with a save that has some, which is read when it names itself
    game->save().values().setJson("engine.controls", nlohmann::json::parse(R"({"actions": {"jump": ["K"]}})"));
    game->setGameName("Game");
    CHECK_EQ(game->input().label("jump"), std::string("K"));
  });
  steps.step(2, [game] { CHECK(game->save().values().has("engine.controls")); });
}
