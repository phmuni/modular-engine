// The developer's tools off, as in a game exported for players (developerTools.h): no editor and none of the
// engine's keys, a key the game binds to a toggle still works, and the command line is all the game's.

#include "engine/engine.h"
#include "foundation/config.h"
#include "systems/app/inputSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <memory>

TEST_CASE(developer_tools_off_leave_only_the_games_keys_input) {
  Engine::setDeveloperTools(false);
  auto key = [&engine](const char *name) { CHECK(engine.input().simulateKey(name, true)); };
  auto release = [&engine](const char *name) { CHECK(engine.input().simulateKey(name, false)); };
  engine.input().bindToggleKey(SDL_SCANCODE_G, Toggle::Wireframe); // the game's own
  engine.input().bindToggleKey(SDL_SCANCODE_F3, Toggle::Bloom);    // a developer key the game took for itself
  engine.setToggle(Toggle::Bloom, false);
  // Nor can the game's code or scripts open the developer's panels
  engine.setToggle(Toggle::ShowUI, true);
  engine.setToggle(Toggle::UIDebugger, true);
  engine.setToggle(Toggle::ShowProfiler, true);
  CHECK(!engine.isToggled(Toggle::ShowUI));
  CHECK(!engine.isToggled(Toggle::UIDebugger));
  CHECK(!engine.isToggled(Toggle::ShowProfiler));
  // When the last screenshot was saved: F12 must not take one
  auto screenshot = [] {
    std::error_code none;
    return std::filesystem::last_write_time(EngineConfig::resolvePath(EngineConfig::SCREENSHOT_PATH), none);
  };
  steps.step(1, [key] {
    key("F2");
    key("F1");
    key("F9");
    key("F5");
    key("F12");
  });
  steps.step(2, [&engine, release, screenshot, before = screenshot()] {
    CHECK(screenshot() == before);
    CHECK(!engine.isToggled(Toggle::ShowUI)); // no editor
    CHECK(!engine.isToggled(Toggle::Wireframe));
    CHECK(!engine.isToggled(Toggle::UIDebugger));
    CHECK(!engine.isToggled(Toggle::ShowStats));
    for (const char *name : {"F2", "F1", "F9", "F5", "F12"})
      release(name);
  });
  steps.step(1, [key] {
    key("G");
    key("F3");
  });
  steps.step(2, [&engine, release] {
    CHECK(engine.isToggled(Toggle::Wireframe));
    CHECK(engine.isToggled(Toggle::Bloom));
    release("G");
    release("F3");
    Engine::setDeveloperTools(true);
  });
  // On again, F2 opens the editor
  steps.step(1, [key] { key("F2"); });
  steps.step(2, [&engine, release] {
    CHECK(engine.isToggled(Toggle::ShowUI));
    release("F2");
  });
}

TEST_CASE(developer_tools_off_leave_the_command_line_to_the_game) {
  char program[] = "game", script[] = "--script", path[] = "cheat.lua", bench[] = "--benchmark", edit[] = "--edit";
  char *argv[] = {program, script, path, bench, edit};
  Engine::setDeveloperTools(false);
  const Engine::CommandLine off = Engine::parseCommandLine(5, argv);
  Engine::setDeveloperTools(true);
  CHECK(off.scriptPath.empty());
  CHECK_EQ(off.benchmarkSeconds, 0.0f);
  CHECK(!off.edit);
  CHECK_EQ(off.arguments.size(), size_t(4)); // all the game's, in order
  if (off.arguments.size() == 4)
    CHECK_EQ(off.arguments[0], std::string("--script"));
  const Engine::CommandLine on = Engine::parseCommandLine(5, argv);
  CHECK(!on.scriptPath.empty());
  CHECK(on.benchmarkSeconds > 0.0f);
  CHECK(on.edit);
}
