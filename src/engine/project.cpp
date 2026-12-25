#include "engine/project.h"
#include "foundation/config.h"
#include "foundation/logger.h"
#include "scripting/scriptSystem.h"
#include <SDL3/SDL_messagebox.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

namespace {
// graphics[key] as one of the names `parse` knows, into `value`; another name is said in the log and left out
template <typename Choice, typename Parse>
void readChoice(const nlohmann::json &graphics, const char *key, const char *names, Parse parse,
                std::optional<Choice> &value) {
  if (!graphics.contains(key))
    return;
  value = parse(graphics[key].get<std::string>());
  if (!value)
    LOG_W("[Project] project.json: graphics.%s is %s", key, names);
}

void readGraphics(const nlohmann::json &graphics, ProjectFile &project) {
  AntialiasingSettings &settings = project.graphics;
  settings.msaa = graphics.value("msaa", settings.msaa);
  settings.fxaa = graphics.value("fxaa", settings.fxaa);
  settings.taa = graphics.value("taa", settings.taa);
  settings.taaSharpness = graphics.value("taaSharpness", settings.taaSharpness);
  settings.fsr = graphics.value("fsr", settings.fsr);
  settings.fsrSharpness = graphics.value("fsrSharpness", settings.fsrSharpness);
  DynamicResolutionSettings &dynamic = settings.dynamicResolution;
  dynamic.enabled = graphics.value("dynamicResolution", dynamic.enabled);
  dynamic.targetFps = graphics.value("targetFps", dynamic.targetFps);
  dynamic.minScale = graphics.value("minRenderScale", dynamic.minScale);
  if (graphics.contains("ssao"))
    project.ssao = graphics["ssao"].get<bool>();
  if (graphics.contains("ssrHalfResolution"))
    project.ssrHalfResolution = graphics["ssrHalfResolution"].get<bool>();
  readChoice(graphics, "ssaoQuality", R"("low", "medium" or "high")", ssaoQualityFromName, project.ssaoQuality);
  readChoice(graphics, "ssaoMethod", R"("ssao" or "gtao")", aoMethodFromName, project.ssaoMethod);
  readChoice(graphics, "volumetricFog", R"("off", "low", "medium" or "high")", volumetricFogQualityFromName,
             project.volumetricFog);
  readChoice(graphics, "ssrQuality", R"("low", "medium" or "high")", ssrQualityFromName, project.ssrQuality);
}
} // namespace

bool ProjectFile::read(const std::string &path, std::string &error) {
  std::ifstream file(path);
  if (!file) {
    error = "There is no project file at " + path;
    return false;
  }
  try {
    const nlohmann::json json = nlohmann::json::parse(file);
    ProjectFile project;
    project.name = json.value("name", project.name);
    project.game = json.value("game", "");
    project.scene = json.value("scene", "");
    project.script = json.value("script", "");
    project.input = json.value("input", "");
    project.developerTools = json.value("developerTools", project.developerTools);
    if (json.contains("layers"))
      project.layers = std::make_shared<const nlohmann::json>(json["layers"]);
    if (json.contains("window")) {
      const nlohmann::json &sizes = json["window"];
      project.window.width = sizes.value("width", project.window.width);
      project.window.height = sizes.value("height", project.window.height);
      project.window.fullscreen = sizes.value("fullscreen", project.window.fullscreen);
      project.window.renderScale = sizes.value("renderScale", project.window.renderScale);
    }
    if (json.contains("graphics"))
      readGraphics(json["graphics"], project);
    *this = std::move(project);
  } catch (const nlohmann::json::exception &exception) {
    error = path + " cannot be read: " + exception.what();
    return false;
  }
  return true;
}

void ProjectFile::configure(Engine &engine) const {
  engine.graphics().configure(graphics); // MSAA decides the scene's targets
  engine.configureWindow(window);
}

void ProjectFile::applyDefaults(Engine &engine) const {
  engine.setGameName(name);
  if (ssao)
    engine.graphics().setSsao(*ssao);
  if (ssaoQuality || ssaoMethod) {
    SsaoSettings settings = engine.graphics().ssaoSettings();
    settings.quality = ssaoQuality.value_or(settings.quality);
    settings.method = ssaoMethod.value_or(settings.method);
    engine.graphics().setSsaoSettings(settings);
  }
  if (volumetricFog)
    engine.graphics().setVolumetricFogQuality(*volumetricFog);
  if (ssrQuality || ssrHalfResolution) {
    SsrSettings settings = engine.graphics().ssrSettings();
    settings.quality = ssrQuality.value_or(settings.quality);
    settings.halfResolution = ssrHalfResolution.value_or(settings.halfResolution);
    engine.graphics().setSsrSettings(settings);
  }
}

ProjectApp::ProjectApp(ProjectFile project, std::unique_ptr<App> game)
    : m_project(std::move(project)), m_game(std::move(game)) {}

void ProjectApp::setup(Engine &engine) {
  engine.setWindowTitle(m_project.name);
  if (m_project.layers)
    engine.physics().layers().fromJson(*m_project.layers); // before the scene: its bodies are made on these layers
  engine.setToggle(Toggle::FreeCamera, false);             // the game drives the camera
  if (!m_project.input.empty())
    engine.input().loadBindings(m_project.input);
  m_game->setup(engine); // before the scenes: they may hold the components it registers
  if (!m_project.game.empty())
    engine.loadGameLayer(m_project.game);
  if (!m_project.scene.empty())
    engine.loadScene(m_project.scene); // the game script starts once it is in (onSceneLoaded)
  else
    startScript(engine);
}

void ProjectApp::update(Engine &engine, float deltaTime) { m_game->update(engine, deltaTime); }

void ProjectApp::onSceneLoaded(Engine &engine, const std::string &path) {
  m_game->onSceneLoaded(engine, path); // first, so the script finds what it made
  startScript(engine);
}

void ProjectApp::onPlayStopped(Engine &engine) { m_game->onPlayStopped(engine); }

void ProjectApp::startScript(Engine &engine) {
  if (m_scriptStarted || m_project.script.empty())
    return;
  m_scriptStarted = true;
  engine.scripts().runGameScript(m_project.script);
}

int runProject(const std::function<std::unique_ptr<App>()> &makeGame, int argc, char **argv) {
  ProjectFile project;
  std::string error;
  if (!project.read(EngineConfig::resolvePath("../project.json"), error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Cannot start the game", error.c_str(), nullptr);
    return 1;
  }
  if (!project.developerTools) // only off: a program built for players has none to turn back on
    Engine::setDeveloperTools(false);
  const Engine::CommandLine commandLine = Engine::parseCommandLine(argc, argv);

  Engine engine;
  project.configure(engine);
  if (!engine.initialize())
    return 1;
  engine.applyCommandLine(commandLine);
  project.applyDefaults(engine);
  ProjectApp app(std::move(project), makeGame());
  engine.run(app);
  return 0;
}
