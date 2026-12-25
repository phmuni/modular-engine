// The runner: plays a project with no C++ of its own (see engine/project.h). A Lua project's bin/ holds a copy of it,
// named after the game. Built as bin/runner-player too, the one an exported game gets: KEEP_PLAYER_RUNNER turns the
// developer's tools off whatever project.json says, so a player cannot turn them back on.

#include "engine/project.h"

int main(int argc, char **argv) {
#ifdef KEEP_PLAYER_RUNNER
  Engine::setDeveloperTools(false);
#endif
  return runProject<App>(argc, argv);
}
