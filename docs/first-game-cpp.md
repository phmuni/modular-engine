# A first game in C++

Rocks fall from the sky; stay alive as long as you can. The game is one source file and one UI document, and uses what
most games need: input, physics, a HUD, a score and a saved record. The same game is [in Lua](first-game-lua.md).

Start from an empty project:

```bash
./bin/launcher/launcher --create ~/Games/Dodge cpp --empty
cd ~/Games/Dodge
```

The first build compiles the engine too, so it takes a few minutes; later ones only build your code.

## 1. What the player sees

Create `assets/ui/hud.rml`, a document of the engine's UI (HTML-like markup and CSS):

```html
<rml>
<head>
  <title>HUD</title>
  <style>
    body { font-family: Inter; width: 100%; height: 100%; pointer-events: none; color: #f2f2f4; }
    #panel { display: block; position: absolute; top: 20px; left: 20px; font-size: 24px; }
    #message { display: block; position: absolute; top: 40%; width: 100%; text-align: center; font-size: 40px; }
  </style>
</head>
<body>
  <div id="panel">Time <span id="time">0</span>  Best <span id="best">0</span></div>
  <div id="message"></div>
</body>
</rml>
```

## 2. Components

The rest goes in `src/main.cpp`, replacing what is there. A component is a plain struct:

```cpp
#include "components/tags.h"
#include "engine/engine.h"
#include "systems/scene/saveData.h"
#include <cstdio>
#include <cstdlib>
#include <string>

struct Player {
  float speed = 6.0f; // units per second
};

struct Rock {
  bool landed = false;
};
```

## 3. The game class

`App` is what the engine calls: `setup` once, `onSceneLoaded` when a scene is ready, and `update` every frame. Its state:

```cpp
class Dodge : public App {
  GameEntity player;
  float time = 0.0f;
  float best = 0.0f;
  float nextRock = 0.0f; // seconds until one falls
  bool playing = false;

  static std::string seconds(float value) {
    char text[16];
    std::snprintf(text, sizeof(text), "%.1f", value);
    return text;
  }
```

Making a rock and starting a round, inside the class:

```cpp
void dropRock(Engine &engine) {
  EntityDesc rock;
  rock.model = "sphere";
  rock.position = glm::vec3(std::rand() % 17 - 8, 12.0f, std::rand() % 17 - 8);
  rock.color = glm::vec3(0.45f, 0.4f, 0.38f);
  rock.body = BodyType::Dynamic;
  rock.shape = BodyShape::Sphere;
  rock.components = {"Rock"};
  rock.tags = {"rock"};
  engine.create("Rock", rock);
}

void startRound(Engine &engine) {
  for (GameEntity rock : engine.findTagged("rock"))
    rock.destroy();
  EntityDesc desc;
  desc.model = "box";
  desc.position = glm::vec3(0.0f, 1.0f, 0.0f);
  desc.scale = glm::vec3(0.8f);
  desc.color = glm::vec3(0.2f, 0.55f, 1.0f);
  desc.character = CharacterController();
  desc.character->radius = 0.4f;
  desc.character->height = 0.8f;
  desc.components = {"Player"};
  player = engine.create("Player", desc);

  CameraRig rig;
  rig.offset = glm::vec3(0.0f, 9.0f, 11.0f);
  rig.positionSmoothing = rig.rotationSmoothing = 0.1f;
  engine.camera().follow(player, rig);

  time = 0.0f;
  playing = true;
  engine.ui().text("message", "");
}
```

- `engine.create` builds an entity from a description; everything in it is optional. `BodyType::Dynamic` makes it fall,
  and `character` makes a walking body.
- `GameEntity` is a handle: cheap to copy, and safe to keep after the entity is gone.
- The tag lets `findTagged` find every rock again.

The end of a round:

```cpp
void gameOver(Engine &engine) {
  playing = false;
  player.destroy();
  if (time > best) {
    best = time;
    engine.save().values().set("best", best);
    engine.save().values().write();
  }
  engine.ui().text("best", seconds(best));
  engine.ui().text("message", "Space to try again");
}
```

`save().values()` keeps values between runs of the game.

## 4. Set-up and update

```cpp
public:
  void setup(Engine &engine) override {
    engine.setWindowTitle("Dodge");
    engine.setGameName("Dodge"); // the folder the saved data is kept in
    engine.setToggle(Toggle::FreeCamera, false); // the game drives the camera
    engine.input().loadBindings("input.json");
    engine.ui().load("ui/hud.rml");
    best = static_cast<float>(engine.save().values().getNumber("best", 0.0));
    engine.ui().text("best", seconds(best));
    engine.loadGameLayer("game.json");
    engine.loadScene("scenes/level.json"); // its entities arrive in onSceneLoaded
  }

  void onSceneLoaded(Engine &engine, const std::string &) override { startRound(engine); }

  // After the editor's Stop
  void onPlayStopped(Engine &engine) override { startRound(engine); }
```

`loadGameLayer` loads what stays when the scene changes (here, the camera). The editor's Stop puts
the scene back as it was at Play and discards what the game made, so `onPlayStopped` starts over.

```cpp
  void update(Engine &engine, float deltaTime) override {
    // A rock that touched anything goes a moment later
    for (const PhysicsContact &contact : engine.physics().contacts()) {
      for (Entity id : {contact.a, contact.b}) {
        Rock *rock = engine.tryGet<Rock>(id);
        if (rock && !rock->landed) {
          rock->landed = true;
          engine.time().after(1.5f, [entity = engine.entity(id)]() mutable { entity.destroy(); });
        }
      }
    }

    if (!playing) {
      if (engine.input().wasActionPressed("jump"))
        startRound(engine);
      return;
    }
    time += deltaTime;
    engine.ui().text("time", seconds(time));

    nextRock -= deltaTime;
    if (nextRock <= 0.0f) {
      nextRock = 0.4f;
      dropRock(engine);
    }

    const float x = engine.input().axis("moveX"), y = engine.input().axis("moveY");
    player.move(glm::vec3(x, 0.0f, -y) * engine.get<Player>(player.id()).speed);

    // A rock that touched the player ends the round
    bool hit = false;
    engine.physics().forEachContact<Player, Rock>([&](Entity, Player &, Entity, Rock &) { hit = true; });
    if (hit)
      gameOver(engine);
  }
};
```

- `deltaTime` is the game's time, so everything stands still while the game is paused. `time().after` runs a function later.
- `moveX` and `moveY` are axes from `assets/input.json`, which maps them to `W` `A` `S` `D`, the arrows and a gamepad.
- `forEachContact<Player, Rock>` visits the bodies that touched, where one entity has each component. The round ends
  after the loop, not inside it, because it destroys entities.

## 5. The program

```cpp
int main(int argc, char **argv) {
  const Engine::CommandLine commandLine = Engine::parseCommandLine(argc, argv);
  Engine engine;
  if (!engine.initialize())
    return 1;
  engine.applyCommandLine(commandLine);
  engine.registerComponent<Player>("Player").field("speed", &Player::speed);
  engine.registerComponent<Rock>("Rock");
  Dodge game;
  engine.run(game);
  return 0;
}
```

Registered components can be named in `EntityDesc::components`, are saved in scene files, and show in the editor.

Build and run it:

```bash
cmake -B build && cmake --build build --config Release -j 8 && ./bin/Dodge
```

Walk with `W` `A` `S` `D`, and press `Space` after you are hit.

## Where to go from here

- Call `engine.ui().pauseMenu(true)` in `setup` for an Escape menu with options.
- Put walls in the level: `F2`, add a box, give it a static RigidBody, and save the scene.
- Read [how a game is put together](concepts.md), and look names up in the [C++ reference](api/README.md#c).
