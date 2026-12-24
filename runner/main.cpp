// The Lua runner: plays a Lua project, a game with no C++ of its own.
//
// A Lua project is a folder with project.json, assets/ and bin/, where this executable sits (renamed after the
// game, see tools/new_game.py). project.json says where the game starts:
//   { "name": "MyGame", "scene": "scenes/level.json", "script": "scripts/game.lua", "input": "input.json" }
// (paths relative to assets/). An optional "layers" sets the collision layers (see CollisionLayers::fromJson), and an
// optional "window" the window: { "width": 1280, "height": 720, "fullscreen": false, "renderScale": 1.0 }, every field
// optional (see Engine::configureWindow), and an optional "graphics": { "msaa": 2, "fxaa": false, "fsr": false,
// "fsrSharpness": 0.2, "dynamicResolution": false, "targetFps": 60, "minRenderScale": 0.6, "ssao": true,
// "ssaoQuality": "medium", "ssaoMethod": "ssao" (or "gtao"), "taa": false, "taaSharpness": 0.5, "volumetricFog":
// "medium", "ssrQuality": "medium", "ssrHalfResolution": true } the antialiasing, upscaling, dynamic resolution (see
// GameGraphics::configure), ambient occlusion and screen-space reflections ("low", "medium" or "high"); what the player
// picked (PlayerSettings, kept in the save data) wins. The scene loads first, then the game script runs (onStart, then
// onUpdate every frame), and the entities' own scripts come with the scene. The editor (F2), Play and Stop work as in
// any game, unless "developerTools": false, which the launcher's Export writes: then there is no editor, no debug keys
// but F5 and F12, and no command line options (see developerTools.h). Built as bin/runner-player (KEEP_PLAYER_RUNNER),
// the runner the launcher's Export ships, they are off whatever project.json says: a player cannot turn them back on.

#include "engine/engine.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "scripting/scriptSystem.h"
#include "systems/app/inputSystem.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace {
struct Project {
  std::string name = "Game";
  std::string game;
  std::string scene;
  std::string script;
  std::string input;
  nlohmann::json layers; // null when the project does not set any
  Engine::WindowConfig window;
  AntialiasingSettings graphics; // project.json's "graphics" over the defaults
  // Ambient occlusion (the "graphics" object); other keys in it belong to other settings
  std::optional<bool> ssao;
  std::optional<SsaoQuality> ssaoQuality;
  std::optional<AoMethod> aoMethod;
  std::optional<VolumetricFogQuality> fogQuality;
  std::optional<SsrQuality> ssrQuality;
  std::optional<bool> ssrHalfResolution;
  bool developerTools = true;
};

std::string inAssets(const std::string &path) { return path.empty() ? path : "../assets/" + path; }

bool readProject(Project &project, std::string &error) {
  const std::string path = EngineConfig::resolvePath("../project.json");
  std::ifstream file(path);
  if (!file) {
    error = "No project.json next to this program's folder (" + path +
            ").\nThis runner plays Lua projects: create one with the launcher or tools/new_game.py.";
    return false;
  }
  try {
    const nlohmann::json json = nlohmann::json::parse(file);
    project.name = json.value("name", project.name);
    project.game = json.value("game", "");
    project.scene = json.value("scene", "");
    project.script = json.value("script", "");
    project.input = json.value("input", "");
    if (json.contains("developerTools") && json["developerTools"].is_boolean())
      project.developerTools = json["developerTools"].get<bool>();
    if (json.contains("layers"))
      project.layers = json["layers"];
    if (json.contains("window") && json["window"].is_object()) {
      const nlohmann::json &window = json["window"];
      project.window.width = window.value("width", project.window.width);
      project.window.height = window.value("height", project.window.height);
      project.window.fullscreen = window.value("fullscreen", project.window.fullscreen);
      project.window.renderScale = window.value("renderScale", project.window.renderScale);
    }
    if (json.contains("graphics") && json["graphics"].is_object()) {
      const nlohmann::json &graphics = json["graphics"];
      project.graphics.msaa = graphics.value("msaa", project.graphics.msaa);
      project.graphics.fxaa = graphics.value("fxaa", project.graphics.fxaa);
      project.graphics.taa = graphics.value("taa", project.graphics.taa);
      project.graphics.taaSharpness = graphics.value("taaSharpness", project.graphics.taaSharpness);
      project.graphics.fsr = graphics.value("fsr", project.graphics.fsr);
      project.graphics.fsrSharpness = graphics.value("fsrSharpness", project.graphics.fsrSharpness);
      DynamicResolutionSettings &dynamic = project.graphics.dynamicResolution;
      dynamic.enabled = graphics.value("dynamicResolution", dynamic.enabled);
      dynamic.targetFps = graphics.value("targetFps", dynamic.targetFps);
      dynamic.minScale = graphics.value("minRenderScale", dynamic.minScale);
      if (graphics.contains("ssao") && graphics["ssao"].is_boolean())
        project.ssao = graphics["ssao"].get<bool>();
      if (graphics.contains("ssaoQuality") && graphics["ssaoQuality"].is_string()) {
        project.ssaoQuality = ssaoQualityFromName(graphics["ssaoQuality"].get<std::string>());
        if (!project.ssaoQuality)
          LOG_W("[Runner] project.json: graphics.ssaoQuality is \"low\", \"medium\" or \"high\"");
      }
      if (graphics.contains("ssaoMethod") && graphics["ssaoMethod"].is_string()) {
        project.aoMethod = aoMethodFromName(graphics["ssaoMethod"].get<std::string>());
        if (!project.aoMethod)
          LOG_W("[Runner] project.json: graphics.ssaoMethod is \"ssao\" or \"gtao\"");
      }
      if (graphics.contains("volumetricFog") && graphics["volumetricFog"].is_string()) {
        project.fogQuality = volumetricFogQualityFromName(graphics["volumetricFog"].get<std::string>());
        if (!project.fogQuality)
          LOG_W("[Runner] project.json: graphics.volumetricFog is \"off\", \"low\", \"medium\" or \"high\"");
      }
      if (graphics.contains("ssrQuality") && graphics["ssrQuality"].is_string()) {
        project.ssrQuality = ssrQualityFromName(graphics["ssrQuality"].get<std::string>());
        if (!project.ssrQuality)
          LOG_W("[Runner] project.json: graphics.ssrQuality is \"low\", \"medium\" or \"high\"");
      }
      if (graphics.contains("ssrHalfResolution") && graphics["ssrHalfResolution"].is_boolean())
        project.ssrHalfResolution = graphics["ssrHalfResolution"].get<bool>();
    }
  } catch (const std::exception &exception) {
    error = path + " is not valid JSON: " + exception.what();
    return false;
  }
  return true;
}

class LuaGame : public App {
public:
  explicit LuaGame(Project project) : m_project(std::move(project)) {}

  void setup(Engine &engine) override {
    engine.setWindowTitle(m_project.name);
    if (!m_project.layers.is_null())
      engine.physics().layers().fromJson(m_project.layers); // before the scene: its bodies are made on these layers
    engine.setToggle(Toggle::FreeCamera, false);            // the game's scripts drive the camera
    if (!m_project.input.empty() && std::filesystem::exists(EngineConfig::resolvePath(inAssets(m_project.input))))
      engine.input().loadBindings(inAssets(m_project.input));
    if (!m_project.game.empty())
      engine.loadGameLayer(inAssets(m_project.game));
    if (!m_project.scene.empty())
      engine.loadScene(inAssets(m_project.scene)); // the game script starts once it is in (onSceneLoaded)
    else
      startScript(engine);
  }

  void onSceneLoaded(Engine &engine, const std::string &) override {
    if (!m_started)
      startScript(engine);
  }

  void update(Engine &, float) override {} // the scripts do the work

private:
  Project m_project;
  bool m_started = false;

  void startScript(Engine &engine) {
    m_started = true;
    if (!m_project.script.empty())
      engine.scripts().runGameScript(m_project.script);
  }
};
} // namespace

int main(int argc, char **argv) {
  Project project;
  std::string error;
  if (!readProject(project, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot start the game", error.c_str(), nullptr);
    return 1;
  }
#ifdef KEEP_PLAYER_RUNNER
  project.developerTools = false;
#endif
  Engine::setDeveloperTools(project.developerTools); // before the command line, which it may leave to the game
  const Engine::CommandLine commandLine = Engine::parseCommandLine(argc, argv);

  Engine engine;
  engine.graphics().configure(project.graphics); // MSAA decides the scene's targets: set before initialize()
  engine.configureWindow(project.window);        // before initialize(): the window is created at its size
  if (!engine.initialize())
    return 1;
  engine.applyCommandLine(commandLine);
  // The game's defaults, before Engine::run applies the player's saved choices over them (and before setup)
  engine.setGameName(project.name); // where the save data is kept
  if (project.ssao)
    engine.graphics().setSsao(*project.ssao);
  if (project.ssaoQuality) {
    SsaoSettings settings = engine.graphics().ssaoSettings();
    settings.quality = *project.ssaoQuality;
    engine.graphics().setSsaoSettings(settings);
  }
  if (project.aoMethod) {
    SsaoSettings settings = engine.graphics().ssaoSettings();
    settings.method = *project.aoMethod;
    engine.graphics().setSsaoSettings(settings);
  }
  if (project.fogQuality)
    engine.graphics().setVolumetricFogQuality(*project.fogQuality);
  if (project.ssrQuality || project.ssrHalfResolution) {
    SsrSettings settings = engine.graphics().ssrSettings();
    settings.quality = project.ssrQuality.value_or(settings.quality);
    settings.halfResolution = project.ssrHalfResolution.value_or(settings.halfResolution);
    engine.graphics().setSsrSettings(settings);
  }
  LuaGame game(project);
  engine.run(game);
  return 0;
}
