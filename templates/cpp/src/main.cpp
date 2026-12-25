// MyGame: the C++ side of the game. C++ moves the player; Lua does the rest (assets/scripts): the menus, the meteors
// and the clock. project.json says where the game starts, the same as in a project with no C++: its scene, its game
// script, its input bindings and its window.
//
// Both languages use the same API: the entity handle below (player.move, player.setEmission...) is the `Entity` a
// script sees, engine.camera() is Lua's `camera`, and paths are relative to assets/ in both. Scripts reload when saved;
// this file is built again.

#include "engine/project.h"
#include "scripting/scriptSystem.h"
#include <algorithm>
#include <sol/sol.hpp> // to hand C++ functions to Lua scripts

// A component of the game's own: a plain struct. The player has one in assets/prefabs/player.json, and the Properties
// panel edits it (F2 shows the editor), like a Lua script's `properties`.
struct Player {
  float speed = 7.0f; // units per second
  float glow = 1.5f;  // how bright it is
};

class MyGame : public App {
  float flare = 0.0f; // seconds of extra brightness left

  void movePlayer(Engine &engine, GameEntity player, const Player &settings) {
    // Axes, not keys: assets/input.json says what drives them
    const glm::vec3 direction(engine.input().axis("moveX"), 0.0f, -engine.input().axis("moveY"));
    // Through the character controller, which keeps it on the ground and out of walls
    player.move(direction * settings.speed);
    player.setEmission(glm::vec3(0.05f, 0.8f, 0.9f), settings.glow + 8.0f * flare);
  }

public:
  // Once, before the scenes load: they hold the components registered here
  void setup(Engine &engine) override {
    engine.registerComponent<Player>("Player").field("speed", &Player::speed).field("glow", &Player::glow);

    // A C++ function for the scripts: player.lua calls flare(0.8) as a round starts
    engine.scripts().lua()["flare"] = [this](float seconds) { flare = seconds; };
  }

  // Every frame: one loop over every Player, where Lua gives each entity its own onUpdate
  void update(Engine &engine, float deltaTime) override {
    flare = std::max(0.0f, flare - deltaTime);
    engine.getComponentManager().forEachComponent<Player>(
        [&](Entity id, Player &settings) { movePlayer(engine, engine.entity(id), settings); });
  }

  // After the editor's Stop: the entities are back as they were at Play, and what this class keeps starts over here
  void onPlayStopped(Engine &) override { flare = 0.0f; }
};

int main(int argc, char **argv) { return runProject<MyGame>(argc, argv); }
