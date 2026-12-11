// The developer's tools off, as in a game exported for players (developerTools.h): no editor or debug keys but F5 (stats),
// a key the game binds to a toggle still works, and the command line is all the game's.

#include "foundation/core/engine.h"
#include "systems/inputSystem.h"
#include "testing.h"
#include <SDL3/SDL.h>
#include <memory>

TEST_CASE(developer_tools_off_leave_only_the_stats_key_input) {
  Engine::setDeveloperTools(false);
  auto key = [&engine](const char *name) {
    CHECK(engine.input().simulateKey(name, true));
  };
  auto release = [&engine](const char *name) { CHECK(engine.input().simulateKey(name, false)); };
  engine.input().bindToggleKey(SDL_SCANCODE_G, Toggle::Wireframe); // the game's own
  engine.input().bindToggleKey(SDL_SCANCODE_F3, Toggle::Bloom);     // a developer key the game took for itself
  engine.setState(Toggle::Bloom, false);
  // Nor can the game's code or scripts open the developer's panels
  engine.setState(Toggle::ShowUI, true);
  engine.setState(Toggle::UIDebugger, true);
  engine.setState(Toggle::ShowProfiler, true);
  CHECK(!engine.getState(Toggle::ShowUI));
  CHECK(!engine.getState(Toggle::UIDebugger));
  CHECK(!engine.getState(Toggle::ShowProfiler));
  steps.step(1, [key] {
    key("F2");
    key("F1");
    key("F9");
    key("F5");
  });
  steps.step(2, [&engine, release] {
    CHECK(!engine.getState(Toggle::ShowUI)); // no editor
    CHECK(!engine.getState(Toggle::Wireframe));
    CHECK(!engine.getState(Toggle::UIDebugger));
    CHECK(engine.getState(Toggle::ShowStats));
    for (const char *name : {"F2", "F1", "F9", "F5"})
      release(name);
  });
  steps.step(1, [key] {
    key("G");
    key("F3");
  });
  steps.step(2, [&engine, release] {
    CHECK(engine.getState(Toggle::Wireframe));
    CHECK(engine.getState(Toggle::Bloom));
    release("G");
    release("F3");
    Engine::setDeveloperTools(true);
  });
  // On again, F2 opens the editor
  steps.step(1, [key] { key("F2"); });
  steps.step(2, [&engine, release] {
    CHECK(engine.getState(Toggle::ShowUI));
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
