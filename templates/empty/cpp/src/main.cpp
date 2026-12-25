// MyGame: the C++ side of the game, next to its Lua scripts (assets/scripts), which reload when saved with no rebuild.
// Both use the same API. project.json says where the game starts, the same as in a project with no C++: its scene, its
// game script, its input bindings, its window and graphics.

#include "engine/project.h"
#include "foundation/logger.h"
#include "scripting/scriptSystem.h"
#include <sol/sol.hpp> // to hand C++ functions to Lua scripts

class MyGame : public App {
public:
  // Once, after the engine started and before the scenes load.
  void setup(Engine &engine) override {
    // A component of the game's own (a plain struct): saved in scenes, and in the editor's Properties panel
    // engine.registerComponent<Health>("Health").field("current", &Health::current);

    // A C++ function for the scripts, which call it as hello()
    engine.scripts().lua()["hello"] = [] { LOG_I("[MyGame] Hello from C++"); };
  }

  // Every frame; deltaTime is the seconds of game time it took (it stands still while the game is paused).
  void update(Engine &engine, float deltaTime) override {
    (void)engine;
    (void)deltaTime;
  }

  // Also there to override: onSceneLoaded(engine, path), after a scene arrives and before the game script starts, and
  // onPlayStopped(engine), after the editor's Stop, for what this class keeps in its own members.
};

int main(int argc, char **argv) { return runProject<MyGame>(argc, argv); }
