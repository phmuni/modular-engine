// MyGame: the C++ side of the game. C++ moves the player; Lua does the rest (assets/scripts): the menus, the coins and
// the score. project.json says where the game starts, the same as in a project with no C++: its scene, its game script,
// its input bindings and its window.
//
// Both languages use the same API: the entity handle below (player.move, player.setEmission...) is the `Entity` a
// script sees, engine.camera() is Lua's `camera`, and paths are relative to assets/ in both. Scripts reload when saved;
// this file is built again.

#include "engine/project.h"
#include "scripting/scriptSystem.h"
#include <algorithm>
#include <sol/sol.hpp> // to hand C++ functions to Lua scripts

// A component of the game's own: a plain struct. The player has one in assets/game.json, and the Properties panel edits
// it (F2 shows the editor), like a Lua script's `properties`.
struct Player {
  float speed = 6.0f;       // units per second
  float turnSpeed = 160.0f; // degrees per second
  float jumpSpeed = 6.0f;   // units per second, upward
};

class MyGame : public App {
  float glow = 0.0f; // seconds of glowing left

  void movePlayer(Engine &engine, GameEntity player, const Player &settings, float deltaTime) {
    // Actions and axes, not keys: assets/input.json says what drives them
    auto &input = engine.input();
    // Turning is ours; walking goes through the character controller, which keeps it on the ground and out of walls
    glm::vec3 rotation = player.rotation();
    rotation.y -= input.axis("moveX") * settings.turnSpeed * deltaTime;
    player.setRotation(rotation);
    player.move(player.forward() * input.axis("moveY") * settings.speed);
    if (input.wasActionPressed("jump") && player.onGround())
      player.jump(settings.jumpSpeed);
    player.setEmission(glm::vec3(1.0f, 0.8f, 0.3f), 3.0f * glow);
  }

public:
  // Once, before the scenes load: they hold the components registered here
  void setup(Engine &engine) override {
    engine.registerComponent<Player>("Player")
        .field("speed", &Player::speed)
        .field("turnSpeed", &Player::turnSpeed)
        .field("jumpSpeed", &Player::jumpSpeed);

    // A C++ function for the scripts: player.lua calls glow(0.5) when it touches a coin
    engine.scripts().lua()["glow"] = [this](float seconds) { glow = seconds; };
  }

  // Every frame: one loop over every Player, where Lua gives each entity its own onUpdate
  void update(Engine &engine, float deltaTime) override {
    glow = std::max(0.0f, glow - deltaTime);
    engine.getComponentManager().forEachComponent<Player>(
        [&](Entity id, Player &settings) { movePlayer(engine, engine.entity(id), settings, deltaTime); });
  }

  // After the editor's Stop: the entities are back as they were at Play, and what this class keeps starts over here
  void onPlayStopped(Engine &) override { glow = 0.0f; }
};

int main(int argc, char **argv) { return runProject<MyGame>(argc, argv); }
