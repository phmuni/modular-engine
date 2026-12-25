<!-- Written by tools/generate_api_docs.py from src/engine/project.h: edit the comments there, not this file. -->

# Project

Declared in `engine/project.h`.

A game's project: project.json says where the game starts and how it is set up, whether the game is written in Lua alone or has C++ too. The Lua runner (runner/main.cpp) and a C++ game's main are the same one line:

```
int main(int argc, char **argv) { return runProject<MyGame>(argc, argv); }
```

project.json sits next to the game's assets/ and bin/. Paths in it are relative to assets/, and all of it is optional:

```
{
  "name": "MyGame",                  the window's title, and the folder the saved data is kept in
  "game": "game.json",               the Game layer: what stays when the scene changes
  "scene": "scenes/level.json",      the first scene
  "script": "scripts/game.lua",      the game script, started once the first scene is in
  "input": "input.json",             the actions and axes
  "layers": { "names": ["water"], "ignore": [["enemy", "enemy"]] },            see CollisionLayers::fromJson
  "window": { "width": 1280, "height": 720, "fullscreen": false, "renderScale": 1.0 },
  "graphics": { "msaa": 2, "taa": false, "ssao": true, "ssaoQuality": "medium" ... },     see docs/display.md
  "developerTools": true             false: no editor, debug keys or command line options (developerTools.h)
}
```

```cpp
std::string name = "Game";
std::string game;
std::string scene;
std::string script;
std::string input;
std::shared_ptr<const nlohmann::json> layers; // null when the project does not set any
Engine::WindowConfig window;
AntialiasingSettings graphics;
// The rest of "graphics": empty when the project leaves it to the engine
std::optional<bool> ssao;
std::optional<SsaoQuality> ssaoQuality;
std::optional<AoMethod> ssaoMethod;
std::optional<VolumetricFogQuality> volumetricFog;
std::optional<SsrQuality> ssrQuality;
std::optional<bool> ssrHalfResolution;
bool developerTools = true;
// Reads the file; false, with the reason in `error`, when it is not there or is not a project
bool read(const std::string &path, std::string &error);
// The project's window and antialiasing, before Engine::initialize() (which creates the window at its size), and the
// rest of its defaults, after it and before Engine::run (which applies the player's saved choices over them)
void configure(Engine &engine) const;
void applyDefaults(Engine &engine) const;
```

## ProjectApp

Plays a project: its layers and input bindings, the game's own setup, then its Game layer and first scene, and once that is in, the game's onSceneLoaded and the game script. `game` is the project's C++ side.

### `setup`, `update`, `onSceneLoaded`, `onPlayStopped`

```cpp
void setup(Engine &engine) override;
void update(Engine &engine, float deltaTime) override;
void onSceneLoaded(Engine &engine, const std::string &path) override;
void onPlayStopped(Engine &engine) override;
```
