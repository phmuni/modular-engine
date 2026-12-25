# Games in C++

The App class, your own components, and how the C++ and Lua calls match. Part of the [documentation](README.md).

- [Quick Start](#quick-start)
- [Custom Components](#custom-components)
- [One API for C++ and Lua](#one-api-for-c-and-lua)

## Quick Start

A game with C++ is a [project](projects.md#what-a-project-is) whose `src/main.cpp` has its `App`. `project.json` names the
scene and the script; what the class makes in `setup` is there beside them:

```cpp
#include "engine/project.h"

class MyApp : public App {
    Entity player;

    void setup(Engine& engine) override {
        // Create player entity with the entity builder
        player = engine.entities()
            .create("Player")
            .withModel(
                EngineConfig::MODEL_BOX,
                glm::vec3(0.0f),   // position
                glm::vec3(0.0f),   // rotation
                glm::vec3(1.0f)    // scale
            )
            .withSolidColor(glm::vec3(0.2f, 0.8f, 1.0f))
            .withEmission(glm::vec3(0.2f, 0.8f, 1.0f), 1.5f)
            .build();

        // A red sun: direction, color, intensity
        engine.entities()
            .create("Sun")
            .withLight(Light::directional({-0.8f, -1.0f, 0.2f}, {1.0f, 0.0f, 0.0f}, 2.0f))
            .build();

        // A spot from above: direction (local to the entity: rotate the entity to aim it), color, intensity, and the
        // angles (degrees) where it fades and ends; withRange() says how far it reaches
        engine.entities()
            .create("Spotlight")
            .withTransform({0.0f, 10.0f, 0.0f}, glm::vec3(0.0f), glm::vec3(1.0f))
            .withLight(Light::spot({0.0f, -1.0f, 0.0f}, glm::vec3(1.0f), 3.0f, 15.0f, 25.0f).withRange(30.0f))
            .build();

        // A point light with a cube shadow map (up to EngineConfig::MAX_POINT_SHADOWS at once) reaching 20 units
        engine.entities()
            .create("Lamp")
            .withTransform({2.0f, 1.5f, 0.0f}, glm::vec3(0.0f), glm::vec3(1.0f))
            .withLight(Light::point({1.0f, 0.8f, 0.6f}, 2.0f).withShadows(20.0f))
            .build();

        engine.createCameraEntity("Camera", glm::vec3(0, 0, 5));
        engine.activeCamera()->lookAt(glm::vec3(0, 2, 6), glm::vec3(0.0f));  // or set yaw/pitch
    }

    void update(Engine& engine, float dt) override {
        auto& input = engine.input();
        if (input.wasKeyPressed(SDL_SCANCODE_SPACE))           // once per press
            jump();
        if (input.isKeyDown(SDL_SCANCODE_A))                   // while held
            moveLeft(dt);
        if (input.wasMouseButtonPressed(MouseButton::Left))    // clicks the game UI or the editor took are left out
            shoot(input.mousePosition());
    }
};

int main(int argc, char** argv) { return runProject<MyApp>(argc, argv); }
```

## Custom Components

Any plain struct works as a component — no base class or registration required:

```cpp
struct Health {
    int current = 3;
    int max = 3;
};

struct Velocity {
    glm::vec3 direction;
    float speed;
};

// Create entity and add components
Entity e = engine.entities()
    .create("Enemy")
    .withComponent<Health>(3, 3)
    .withComponent<Velocity>(glm::vec3(1, 0, 0), 2.0f)
    .build();

// Query and modify components
auto& health = engine.get<Health>(e);
health.current -= 1;

// get's error says whether the entity lacks the component or no longer exists:
//   "entity 8 no longer exists (destroyed, or its scene was replaced), so it has no Health"

// Safe query (returns nullptr if component doesn't exist)
if (auto* vel = engine.tryGet<Velocity>(e)) {
    vel->speed *= 1.5f;
}

// Check if component exists
if (engine.has<Health>(e)) {
    // Do something
}

// Remove component
engine.removeComponent<Velocity>(e);

// Destroying unregisters the entity's light or camera too; collect entities first when iterating their components
engine.entity(e).destroy();
engine.entity(e).valid();  // false: handles of destroyed entities, or of a scene that loadScene replaced
```

## One API for C++ and Lua

Everything above is implemented once, in C++, and Lua only adapts types and calls it (the rule at the top of
[`luaBindings.h`](../src/scripting/lua/luaBindings.h)). A C++ game uses the same API directly, so the two read alike:

| Lua | C++ |
| --- | --- |
| `local p = engine.find("Player")` | `GameEntity p = engine.find("Player");` |
| `p.position = p.position + p.forward` | `p.setPosition(p.position() + p.forward());` |
| `p:move(p.forward * 6)`, `p:jump(6)`, `p.onGround` | `p.move(p.forward() * 6.0f);`, `p.jump(6.0f);`, `p.onGround()` |
| `p:setColor(vec3(1, 0, 0))`, `p:setVisible(false)` | `p.setColor({1, 0, 0});`, `p.setVisible(false);` |
| `engine.create("Crate", { model = "box", body = "dynamic", color = c })` | `EntityDesc d; d.model = "box"; d.body = BodyType::Dynamic; d.color = c; engine.create("Crate", d);` ([`EntityDesc`](../src/engine/gameEntity.h)) |
| `engine.spawn("prefabs/coin.json", pos)` | `engine.spawn("prefabs/coin.json", pos);` |
| `ui.load("ui/hud.rml")`, `ui.text("score", 5)` | `engine.ui().load("ui/hud.rml");`, `engine.ui().text("score", 5);` |
| `ui.onClick("play", function() ... end)` | `engine.ui().onClick("play", [] { ... });` |
| `camera.lookAt(from, target)`, `camera.lookAt(from, target, up)`, `camera.setFov(70)` | `engine.camera().lookAt(from, target);`, `engine.camera().lookAt(from, target, up);`, `engine.camera().setFov(70);` |
| `p:burst(20)`, `p.particles.emitRate = 40` | `p.burst(20);`, `p.particles()->emitRate = 40.0f;` |
| `sound.pushMusic(path, { priority = 5 })`, `sound.popMusic(h)` | `engine.sound().pushMusic(path, options);`, `engine.sound().popMusic(h);` |
| `ui.model("hud", { score = 0 })` | `engine.ui().model("hud", initial, events);` |
| `camera.follow(p, { offset = vec3(0, 4, 7), smoothing = 0.1 })` | `CameraRig rig; rig.offset = {0, 4, 7}; rig.positionSmoothing = rig.rotationSmoothing = 0.1f; engine.camera().follow(p, rig);` |
| `p:setBehavior("ai/guard.behavior.json")`, `p:setMemory("angry", true)` | `p.setBehavior("ai/guard.behavior.json");`, `p.setMemory("angry", true);` |
| `p:addTag("enemy")`, `engine.findTagged("enemy")` | `p.addTag("enemy");`, `engine.findTagged("enemy");` |
| `tween.to(p, "scale", vec3(2), 0.3, "easeOutQuad", fn)` | `engine.tween().to(p, TweenProperty::Scale, {2, 2, 2}, 0.3f, Ease::EaseOutQuad, [] { ... });` |
| `p:playAudio()`, `p.audioVolume = 0.5` | `p.playAudio();`, `p.setAudioVolume(0.5f);` |
| `input.rumble(0.5, 0.5, 0.2)`, `input.captureMouse(true)` | `engine.input().rumble(0.5f, 0.5f, 0.2f);`, `engine.input().setMouseCaptured(true);` |
| `time.setScale(0.5)`, `time.after(2, fn)` | `engine.time().setScale(0.5f);`, `engine.time().after(2.0f, [] { ... });` |
| `engine.setSkyColor(vec3(0.5, 0.7, 1))` | `engine.graphics().setSkyColor({0.5f, 0.7f, 1.0f});` |
| `engine.setFog({ start = 20, finish = 90 })`, `engine.setAmbient(vec3(0.5, 0.6, 0.8), 0.3)` | `Fog fog; fog.enabled = true; fog.start = 20; fog.finish = 90; engine.graphics().setFog(fog);`, `engine.graphics().setAmbient({0.5f, 0.6f, 0.8f}, 0.3f);` |
| `physics.setLayersCollide("enemy", "enemy", false)`, `p.layer = "enemy"` | `engine.physics().layers().setCollide("enemy", "enemy", false);`, `p.setLayer("enemy");` |
| `physics.raycast(o, d, 50, { layers = {"enemy"} })` | `engine.physics().raycast(o, d, 50.0f, nullptr, engine.physics().layers().maskOf({"enemy"}));` |
| `sound.play("sounds/laser.wav")` | `engine.sound().play("sounds/laser.wav");` |

An entity handle ([`GameEntity`](../src/engine/gameEntity.h)) is a pointer and a number: cheap to copy and keep,
and safe after the entity is gone (`valid()` says; getters then give defaults and setters do nothing). `engine.ui()`
([`GameUI`](../src/engine/gameUI.h)), `engine.camera()`, `engine.time()`, `engine.tween()`,
`engine.graphics()` ([`GameGraphics`](../src/engine/gameGraphics.h)), `engine.sound()`, `engine.streaming()` and
`engine.save()` are small facades over the systems; RmlUi
itself (`engine.uiContext()`, data models) and the components (`engine.get<Transform>(e)`, loops with
`forEachComponent`) stay available for what the API does not cover. Paths are relative to `assets/` in both languages.

[`tools/check_api_parity.py`](../tools/check_api_parity.py) runs in CI next to `tools/check_lua_api.py`: a public method
added to one of those facade classes fails the build until Lua binds it, and a Lua binding fails it until
[`types/engine.lua`](../templates/common/lua/types/engine.lua) describes it. What a C++ method does not need in Lua goes in
the script's explicit list, with the reason.

Lua has one thing C++ cannot copy, coroutines: `wait` suspends a function that was started with `engine.run` or
`self:run`. C++ has no equivalent of `wait`, because timers do the same job: `engine.time().after(seconds, fn)` runs
`fn` later, and a tween's completion callback chains the next step.
