# A first game in C++

![Dodge: a glowing ball in a night arena, a burning meteor falling and the red circles where the next ones land](images/dodge.png)

Meteors rain on the arena, faster and faster; stay out of the red circles as long as you can. The game has a title, a
HUD, sound, particles, a saved record and a pause menu, in one source file. The same game is
[in Lua](first-game-lua.md), and what is data is shared: the level, the prefabs and the UI are the same files.

Start from an empty project, and take two sounds from the engine's examples:

```bash
./bin/launcher/launcher --create ~/Games/Dodge cpp --empty
mkdir ~/Games/Dodge/assets/sounds
cp examples/assets/sounds/explosion.wav examples/assets/sounds/player_hit.wav ~/Games/Dodge/assets/sounds/
cd ~/Games/Dodge
```

This game has no scripts, so take the `"script"` line out of `project.json`.

## 1. The data

Create the files of steps 1 to 3 of the [Lua guide](first-game-lua.md#1-the-arena): `assets/scenes/level.json`, the three
prefabs, `assets/ui/hud.rml` and `assets/ui/hud.rcss`. In two of the prefabs, a component of the game's own takes the
place of the script. In `player.json`, instead of the `"Script"` line:

```json
      "Player": { "speed": 7 } } }
```

And in `meteor.json`:

```json
      "Meteor": { "speed": 9, "radius": 1.7 } } }
```

## 2. Components

The rest goes in `src/main.cpp`, replacing what is there. A component is a plain struct:

```cpp
#include "components/particleEmitter.h"
#include "engine/project.h"
#include "foundation/random.h"
#include "systems/scene/saveData.h"
#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

struct Player {
  float speed = 7.0f; // units per second
};

struct Meteor {
  float speed = 9.0f;  // how fast it starts to fall
  float radius = 1.7f; // how far from the impact it still hits
  bool landed = false;
  GameEntity area, fill; // its marks on the floor
};
```

`GameEntity` is a handle: cheap to copy, and safe to keep after the entity is gone.

## 3. The game class

`App` is what the engine calls. The class starts with its state and two helpers:

```cpp
class Dodge : public App {
  enum class State { Ready, Playing, Ending };

  State state = State::Ready;
  GameEntity player;
  float time = 0.0f;
  float best = 0.0f;
  float nextMeteor = 0.0f; // seconds until one falls

  static std::string seconds(float value) {
    char text[16];
    std::snprintf(text, sizeof(text), "%.1f", value);
    return text;
  }

  static float random(float from, float to) {
    return std::uniform_real_distribution<float>(from, to)(Random::generator());
  }
```

A meteor shows where it will land, and when, before it does. Still inside the class:

```cpp
// A flat glowing disc on the floor
static GameEntity disc(Engine &engine, glm::vec3 position, float size, glm::vec3 color) {
  EntityDesc desc;
  desc.model = "cylinder";
  desc.position = position;
  desc.scale = glm::vec3(size, 0.01f, size);
  desc.color = glm::vec3(0.0f);
  desc.emission = color;
  desc.glow = 1.0f;
  desc.tags = {"meteor"};
  return engine.create("Mark", desc);
}

void dropMeteor(Engine &engine) {
  glm::vec3 spot(random(-9.0f, 9.0f), 0.0f, random(-9.0f, 9.0f));
  if (random(0.0f, 1.0f) < 0.35f) // some are aimed, so standing still is no way out
    spot = player.position();

  GameEntity entity = engine.spawn("prefabs/meteor.json", glm::vec3(spot.x, 14.0f, spot.z));
  Meteor &meteor = engine.get<Meteor>(entity.id());
  entity.setVelocity(glm::vec3(0.0f, -meteor.speed, 0.0f));

  // The danger area, and a brighter disc that fills it by the time the meteor lands
  const float size = meteor.radius * 2.0f;
  meteor.area = disc(engine, glm::vec3(spot.x, 0.03f, spot.z), size, glm::vec3(0.25f, 0.03f, 0.02f));
  meteor.fill = disc(engine, glm::vec3(spot.x, 0.04f, spot.z), 0.1f, glm::vec3(1.0f, 0.15f, 0.05f));
  engine.tween().to(meteor.fill, TweenProperty::Scale, glm::vec3(size, 0.01f, size), 1.0f);
}
```

- `engine.create` builds an entity from a description; everything in it is optional. `engine.spawn` copies a prefab.
- `tween().to` animates a property over time.

What happens where it lands, and the floor's tiles:

```cpp
// A flash and sparks that go away by themselves
static GameEntity burst(Engine &engine, glm::vec3 position, int count) {
  GameEntity entity = engine.spawn("prefabs/impact.json", position + glm::vec3(0.0f, 0.5f, 0.0f));
  entity.burst(count);
  engine.tween().to(entity, TweenProperty::Intensity, glm::vec3(0.0f), 0.5f);
  engine.time().after(1.0f, [entity]() mutable { entity.destroy(); });
  return entity;
}

// Where a meteor lands; whether it hit the player
bool land(Engine &engine, GameEntity entity) {
  Meteor meteor = engine.get<Meteor>(entity.id());
  const glm::vec3 position = entity.position();
  meteor.area.destroy();
  meteor.fill.destroy();
  entity.destroy();

  burst(engine, position, 60);
  engine.camera().shake(0.5f, 0.2f);
  engine.sound().playAt("sounds/explosion.wav", position, 0.5f, random(0.8f, 1.2f));
  return state == State::Playing && glm::distance(player.position(), position) < meteor.radius;
}

void layTiles(Engine &engine) {
  EntityDesc tile;
  tile.model = "box";
  tile.scale = glm::vec3(1.92f, 0.04f, 1.92f);
  tile.color = glm::vec3(0.16f, 0.18f, 0.27f);
  for (int x = -9; x <= 9; x += 2) {
    for (int z = -9; z <= 9; z += 2) {
      tile.position = glm::vec3(x, 0.0f, z);
      engine.create("Tile", tile);
    }
  }
}
```

`time().after` runs a function later, in the game's time.

## 4. Rounds

```cpp
void showTitle(Engine &engine) {
  state = State::Ready;
  engine.camera().setFov(45.0f);
  engine.camera().lookAt(glm::vec3(0.0f, 20.0f, 12.0f), glm::vec3(0.0f));
  engine.ui().setClass("panel", "hidden", false);
}

void startRound(Engine &engine) {
  for (GameEntity entity : engine.findTagged("meteor"))
    entity.destroy();
  player = engine.spawn("prefabs/player.json", glm::vec3(0.0f, 0.6f, 0.0f));

  CameraRig rig;
  rig.offset = glm::vec3(0.0f, 20.0f, 12.0f);
  rig.positionSmoothing = rig.rotationSmoothing = 0.15f;
  rig.followRotation = false;
  engine.camera().follow(player, rig);

  time = 0.0f;
  nextMeteor = 0.5f;
  state = State::Playing;
  engine.ui().setClass("panel", "hidden", true);
}

void endRound(Engine &engine) {
  state = State::Ending;
  const bool record = time > best;
  if (record) {
    best = time;
    engine.save().values().set("best", best);
    engine.save().values().write();
  }

  burst(engine, player.position(), 150).particles()->startColor = glm::vec4(0.3f, 0.9f, 1.0f, 1.0f);
  player.destroy();
  engine.sound().play("sounds/player_hit.wav");
  engine.camera().shake(3.0f, 0.6f);
  engine.time().setScale(0.2f); // a moment of slow motion, then the panel
  engine.time().after(0.2f, [this, &engine, record] {
    engine.time().setScale(1.0f);
    state = State::Ready;
    engine.ui().text("title", seconds(time) + " s");
    engine.ui().text("subtitle", record ? "New record!" : "Best " + seconds(best) + " s");
    engine.ui().text("action", "SPACE to try again");
    engine.ui().text("best", seconds(best));
    engine.ui().setClass("panel", "hidden", false);
  });
}
```

- The tag `meteor`, which the marks have too, lets `findTagged` find what the last round left.
- `save().values()` keeps values between runs of the game.
- 0.2 seconds at a fifth of the speed take one real second.

## 5. Set-up and update

```cpp
public:
  void setup(Engine &engine) override {
    engine.registerComponent<Player>("Player").field("speed", &Player::speed);
    engine.registerComponent<Meteor>("Meteor").field("speed", &Meteor::speed).field("radius", &Meteor::radius);
    engine.ui().load("ui/hud.rml");
    engine.ui().pauseMenu(true); // Escape
    best = static_cast<float>(engine.save().values().getNumber("best", 0.0));
    engine.ui().text("best", seconds(best));
  }

  void onSceneLoaded(Engine &engine, const std::string &) override {
    layTiles(engine);
    showTitle(engine);
  }

  // After the editor's Stop
  void onPlayStopped(Engine &engine) override {
    layTiles(engine);
    showTitle(engine);
  }
```

Registered components can be used in scenes and prefabs, and show in the editor. After `setup` the engine loads what
`project.json` names: the Game layer, which stays when the scene changes (here, the camera), then the scene. The
editor's Stop puts the scene back as it was at Play and discards what the game made, so `onPlayStopped` makes it again.

```cpp
  void update(Engine &engine, float deltaTime) override {
    // The meteors that touched something this frame
    std::vector<GameEntity> landed;
    for (const PhysicsContact &contact : engine.physics().contacts()) {
      for (Entity id : {contact.a, contact.b}) {
        Meteor *meteor = engine.tryGet<Meteor>(id);
        if (meteor && !meteor->landed) {
          meteor->landed = true;
          landed.push_back(engine.entity(id));
        }
      }
    }
    bool hit = false;
    for (GameEntity meteor : landed)
      hit = land(engine, meteor) || hit;

    if (state == State::Ready && engine.input().wasActionPressed("jump"))
      startRound(engine);
    if (state != State::Playing)
      return;
    if (hit) {
      endRound(engine);
      return;
    }

    time += deltaTime;
    engine.ui().text("time", seconds(time));

    const float x = engine.input().axis("moveX"), y = engine.input().axis("moveY");
    player.move(glm::vec3(x, 0.0f, -y) * engine.get<Player>(player.id()).speed);

    nextMeteor -= deltaTime;
    if (nextMeteor <= 0.0f) {
      dropMeteor(engine);
      nextMeteor = std::max(0.2f, 0.8f - time * 0.012f); // more and more of them
    }
  }
};
```

- `deltaTime` is the game's time, so everything stands still while the game is paused.
- The meteors that landed are gathered first and handled after the loop, because handling them destroys entities.
- `moveX` and `moveY` are axes from `assets/input.json`, which maps them to `W` `A` `S` `D`, the arrows and a gamepad.

## 6. The program

```cpp
int main(int argc, char **argv) { return runProject<Dodge>(argc, argv); }
```

`runProject` reads `project.json`, starts the engine and plays the project with your class as its C++ side. Build and
run it:

```bash
cmake -B build && cmake --build build --config Release -j 8 && ./bin/Dodge
```

The first build compiles the engine too, so it takes a few minutes; later ones only build your code. `Space` starts,
`W` `A` `S` `D` moves and `Escape` pauses.

## Where to go from here

- Change how it plays: the numbers in the prefabs need no rebuild.
- Open the editor with `F2` and put obstacles in the arena: a box with a static RigidBody.
- Write part of the game in Lua: [C++ and Lua together](cpp.md).
- Share it: [Export](projects.md) makes a folder that runs without the engine.
- Read [how a game is put together](concepts.md), and look names up in the [C++ reference](api/README.md#c).
